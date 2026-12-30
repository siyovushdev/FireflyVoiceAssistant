# Optional STT confirmation before the wake beep

With `--wake-stt-confirmation true`, both after-beep and inline input require
keyword spotting (KWS) followed by speech recognition (STT) before admission.
The flag defaults to false and requires wake detection and acknowledgement.
The Web Admin inline input switch does not turn confirmation on or off.

With confirmation enabled, two independent instances of the pinned Amina
worker listen to the same capture. One receives the original audio. The
other soft-limits peaks with a tanh curve at about −10 dBFS and
uses linear interpolation at 0.88× speed. This reduces sensitivity to how
the word falls across frame boundaries. The fractional position and 512-sample
block carry over between reads. Either worker can propose one candidate. Both
reset before rearming. Each uses the existing model, MicroFrontend, 0.99
cutoff and seven-score mean. Disabling confirmation leaves only the original
worker. Resampled audio never reaches STT, VAD or command processing.

On a KWS candidate, the existing single capture owner retains up to three
seconds of its ASR-channel PCM, then collects 256 ms of real audio to finish
the word. No VAD, gain, normalization or synthetic silence is applied. The
already loaded command STT decodes this bounded window on its existing CPU
configuration, while capture keeps draining. If the whole context lacks the
name, the same recognizer makes at most one additional decode of the final
1.6 seconds. Models are not reloaded and no second capture process starts.

Confirmation requires the first word to be `амина` or the previously
accepted STT alias `афина`, with Russian case folding. A mention later in
the transcript, such as «её зовут Амина», is rejected without cropping away
its context. Split tokens `а мина` alone no longer qualify. A second decode
can still recover a whole name. Homophones can produce identical transcripts,
so even both stages together cannot exclude every false wake.

The confirmation transcript is never passed to Qwen, CommandEngine,
SafetyGate, history, MQTT/HTTP executors or TTS. After admission the
[voice input policy](voice-input-modes.md) determines whether to acknowledge
and wait or process the full inline recording.

No beep or command admission occurs after rejection, STT error, cancellation
or the two-second admission deadline (including the 256 ms tail). One STT
job exists at a time. A late result is discarded; the slot is reused only
after that job joins. Shutdown/Setup also join it before releasing STT or
capture. The existing synchronous ONNX decoder has no hard cancellation API:
the deadline limits admission, not the decoder's CPU lifetime. An underlying
decoder hang could delay teardown, just as in command STT; this experiment
does not introduce an unsafe detached thread or force-kill the process.

`VOICE_STATE WAKE_DETECTED` still marks the original KWS candidate, preserving
direction-helper timing. Then `VERIFYING_WAKE`, `WAKE_CONFIRMED` or
`WAKE_REJECTED` show the additional decision. `WAKE_CONFIRMATION` JSON logs
the actual texts and timings of both STT attempts; `matched` is the textual
check, not final admission. `WAKE_CONFIRMED` is authoritative after deadline
and cancellation checks. `WAKE_CONFIRMATION_TIMEOUT` means no late beep.
Raw audio is kept in bounded RAM only by this feature. Existing separately
enabled wake-debug recording is unchanged. Logs can contain nearby speech.

See the [current model and Firefly replay results](amina-inline-release.md) for measurements with both input paths.

## Recorded development checks before the two-stream revision

On the previously exposed 53 positive KWS candidates with an available real
256 ms tail, the real C++ `SherpaRecognizer` and `SttWakeConfirmation` confirmed
50/53. The three misses transcribed as `аминар`, `аминок`, and `мира`; they
remain misses and are not silently added as aliases. These are test clips,
not 53 different speakers. The two new owner-labelled noise clips and the
previous false `салют у нас` were all rejected. The third owner-labelled
positive was rescued by decoding the tail (`выходить на сами на` → separate
tail decode `амина`); the original transcript was retained.

Those four debug snapshots end at the original candidate. They have no
recorded post-candidate tail, so their replay tests the confirmation component
on the available PCM, not a full acoustic/production-loop replay. No missing
future audio is fabricated. The matrix was used during development; it is
not independent generalisation evidence, a zero false-wake claim, or a live
hardware acceptance. The flag must stay off by default pending an explicitly
authorized owner trial and evaluation of the additional misses/latency.

Unit/integration tests cover preserved PCM, aliases, noise rejection, errors,
late-result suppression, one slot, next-wake recovery, cancellation and the
appliance entrypoint. `wake_confirmation_replay STT_DIR INPUT_JSON REPORT_JSON`
is an explicitly run CPU-only saved-PCM tool; it never opens an audio device.
Input model/WAV hashes must be checked by the caller, as in the private replay
evidence. No user WAVs or additional model binaries belong in Git.

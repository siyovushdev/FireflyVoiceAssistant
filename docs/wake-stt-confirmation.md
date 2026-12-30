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

### A second look at a weak detector signal

Only the original stream gets `--retry`, and only when STT confirmation
is enabled. Ordinary detections return immediately. The worker keeps 65
frames of 512 samples (2.08 s). A seven-score mean that reaches 0.95 and
then falls below it can start a retry. That signal alone cannot wake the
assistant. The last second must contain at least 60 ms of quiet between
active blocks, using the 10 ms blocks and 4% level described below.
Leading and trailing silence do not count. A retry skips the next 32 frames
for retry purposes only. Both normal detectors remain active.

The worker reuses the verified model bytes in fresh inference state at
0.80× and 1.05× speed. Each replay must produce a window with all seven
scores at or above 0.99 during its final 420 ms. The first failed check
ends the retry. A match proposes a candidate to the same STT verifier.
Reset clears the audio history and all scores. See the
[detector replay results](amina-inline-release.md#detector-retry).

### STT admission

On a KWS candidate, the existing single capture owner retains up to three
seconds of its ASR-channel PCM, then collects 256 ms of real audio to finish
the word. No VAD, gain, normalization or synthetic silence is applied. The
already loaded command STT decodes this bounded window on its existing CPU
configuration, while capture keeps draining. When the full window lacks the
name and contains more than 1.6 seconds, the recognizer can retry once on
the final 1.6 seconds or a shorter portion of that same audio. Models are
not reloaded and no second capture process starts.

Confirmation requires the first word to be `амина` or the previously
accepted STT alias `афина`, with Russian case folding. A mention later in
the transcript, such as «её зовут Амина», is rejected without cropping away
its context. The recognizer never joins the words `а мина` to admit a wake.

For a transcript starting with `а мина` followed by more words, the retry
can isolate the first spoken word before a pause. The verifier divides the
1.6-second window into 10 ms blocks. A block counts as active when its
mean absolute amplitude exceeds 4% of the loudest block. It requires at
least 100 ms of quiet before the first burst, a burst lasting 300–800 ms,
more than 200 ms of quiet after it and at least 60 ms of activity beyond
that gap. The retry retains the start of the window and ends 100 ms into
the gap, leaving at least 100 ms before the next burst plus one block for
frame alignment. Only a single word `амина` on this shorter recording qualifies.
If these conditions are absent the ordinary full-tail retry still applies.
Both attempts preserve the original samples and the actual transcripts.
Homophones can still produce identical transcripts.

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

## Firefly comparison

On 2026-12-30 we compared the verifier at `011bb94` with the pause-based
STT retry at `c47f67a`, before the detector retry. Both used the same Amina model, both KWS streams,
the same CPU speech recognizer and identical input samples and frame offsets.
We reused verified baseline traces for the original 870 replays and ran both
versions on the two additional sets. Each file started a new session. The
counts measure wake admission on recorded inputs. The replay never opened
the microphone or dispatched commands.

| Synthetic test set | Detector signals on calls | Confirmed before | Confirmed after | False wakes before | False wakes after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original | 190/200 | 178/200 | 185/200 | 1/400 | 1/400 |
| Second set from model evaluation | 90/100 | 75/100 | 81/100 | 0/150 | 0/150 |
| Additional stress set | 77/85 | 74/85 | 75/85 | 16/250 | 16/250 |
| Independent final check | 46/50 | 43/50 | 45/50 | 21/120 | 21/120 |

The kitchen replays retained 10/10 at both starting offsets. The first
stress set also included 15 calls to «Афина» outside the 85 «Амина» calls
in the table. The original 400 negatives include five ambiguous «Афина»
examples. None of these 20 alias examples reached STT. Across all 1,390
replays the number of STT calls remained at 752.

The first experimental cut allowed a shorter pause. It recovered 188/200
but newly admitted «Амино, когда мы едем?» in the additional stress set.
We used that set to adjust the pause requirement, then tested the final
version on 170 separate recordings. The stricter rule preserved every
previously admitted call and introduced no new false wake in these sets.
Of the 15 remaining original misses, ten generated no KWS candidate and
five failed STT. Only the latter can be affected by confirmation.

We also replayed the 19 candidate windows from the six-hour synthetic
background test on Firefly. Both versions rejected all 19. Decisions on
the 22 archived single-stream windows were identical, including one
previous false wake. These checks are separate from the table.

The difficult sets deliberately overrepresent similar sounds. «Амино»
and «а мина» can still be transcribed as the full word «амина». In a
separate check we shifted the same «Амино, когда мы едем?» recording by
1 ms at a time across a 32 ms frame. Both versions accepted the same 25
of 32 offsets on the first decode and rejected the remaining seven. These
counts do not estimate the rate of false wakes in a home.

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

# Amina v3 inline wake model, 2026-12-30

The device configuration evaluated here uses **STT confirmation**. A keyword
detector signal starts verification. The assistant admits a wake only after
the recognizer confirms the name. Keep confirmation enabled for this profile.

## Model and training

The starting point was the [Amila revision](amina-amila-release.md). The
exported classifier keeps its quantized acoustic layers, bias, 14 streaming
states and input and output scales. The fit updates the 1,088 weights in
the final dense layer. It uses a regularized squared hinge loss on features
from the actual integer engine. Training includes groups of seven consecutive
scores and penalizes timing changes near the beginning of the name.

The new synthetic pool contained 1,670 clips. The fit used 743 positive and
718 negative clips from that pool. Every eighth clip was left out of the fit.
Examples included inline requests, short questions, references to Amina in
conversation, similar names and longer names. Training also replayed older
training data, including quiet speech, room noise and hard negatives. Neither
the original 600 recordings nor the additional 250 recordings were used to
update weights. The original cases and archived checks influenced model
selection. Several voices occur in both training and the original cases.

The model still uses 16 kHz audio, the existing frontend and a mean of at
least 0.99 over seven scores. The [current wake policy](wake-stt-confirmation.md)
also covers the later changes to KWS and STT confirmation.

## Detector retry

`v3-retry-20261230` keeps the trained model and both input streams. Only
the original stream can recheck a weak signal, and only with STT confirmation
enabled. Two replays at different speeds must each meet the full cutoff on
all seven scores. The subsequent STT check uses the original recording.

The following RK3588S replays compare this version with `c47f67a`. Historical
results were paired by input digest and start offset. Both versions ran on
the two new sets. Each count refers to a clip, including the negative clips
where a KWS candidate was rejected by STT.

| Test set | KWS on calls, before → after | Confirmed, before → after | KWS on negatives, both | False wakes, both |
| --- | ---: | ---: | ---: | ---: |
| Original | 190 → 193 of 200 | 185 → 188 of 200 | 28/400 | 1/400 |
| Second | 90 → 90 of 100 | 81 → 81 of 100 | 18/150 | 0/150 |
| Stress A | 77 → 77 of 85 | 75 → 75 of 85 | 74/250 | 16/250 |
| Stress B | 46 → 47 of 50 | 45 → 46 of 50 | 52/120 | 21/120 |
| New development set | 83 → 83 of 90 | 81 → 81 of 90 | 60/170 | 18/170 |
| Independent final check | 57 → 57 of 60 | 53 → 53 of 60 | 55/140 | 20/140 |

The 1,850 replays also include the same 20 kitchen checks and 15 «Афина»
calls. The kitchen checks still passed 20/20 and none of the 15 aliases
triggered KWS. The original negative set retains its five ambiguous aliases.
The new development set exposed an extra false wake on «А мина в этой игре
одна?» during tuning. Requiring a pause before a retry removed it. The final
check uses different phrases and audio. It showed no gain or loss. These
tests cannot establish a false wake rate in a home.

On the PC the continuous six-hour synthetic background replay yielded the
same 19 combined candidate windows. The Firefly verifier rejected all 19.
On Firefly a separate KWS-only comparison covered 1,449 difficult negatives
and 480 time shifts of 30 negative clips. Both versions signalled on the
same 191 inputs at the same sample positions. These are detector signals
before STT. In a separate CPU timing probe on cores 4–7 the ten frames that
ran both retries took a median of 19 ms each, including normal processing
of that frame. This excludes the time spent collecting audio and processing
commands.

The detector checks did not open a microphone or send device commands.

## Firefly replay at the time of the model update

These measurements used the confirmation logic at `011bb94`. See the
[subsequent STT comparison](wake-stt-confirmation.md#firefly-comparison)
for the results after changing the second recognition attempt.

The benchmark ran on the RK3588S with the production detector, worker and
speech recognizer. Each clip started a new session. The input, leading
pause and frame boundaries matched between versions. Verification used up
to three seconds of history and 256 ms of following audio. The tests did
not acquire a microphone, play an acknowledgement or execute commands.

| Test | Amila, before | Inline, after |
| --- | ---: | ---: |
| Historical positive clips, detector signals | 185/200 | 190/200 |
| Historical positive clips, confirmed | 176/200 | 178/200 |
| Historical negatives, confirmed in error | 1/400 | 1/400 |
| Original kitchen commands | 10/10 | 10/10 |
| Same kitchen commands with shifted start | 10/10 | 10/10 |
| Fresh synthetic positives, confirmed | 73/100 | 75/100 |
| Fresh negatives, confirmed in error | 0/150 | 0/150 |

Five historical requests recovered and three previously successful requests
were missed. The detector missed ten names. STT rejected twelve more, all
from one synthetic voice, transcribing the first word as «а мина». Joining
these words unconditionally would also admit unrelated phrases. The same
«Амино, включи свет» recording caused a false wake in both versions.
Only the selected candidate was run on the 250 fresh examples. These small
differences do not establish a general improvement for every speaker.

**Confirmation matters.** The number of negative clips with detector signals
went from 26 to 28 on the historical set and from 19 to 18 on the fresh set.
The six-hour synthetic background replay produced 19 combined events for
each version. Both sets of 19 windows were rejected by STT. That check used
continuous PC inference on 36 ten-minute tracks, grouping signals within
two seconds and sending the original audio windows to Firefly for STT.
It did not simulate live session resets.

On the archived single-stream checks the first stage retained 37/37 owner
positives and 10/10 previously successful live replay cases. It stayed
silent on the owner-labelled Amila example and 27 derivatives. Without
confirmation, difficult synthetic negatives produced more signals (15 to
20 across 1,449 clips) and the original-rate background stream went from
three to four events. One complete difficult negative window labelled
«Аминой» passed STT in both versions. Three old and two new events had
insufficient recorded audio after the trigger to evaluate confirmation.
These separate stress checks are outside the 550 negatives in the table.

## Release inputs

The selected source is `assets/wake/amina-v3-inline-20261230.tflite` (61,080
bytes). CMake installs it as `share/firefly/wake/amina-v3.tflite`. The
[manifest](../assets/wake/manifest.json) and
[package verifier](../packaging/firefly_release.py) pin the model, worker
and metadata. The three earlier revisions remain verifiable. The inline
and retry revisions share model bytes and have distinct worker and manifest
hashes. Keep the worker and manifest from the same revision together.

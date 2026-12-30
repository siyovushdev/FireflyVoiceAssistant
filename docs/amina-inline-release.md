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
least 0.99 over seven scores. The two input paths, the STT model, the name
rules and the command processor are unchanged. See [wake confirmation](wake-stt-confirmation.md).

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
and metadata. The two earlier triples remain verifiable. A forward update
from either of them must replace the entire triple. Leave the immutable wake
reference unset when staging the new version for the first time.

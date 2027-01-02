# Runtime architecture

This overview describes the current source tree. The [M19 production baseline](production-baseline.md) records the installation observed on 2026-10-16. See [build and test boundaries](build-and-test.md) for what each build can verify.

## Local commands with 9H Light

The [9H Light profile](9h-light.md) routes voice transcripts and text previews through the same local worker. A worker refusal or failure ends that command. The device buttons retain their deterministic command guard. Typed domain validation, dispatch and state tracking remain shared. Local AI Setup is unavailable in this profile.

## RKLLM command and voice path

```text
ALSA / reSpeaker → Amina wake → command capture → Silero VAD → Russian Zipformer STT
  → original text → LanguageIndex / conservative parser / selected command model
  → typed GenericAction → SafetyGate → domain validation
  → BindingResolver → ExecutorRegistry → HTTP / MQTT / Modbus TCP or RTU
```

By default, the assistant beeps before listening for a command. [Inline commands](voice-input-modes.md) allow speech to continue after the wake word. Optional STT confirmation checks the wake candidate in either mode. A change of active configuration discards stale captures. [Operational questions and F2 speech](operational-voice-dialogue.md) have separate controls. Questions bypass command execution. The command model can classify a question, while runtime facts, history and device observations supply the answer.

Each command uses one `RuntimeGeneration` with an immutable validated Catalog, DomainView, LanguageIndex (`language_atoms_v2_location_grammar`) and executors. In the default mode invalid or ambiguous index matches stop immediately. On a miss, `CommandEngine` tries deterministic parsing before model fallback. SafetyGate checks the candidate against the original text and can only preserve or reject it.

The optional [AI command mode](cloud-models.md) skips fast-path execution for voice and text. A device with a unique, permitted pair of Boolean power assignments can participate in a model-selected plan. Every eligible request still invokes the selected model. For small local catalogs, each generation holds an immutable code table in the system prompt. Local Qwen returns one letter per requested action. The cloud and larger local catalogs use the original numbered JSON format. Both formats resolve to the same typed actions. SafetyGate checks the complete proposed set against the original request, including room exclusions and polarity. Other operations retain their scoped argument contracts. A relative brightness step also requires fresh confirmed state. Manual device buttons remain deterministic.

Local Runtime uses a 1024-token context. Configuration selects the compact argument contract (`[integer]`, `[]`, `null`). [Power intent](qwen-power-intent-mvp.md) limits the model to `[0]`, `[1]` or `null` for one grounded device with a unique ON/OFF pair. Structured mode uses strict JSON. Legacy `D`, `L|…` and `U` remain at compatibility/debug interfaces. Regression tests use `src/legacy` and `tests/reference`.

## Execution and state

`/api/test-command` previews by default. Setting `execute=true` runs the simulated Playground unless `production=true` is also present, which permits hardware execution. `/api/devices/command` requires the active hash and an exact deterministic match for the expected action, excludes the entrance door and disallows model fallback.

A group requires successful previews and, in Production, unambiguous bindings for every step before dispatch. Sends run sequentially and stop on failure. Accepted steps remain in the history. The group response includes ordered `actions` and `executions` arrays.

Executors receive typed actions and validated mappings. In production, a Binding maps `(target_id, action_id)` to a validated transport. A Connection supplies a reusable endpoint. Missing bindings fail without simulation. An independent ObservationBinding maps reads or subscriptions to state properties.

- **[HTTP](device-connectivity-binding-admin.md)** supports legacy full URLs and reusable connections with numeric IPv4 `http://` endpoints, fixed paths and scalar JSON mappings. An explicit GET reads state. TLS, DNS, redirects and automatic command retries are unsupported.
- **[MQTT](m20-g2-mqtt-manual-wizard.md)** requires `FIREFLY_ENABLE_MQTT=ON` (default OFF) and preinstalled libmosquitto headers and library. Without support, an enabled MQTT connection fails runtime admission with `mqtt_unavailable`. Connections support IPv4 or DNS, optional TLS and separately stored credentials referenced by `credentials_id`. Commands publish fixed payloads to literal topics at QoS 0 or 1. Generation-owned subscriptions start after publication and accept mapped text or JSON observations.
- **[Modbus TCP and RTU](modbus-connectivity.md)** use numeric IPv4 or an allowed serial port, Unit ID 1–247 and zero-based addresses. Each operation reads one point (functions 1–4) or writes one coil or register (5–6). Generic TCP, UDP, Serial and CAN connections remain disabled.

An accepted command can set **Predicted** state. Only a validated independent observation supplies **Confirmed** state. A broker acknowledgement cannot confirm physical state or refresh [device availability](device-telemetry.md). The in-memory store tracks observation age separately from predictions and uses a 60-second freshness window.

## Web Admin and AI Setup

`firefly-demo` hosts Runtime and the C++ HTTP server with embedded, hash-verified Vue assets. Node runs at build time only. Admin binds to `127.0.0.1`, checks same-origin mutations and supports access through an SSH tunnel. `/api/status` distinguishes stored and active revisions and reports `needs_apply`.

[Model settings](cloud-models.md) select independent command and AI Setup profiles. With cloud support enabled, `SelectableModel` routes model requests through the same decoders and guards as local inference. `/api/ai/models` changes the selection between requests. A cloud Setup session blocks commands and keeps local Runtime loaded for validation and restoration.

Local [Resource-Aware Setup](m19-resource-aware-setup.md) blocks new commands, drains voice and releases command STT/VAD. With RKLLM 2 and identical model paths, the assistant verifies the W8A8 file at startup and allocates one 4096-token engine if the 6 GiB admission check passes. Commands still have a 1024-token limit. Switching profiles clears the entire KV cache, installs the new prompt and restores the appropriate limits and deadlines. The 1 GiB reserve remains mandatory.

With separate model paths, the legacy SDK or insufficient memory at startup, Runtime uses its original 1024-token engine. Entering local Setup then releases that engine and checks the 6 GiB admission threshold before loading Admin4096. The single RKLLM owner guard applies within the process. Operators must preserve exclusive NPU and microphone access across processes.

[AI Setup](ai-setup-prompts.md) validates proposed operations against the request and catalog in a private, versioned draft. For each device, the server checks the proposed transport, ON/OFF mappings and independent readback against the supplied details. Unresolved questions block Apply. Planning and review issue no device commands.

On explicit Apply, [SetupSession](../src/admin/SetupSession.h) first constructs a candidate `RuntimeGeneration` and checks credential references. An unavailable MQTT executor stops Apply here. After admission, Setup restores Runtime, runs preflight, saves the candidate, publishes the generation and records the last known good configuration. Cancel restores Runtime without publishing the draft. If restoration fails, command admission stays closed.

[ConfigStore](../src/config/ConfigStore.cpp) preserves stable IDs and backups. It checks the expected revision and content hash before saving to prevent concurrent edits from overwriting one another. Empty transport extension arrays are omitted from canonical v2 output to preserve existing HTTP configuration hashes.

## Build, packaging and recovery

CMake targets Linux/aarch64 for real RKLLM and voice. Host offline mode excludes both. CTest and frontend checks run explicitly. No GitHub Actions workflow is configured. `stage-release.py` validates native dependencies and assets and creates an immutable package with shared model references.

`release-runner.py` pins the candidate, backup, gates and plan. `deployment-launcher.py` submits the authorized rollout independently of SSH. `production-rollout.py` switches releases only after verified resource release. `packaging/firefly_recovery.py` restores the pinned old release under systemd supervision. See the [release procedure](release-procedure.md) for native packaging, recovery and hardware checks.

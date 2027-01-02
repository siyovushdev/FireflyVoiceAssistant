# Firefly Voice Assistant

Local Russian voice assistant for Firefly RK3588S (8 GB, Ubuntu 22.04/aarch64). The assistant listens for «Амина» and transcribes the command with Zipformer. The [9H Light profile](docs/9h-light.md) runs RuBERT-tiny2 on the CPU for local commands, with a Python safety filter and typed C++ catalog and device checks. It starts without Qwen. The older RKLLM profile remains available for rollback. Vue Web Admin manages devices and connections.

Start with the [architecture](docs/architecture.md), [build and isolated tests](docs/build-and-test.md), [M19 production baseline](docs/production-baseline.md) and [release and recovery guide](docs/release-procedure.md). Agents must also read [AGENTS.md](AGENTS.md).

## Current source

[Настройки ИИ](docs/cloud-models.md) lets you choose a model independently for commands and AI Setup. Both start on Firefly in the RKLLM profile. In 9H Light, local AI Setup is unavailable and every local command uses 9H. The following command-mode switch applies to RKLLM and cloud profiles. Enable **Поручать ИИ разбор каждой команды** to have the chosen model handle familiar requests as well as groups such as «погаси свет везде, кроме спальни». Use **Понять фразу** to check the selected actions without sending them. Optional cloud profiles include OpenAI, Claude, Gemini, DeepSeek, Qwen, YandexGPT and GigaChat. They require a [cloud-enabled build](docs/build-and-test.md#optional-cloud-models) and a private settings directory.

| Transport | Commands and independent state | Build |
| --- | --- | --- |
| [HTTP](docs/device-connectivity-binding-admin.md) | Numeric IPv4 endpoints, legacy URL or reusable Connection bindings, separate GET observations | Included |
| [Modbus TCP and RTU](docs/modbus-connectivity.md) | Single coil or register writes, separate single-point reads | Included |
| [MQTT](docs/m20-g2-mqtt-manual-wizard.md) | Fixed command topics and payloads, separate state subscriptions, optional [credentials](docs/m20-g2-mqtt-credentials.md) | [Enable explicitly](docs/build-and-test.md#host-tests-with-mqtt) with `FIREFLY_ENABLE_MQTT=ON` and libmosquitto |

[AI Setup](docs/ai-setup-prompts.md) checks connection details, actions and readback against the original request. A draft can contain MQTT settings in either build. Applying a configuration with an enabled MQTT connection requires MQTT support. Only independent [device telemetry](docs/device-telemetry.md) can confirm state.

The default voice flow is [wake → beep → command](docs/after-beep-voice-input.md). [Inline input](docs/voice-input-modes.md), [STT wake confirmation](docs/wake-stt-confirmation.md) and [grounded questions and F2 replies](docs/operational-voice-dialogue.md) are optional. See also [natural feedback](docs/operational-natural-feedback.md), [F2 latency measurements](docs/operational-f2-latency.md), the [F2 pilot handoff](docs/f2-voice-pilot-handoff.md) and the [current Amina wake model](docs/amina-inline-release.md).

## M19 installation observed on 2026-10-16

The [read-only snapshot](docs/production-baseline.md) recorded release `m19-c7fa1490-20261015T150156Z` at product commit `c7fa14906f8ae15f4c8fb488e9c9d7628eb8154f` (tag `m19-production-20261015-c7fa149`). The fetched master at that time was `c6e68419eea1f47300f7ca8d51b85997344e405c` (PR #27). This release used HTTP. Check the installed identity separately before drawing conclusions about newer features on a board.

M19 remains **PARTIAL_PASS**. Real Admin4096 Setup/Apply, instrumented voice ON and two bounded Admin cycles passed. The owner accepted ON/OFF. Full 4096-token saturation, prolonged soak and complete machine-instrumented OFF coverage remain unverified.

## Open the installed Admin from the PC

```sh
ssh -N -o ExitOnForwardFailure=yes -L 127.0.0.1:18080:127.0.0.1:8080 firefly@192.168.68.111
```

Keep the tunnel open and visit `http://127.0.0.1:18080/`. See the [guide to the four sections](docs/web-admin.md). Browsing does not pause voice. **Настройка → Начать настройку** pauses commands and temporarily transfers resources to Admin Qwen for local Setup. **Завершить без применения** restores Runtime. Review the plan with **Проверить изменения** before **Подтвердить применение** changes the active configuration. Do not use production as an offline test backend.

For live Vue edits on the PC and incremental builds on the development board, see [Быстрые изменения на Firefly](docs/firefly-development.md). For board-level recovery after a system freeze, see [Аппаратный Watchdog на RK3588S](docs/rk3588s-watchdog.md).

## Quick PC verification

Requires Linux, C++17 compiler, CMake ≥3.16, Python 3 and Node ≥22.12.0. Run these commands from the repository root on the PC. Use `npm ci --offline` if you have a complete local cache.

```sh
cd src/admin/frontend
npm ci
npm run typecheck
npm test
npm run build
cd ../../..
env -u DISPLAY cmake -S . -B build/host \
  -DFIREFLY_HOST_OFFLINE_TESTS=ON \
  -DFIREFLY_BUILD_ASSISTANT=OFF -DFIREFLY_BUILD_VOICE=OFF \
  -DFIREFLY_BUILD_CONFIG_TOOLS=ON -DFIREFLY_ENABLE_MQTT=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/host -j2
env -u FIREFLY_OWNER_ACCEPTED -u DISPLAY ctest --test-dir build/host --output-on-failure
```

This runs host CPU tests with MQTT disabled. See the [build guide](docs/build-and-test.md#host-tests-with-mqtt) for the MQTT-enabled run and broker tests. These commands exclude Chromium acceptance, real speech, RKLLM and NPU tests.

## Repository map

| Path | Role |
| --- | --- |
| `include/firefly`, `src` | Typed configuration/action/language/safety, inference, voice, execution and Admin code |
| `src/admin/frontend` | Current Vue Admin; lockfile is authoritative; generated dependencies/dist stay ignored |
| `config` | Schema, templates and regression seeds; not the installed ConfigStore |
| `tests` | CPU, stub-runtime, HTTP, MQTT, Modbus, frontend, packaging and recovery regressions |
| `packaging`, `scripts` | Existing immutable release, supervised rollout/recovery and PC/offboard harnesses |
| `assets/wake`, `runtime/wake`, `assets/voice/f2` | Frozen wake models, PCM worker and F2 speech clips |
| `benchmarks`, `experiments` | Historical measurements and referenced regressions, not disposable by name |
| `docs/evidence` | Published historical proof; private operational evidence/backups remain on the PC |
| `third_party` | Vendored JSON header and license; no downloaded models |

Checks run explicitly. The repository has no GitHub Actions workflow. The [M19 cleanup inventory](docs/repository-baseline-audit.md) records what was retained and why.

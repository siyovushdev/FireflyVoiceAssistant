# Build and isolated verification

## PC CPU tests (native host, not a release)

Requirements: Linux, C++17, CMake ≥3.16, Python 3, Node ≥22.12.0. Frontend versions are pinned by `src/admin/frontend/package-lock.json`. `npm ci` may fetch those development packages on the PC; `npm ci --offline` requires a populated cache. There is no model download. CMake never runs npm or fetches assets.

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

Host mode requires `BUILD_TESTING=ON` and excludes the real assistant and voice targets. Keep `FIREFLY_BUILD_ADMIN=ON` (default) for the HTTP, Modbus, MQTT and AI Setup tests. The tests use the real C++ core, ConfigStore and SafetyGate with private stores, test workers and isolated endpoints. The default build needs no libmosquitto.

This configuration excludes RKLLM-linked fixtures, native ALSA/Sherpa targets, `ProductionPackaging` (requires the native appliance and bundled dependencies) and `AminaStreamingBackend` (requires the frozen wake Python). Unsetting `DISPLAY` omits four Chromium tests. Report browser and native checks separately from the host results.

## Optional cloud models

Build the frontend as above. For [independent command and AI Setup profiles](cloud-models.md), add `-DFIREFLY_ENABLE_CLOUD=ON` to a new host or assistant build configuration. The default is OFF. This option requires Web Admin, libcurl with HTTPS and asynchronous DNS, and a CA bundle. On Ubuntu use `libcurl4-openssl-dev` and `ca-certificates`. Host tests also need Python 3 and the `openssl` executable.

```sh
env -u DISPLAY cmake -S . -B build/host-cloud \
  -DFIREFLY_HOST_OFFLINE_TESTS=ON \
  -DFIREFLY_BUILD_ASSISTANT=OFF -DFIREFLY_BUILD_VOICE=OFF \
  -DFIREFLY_BUILD_CONFIG_TOOLS=ON -DFIREFLY_BUILD_ADMIN=ON \
  -DFIREFLY_ENABLE_CLOUD=ON -DFIREFLY_ENABLE_MQTT=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/host-cloud -j2
env -u FIREFLY_OWNER_ACCEPTED -u DISPLAY ctest --test-dir build/host-cloud \
  -R '^(CloudChat|CloudModelSelection|SetupDocument|SetupSourceContract)$' --output-on-failure
```

`CloudChat` verifies each fixed endpoint with an isolated loopback HTTPS fixture, including Yandex project headers, GigaChat OAuth and rejection of invalid credentials and responses. `CloudModelSelection` uses temporary stores and synthetic model replies for all four local/cloud combinations. These checks require no real API key. The integrated `firefly-demo` also needs [a private directory and startup flag](cloud-models.md#подготовка-firefly). The standalone `firefly-admin` editor shows local mode only.

## Host tests with MQTT

Build the frontend as above. Provide `mosquitto.h` and libmosquitto locally, then configure a separate build directory from the repository root.

```sh
env -u DISPLAY cmake -S . -B build/host-mqtt \
  -DFIREFLY_HOST_OFFLINE_TESTS=ON \
  -DFIREFLY_BUILD_ASSISTANT=OFF -DFIREFLY_BUILD_VOICE=OFF \
  -DFIREFLY_BUILD_CONFIG_TOOLS=ON -DFIREFLY_ENABLE_MQTT=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/host-mqtt -j2
env -u FIREFLY_OWNER_ACCEPTED -u DISPLAY ctest --test-dir build/host-mqtt --output-on-failure
```

For a private dependency prefix, set `FIREFLY_MOSQUITTO_INCLUDE_DIR` to the header directory and `FIREFLY_MOSQUITTO_LIBRARY` to the library file. Ensure the loader can resolve the shared libraries at test time.

- If CMake finds the `mosquitto` executable, it also registers tests that start temporary local brokers. To supply it explicitly, add `-DFIREFLY_TEST_MOSQUITTO_SERVER=/absolute/path/to/mosquitto`.
- For DNS and process isolation tests, pass the explicit broker path **and** `-DFIREFLY_MQTT_NAMESPACE_TESTS=ON` on the first configure. These tests require rootless Linux namespaces, `unshare`, `mount` and `ip`. The namespace option defaults to OFF.

Run `ctest --test-dir build/host-mqtt -N` to list registered tests. To check only the [AI Setup source contract](ai-setup-prompts.md#source-relationships-and-review-regressions), add `-R '^SetupSourceContract$'` to either CTest command. Both builds check the same planning and retry scenarios without a broker. For drafts with an enabled MQTT connection, the expected result of explicit Apply depends on the build.

| `FIREFLY_ENABLE_MQTT` | Expected result in `SetupSourceContract` |
| --- | --- |
| `OFF` (default) | Admission fails with `mqtt_unavailable` at `/connections`. The stored revision and hash stay unchanged. No publication or device execution occurs. |
| `ON` | Apply saves the candidate in a temporary ConfigStore and calls the publication stub once. Existing-catalog cases also verify the saved mappings and a single revision increment. |

## Offline operator checks

Run the following checks on the PC with the host build.

```sh
ctest --test-dir build/host -R '^(ReleaseRecovery|DeploymentLauncher|ReleaseRunner|InstalledModelReferences|AdminV2Packaging|MqttReleaseContract)$' --output-on-failure
python3 tests/M19HardwareRecoveryTests.py
python3 tests/M19HardwareStartTests.py
python3 tests/M19PcTransportTests.py
python3 tests/M19AdminStressTests.py
```

Read each harness before executing it. The Python unit-test entry points above mock systemd/hardware; do not use their fixture/CLI subcommands to start a window. `ReleaseRunnerSystemdTests.py` and real systemd fixtures are separately scoped operator integration tests, not needed for a documentation cleanup on production. `m19-hardware-start.py trial`, model-backed speech/PCM replay, acoustic `aplay`, and benchmark acceptances are not offline unit tests. Never infer safety from a filename alone.

## RKLLM 2.0 development build on Firefly

Point `RKLLM_ROOT` at the matching Linux/aarch64 RKLLM 2.0.0 header and library in a fresh build directory. CMake checks the pair by SHA-256. This build uses the Instruct chat template without a thinking prefix. Pass the same regular file `Qwen3-4B-Instruct-2507_W8A8_RK3588_3core_v2.rkllm` to both `--model` and `--admin-model`. Its size is 4,821,162,140 bytes and its SHA-256 is `e16013bc78bf439f8c98f9be4867f5487fc2a58973a9ab94bb848ac38d42257c`.

Verify a command, a private AI Setup draft and the return to commands on the target. With matching paths and at least 6 GiB available to the process, expect one model verification and one RKLLM initialization on startup. Check the log for a single `init_ms` and transitions between `context=1024` and `context=4096` without another load. Compare the same commands before entry and after cancelling the draft. Measure process startup separately from session entry, draft generation and return to commands. Keep the two original RKLLM 1.3 models for the packaged release and rollback.

## Native aarch64 production build

Use a fresh clean checkout at the reviewed exact commit, with existing matching pinned dependencies. The proven scheme builds natively on Firefly, serially under bounded CPU/memory/I/O limits, without executing the assistant or touching NPU/microphone. Do not build when the board's memory/disk budget is inadequate. The control PC cannot directly produce an aarch64 release with its native compiler.

For current sources, CMake selects the [Amina inline wake model](amina-inline-release.md). Native production packaging tests with `FIREFLY_ENABLE_MQTT=ON` also require `FIREFLY_MQTT_PACKAGE_ROOT` (Mosquitto 2.0.18), `FIREFLY_TLS_PACKAGE_ROOT` (Ubuntu 22.04 aarch64 TLS sysroot) and `FIREFLY_MQTT_PROVENANCE` (verified dependency record).

The following example records the dependency locations used for the [M19 build](production-baseline.md) at `c7fa149`. Revalidate them for the selected source revision.

```sh
# On the target, only in an approved isolated build checkout.
# Build frontend first as above, or supply a verified same-source dist.
export SOURCE_DATE_EPOCH="$(git show -s --format=%ct HEAD)"
env -u DISPLAY cmake -S . -B build \
  -DFIREFLY_HOST_OFFLINE_TESTS=OFF \
  -DFIREFLY_BUILD_ASSISTANT=ON -DFIREFLY_BUILD_VOICE=ON \
  -DFIREFLY_BUILD_ADMIN=ON -DFIREFLY_BUILD_CONFIG_TOOLS=ON \
  -DRKLLM_ROOT=/home/firefly/demo_Linux_aarch64 \
  -DSHERPA_ONNX_ROOT=/home/firefly/FireflyVoiceAssistantLinux/build/stt/sherpa-onnx-v1.13.7-linux-aarch64-shared-cpu \
  -DSHERPA_ONNX_INCLUDE_DIR=/home/firefly/FireflyVoiceAssistantLinux/build/stt/vad-ab \
  -DFIREFLY_WAKE_PYTHON=/home/firefly/FireflyVoiceAssistantLinux/build/wake-venv/bin/python \
  -DFIREFLY_WAKE_MODEL_REFERENCE= \
  -DFIREFLY_ADMIN_DIST_DIR="$PWD/src/admin/frontend/dist"
cmake --build build --parallel 1
```

The installed c7 timestamp was pinned with `SOURCE_DATE_EPOCH=1792064905`; exact reproduction must also retain toolchain, canonical paths, flags, dist fingerprint and strip/install procedure. Its cached dist came from the preserved `FireflyVoiceAssistantLinux-m19-single-json` checkout and matched the reviewed assets hash. A new checkout should build its own same-source dist and verify its hash, not silently reuse an arbitrary old directory. CMake source fingerprints include canonical paths; matching Git content alone is not a matching build fingerprint.

The existing release-runner performs native CTest/frontend and mandatory recovery gates during authorized preparation. Review which suites are registered and their dependencies; no fresh hardware test is implied. For staged production artifacts, compare `firefly-demo --build-identity`, config-tool identity, source fingerprint, ELF architecture, dependencies, manifest and embedded assets. Follow [release procedure](release-procedure.md) and [no-copy model contract](m19-production-preparation.md); do not manually switch the release symlink.

## Config compatibility without mutation

Copy only the required configuration into a protected PC evidence directory, then run:

```sh
build/host/firefly-config validate --file /absolute/private-copy/configuration.json
```

This validates schema and content hash without opening the live store or executing devices. `audit --store` is read-only; `init`, `save`, `restore`, `reconcile` and runtime Apply are not substitutes for a read-only check. Diagnostic fields such as `production_activated:false` describe the tool's operation, not the state of the live service.

The [CLI reference](runtime-cli.md), [M4 voice checkpoint](live-voice.md), and old milestone build commands are specialist/historical material. They are not current production launch instructions.

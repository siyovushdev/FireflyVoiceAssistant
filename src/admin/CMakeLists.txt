find_package(Threads REQUIRED)
file(READ "${PROJECT_SOURCE_DIR}/config/admin-templates.json" FIREFLY_ADMIN_TEMPLATES)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/config/admin-templates.json")
configure_file(AdminTemplates.h.in AdminTemplates.h @ONLY)
execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE FIREFLY_BUILD_HEAD OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND git status --porcelain --untracked-files=normal WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE FIREFLY_BUILD_STATUS OUTPUT_STRIP_TRAILING_WHITESPACE)
set(FIREFLY_BUILD_DIRTY false)
if(FIREFLY_BUILD_STATUS)
    set(FIREFLY_BUILD_DIRTY true)
endif()
string(TIMESTAMP FIREFLY_BUILD_TIME "%Y-%m-%dT%H:%M:%SZ" UTC)
# Enumerate source subtrees without hashing frontend dependencies/build outputs.
# A recursive src/* glob would start monitoring node_modules and reconfigure on npm ci.
file(GLOB FIREFLY_SOURCE_CHILDREN CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/*")
set(FIREFLY_BUILD_INPUTS "")
foreach(child IN LISTS FIREFLY_SOURCE_CHILDREN)
    if(IS_DIRECTORY "${child}" AND NOT child STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}")
        file(GLOB_RECURSE child_inputs CONFIGURE_DEPENDS "${child}/*")
        list(APPEND FIREFLY_BUILD_INPUTS ${child_inputs})
    elseif(NOT IS_DIRECTORY "${child}")
        list(APPEND FIREFLY_BUILD_INPUTS "${child}")
    endif()
endforeach()
file(GLOB admin_inputs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/*.h" "${CMAKE_CURRENT_SOURCE_DIR}/*.in" "${CMAKE_CURRENT_SOURCE_DIR}/*.txt" "${CMAKE_CURRENT_SOURCE_DIR}/frontend/*.json" "${CMAKE_CURRENT_SOURCE_DIR}/frontend/*.ts" "${CMAKE_CURRENT_SOURCE_DIR}/frontend/*.html")
file(GLOB_RECURSE other_inputs CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/include/*" "${PROJECT_SOURCE_DIR}/config/*" "${PROJECT_SOURCE_DIR}/third_party/*" "${CMAKE_CURRENT_SOURCE_DIR}/frontend/src/*")
list(APPEND FIREFLY_BUILD_INPUTS ${admin_inputs} ${other_inputs})
list(APPEND FIREFLY_BUILD_INPUTS "${PROJECT_SOURCE_DIR}/CMakeLists.txt" "${PROJECT_SOURCE_DIR}/scripts/package-admin-v2.py")
list(SORT FIREFLY_BUILD_INPUTS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FIREFLY_BUILD_INPUTS})
set(FIREFLY_SOURCE_MANIFEST "")
foreach(input IN LISTS FIREFLY_BUILD_INPUTS)
    file(SHA256 "${input}" digest)
    string(APPEND FIREFLY_SOURCE_MANIFEST "${input}:${digest}\n")
endforeach()
string(SHA256 FIREFLY_BUILD_SOURCE "${FIREFLY_SOURCE_MANIFEST}")
add_library(firefly_execution
    ../execution/MockDeviceExecutor.cpp
    ../execution/BoundDeviceExecutor.cpp
    ../execution/BindingResolver.cpp
    ../execution/ModbusHardwareExecutor.cpp
    ../execution/HttpHardwareExecutor.cpp
    ../execution/MqttHardwareExecutor.cpp
    ../execution/MqttPublishProcess.cpp
    ../execution/MqttConnectionProbe.cpp
    ../execution/MqttCredentials.cpp
    ../execution/DeviceStateStore.cpp)
target_link_libraries(firefly_execution PUBLIC firefly_domain)
option(FIREFLY_ENABLE_MQTT "Build MQTT executor with preinstalled libmosquitto (no downloads)" OFF)
if(FIREFLY_ENABLE_MQTT)
    find_path(FIREFLY_MOSQUITTO_INCLUDE_DIR mosquitto.h)
    find_library(FIREFLY_MOSQUITTO_LIBRARY NAMES mosquitto)
    if(NOT FIREFLY_MOSQUITTO_INCLUDE_DIR OR NOT FIREFLY_MOSQUITTO_LIBRARY)
        message(FATAL_ERROR "FIREFLY_ENABLE_MQTT requires libmosquitto headers/library, provisioned offline")
    endif()
    target_compile_definitions(firefly_execution PRIVATE FIREFLY_WITH_MOSQUITTO=1)
    target_include_directories(firefly_execution PRIVATE "${FIREFLY_MOSQUITTO_INCLUDE_DIR}")
    target_link_libraries(firefly_execution PUBLIC "${FIREFLY_MOSQUITTO_LIBRARY}")
endif()
target_include_directories(firefly_execution SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
target_compile_options(firefly_execution PRIVATE -Wall -Wextra -Wpedantic)
add_library(firefly_admin_core ../dialogue/OperationalDialogue.cpp RuntimeGeneration.cpp PowerPlan.cpp RuntimeWorker.cpp Api.cpp CloudPrivacy.cpp LocalMqttBrokerControl.cpp AdminLanguage.cpp AdminDraft.cpp AdminPlan.cpp AdminCopilot.cpp AdminTranscriber.cpp HealthModel.cpp)
target_link_libraries(firefly_admin_core PUBLIC firefly_core firefly_execution firefly_voice_core Threads::Threads)
target_include_directories(firefly_admin_core SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
target_include_directories(firefly_admin_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(firefly_admin_core PRIVATE -Wall -Wextra -Wpedantic)
option(FIREFLY_ENABLE_CLOUD "Enable opt-in cloud model profiles for firefly-demo" OFF)
if(FIREFLY_ENABLE_CLOUD)
    find_package(CURL REQUIRED)
    target_sources(firefly_admin_core PRIVATE CloudChat.cpp SelectableModel.cpp)
    target_link_libraries(firefly_admin_core PRIVATE CURL::libcurl)
    target_compile_definitions(firefly_admin_core PUBLIC FIREFLY_ENABLE_CLOUD)
endif()
add_library(firefly_admin_transport Ipc.cpp HttpServer.cpp NetworkPolicy.cpp)
target_link_libraries(firefly_admin_transport PUBLIC firefly_admin_core)
target_include_directories(firefly_admin_transport SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
target_include_directories(firefly_admin_transport PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set(FIREFLY_ADMIN_DIST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/frontend/dist" CACHE PATH "Prebuilt offline Admin dist; never installs npm dependencies.")
if(NOT FIREFLY_ADMIN_DIST_DIR)
    message(FATAL_ERROR "Web Admin requires the Vue production dist. Build the frontend or disable FIREFLY_BUILD_ADMIN for a core-only build.")
endif()
get_filename_component(FIREFLY_ADMIN_DIST_DIR "${FIREFLY_ADMIN_DIST_DIR}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
if(NOT EXISTS "${FIREFLY_ADMIN_DIST_DIR}/firefly-assets.json")
    message(FATAL_ERROR "Admin dist missing firefly-assets.json. Run npm run build with existing frontend dependencies, or supply FIREFLY_ADMIN_DIST_DIR from the same release.")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(v2_assets "${CMAKE_CURRENT_BINARY_DIR}/AdminV2Bundle.h")
file(GLOB_RECURSE v2_inputs CONFIGURE_DEPENDS "${FIREFLY_ADMIN_DIST_DIR}/*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${v2_inputs})
set(FIREFLY_ASSETS_MANIFEST "")
list(SORT v2_inputs)
foreach(input IN LISTS v2_inputs)
    file(SHA256 "${input}" digest)
    file(RELATIVE_PATH relative "${FIREFLY_ADMIN_DIST_DIR}" "${input}")
    string(APPEND FIREFLY_ASSETS_MANIFEST "${relative}:${digest}\n")
endforeach()
string(SHA256 FIREFLY_BUILD_ASSETS "${FIREFLY_ASSETS_MANIFEST}")
# Keep changing commit and asset metadata out of RuntimeWorker.cpp to avoid recompiling it on every commit.
configure_file(AdminBuild.h AdminBuild.h COPYONLY)
configure_file(AdminBuild.cpp.in AdminBuild.cpp @ONLY)
target_sources(firefly_admin_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/AdminBuild.cpp")
add_custom_command(OUTPUT "${v2_assets}"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/package-admin-v2.py" "${FIREFLY_ADMIN_DIST_DIR}" "${v2_assets}"
    DEPENDS ${v2_inputs} "${PROJECT_SOURCE_DIR}/scripts/package-admin-v2.py"
    COMMENT "Verifying and embedding Admin static allowlist" VERBATIM)
target_sources(firefly_admin_transport PRIVATE "${v2_assets}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/AdminV2Assets.h" CONTENT "#pragma once\n#include \"AdminV2Bundle.h\"\n")
target_compile_options(firefly_admin_transport PRIVATE -Wall -Wextra -Wpedantic)
# The privileged broker-controller is a separate executable. Never run this
# service from the unprivileged Web Admin process; do not install/enable it
# through CMake or the generic Firefly voice release tool.
option(FIREFLY_BUILD_LOCAL_MQTT_CONTROLLER "Build separate Mosquitto control helper (manual provisioning only)" OFF)
if(FIREFLY_BUILD_LOCAL_MQTT_CONTROLLER)
    add_executable(firefly-mqtt-control-helper MqttBrokerControlHelper.cpp)
    target_compile_options(firefly-mqtt-control-helper PRIVATE -Wall -Wextra -Wpedantic)
endif()
# Disposable CONNECT probe worker isolates its blocking libc DNS. Keep it
# adjacent to firefly-admin, firefly-demo and CPU test executables. Packaging/UID acceptance is a separate M20 #37 gate.
add_executable(firefly-mqtt-probe-worker ../execution/MqttProbeWorker.cpp)
target_link_libraries(firefly-mqtt-probe-worker PRIVATE firefly_execution)
target_include_directories(firefly-mqtt-probe-worker SYSTEM PRIVATE
    "${PROJECT_SOURCE_DIR}/third_party")
target_compile_options(firefly-mqtt-probe-worker PRIVATE -Wall -Wextra -Wpedantic)
set_target_properties(firefly-mqtt-probe-worker PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
# The supervisor deliberately rejects group/world-writable helpers. Linkers
# otherwise inherit the caller's umask (e.g. 0002 -> 0775), so a successful
# developer build could produce a worker which its own supervisor cannot use.
# Keep CMake 3.16 compatibility; file(CHMOD) requires a newer CMake.
find_program(FIREFLY_CHMOD_EXECUTABLE NAMES chmod)
if(NOT FIREFLY_CHMOD_EXECUTABLE)
    message(FATAL_ERROR "chmod is required to protect the MQTT probe worker")
endif()
add_custom_command(TARGET firefly-mqtt-probe-worker POST_BUILD
    COMMAND "${FIREFLY_CHMOD_EXECUTABLE}" 0755 "$<TARGET_FILE:firefly-mqtt-probe-worker>"
    COMMENT "Protecting the MQTT probe worker executable"
    VERBATIM)
# Operational command workers supervise DNS/connect/one publish/ACK as one
# absolute budget. Both executable directories need a protected sibling.
add_executable(firefly-mqtt-publish-worker ../execution/MqttPublishWorker.cpp)
target_link_libraries(firefly-mqtt-publish-worker PRIVATE firefly_execution)
target_include_directories(firefly-mqtt-publish-worker SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
target_compile_options(firefly-mqtt-publish-worker PRIVATE -Wall -Wextra -Wpedantic)
if(FIREFLY_ENABLE_MQTT)
    target_compile_definitions(firefly-mqtt-publish-worker PRIVATE FIREFLY_WITH_MOSQUITTO=1)
    target_include_directories(firefly-mqtt-publish-worker PRIVATE "${FIREFLY_MOSQUITTO_INCLUDE_DIR}")
endif()
set_target_properties(firefly-mqtt-publish-worker PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
add_custom_command(TARGET firefly-mqtt-publish-worker POST_BUILD
    COMMAND "${FIREFLY_CHMOD_EXECUTABLE}" 0755 "$<TARGET_FILE:firefly-mqtt-publish-worker>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:firefly-mqtt-publish-worker>"
            "${CMAKE_CURRENT_BINARY_DIR}/firefly-mqtt-publish-worker"
    COMMAND "${FIREFLY_CHMOD_EXECUTABLE}" 0755 "${CMAKE_CURRENT_BINARY_DIR}/firefly-mqtt-publish-worker"
    VERBATIM)
add_executable(firefly-admin Main.cpp)
target_link_libraries(firefly-admin PRIVATE firefly_admin_transport)
add_dependencies(firefly-admin firefly-mqtt-probe-worker)
set_target_properties(firefly-admin PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
if(FIREFLY_BUILD_ASSISTANT)
    add_executable(firefly-demo DemoMain.cpp)
    target_link_libraries(firefly-demo PRIVATE firefly_admin_transport firefly_rkllm)
    add_dependencies(firefly-demo firefly-mqtt-probe-worker)
    set_target_properties(firefly-demo PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
    target_compile_options(firefly-demo PRIVATE -Wall -Wextra -Wpedantic)
    if(FIREFLY_BUILD_VOICE)
        target_compile_definitions(firefly-demo PRIVATE FIREFLY_WITH_VOICE)
        target_link_libraries(firefly-demo PRIVATE firefly_speech)
        if(BUILD_TESTING)
            add_executable(operational_voice_native DemoMain.cpp)
            target_link_libraries(operational_voice_native PRIVATE firefly_admin_transport firefly_rkllm firefly_speech)
            target_compile_definitions(operational_voice_native PRIVATE FIREFLY_WITH_VOICE FIREFLY_TEST_VOICE_REPLAY)
            target_include_directories(operational_voice_native PRIVATE "${PROJECT_SOURCE_DIR}/tests/voice" "${SHERPA_ONNX_INCLUDE_DIR}")
            set_target_properties(operational_voice_native PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
            add_dependencies(operational_voice_native firefly-mqtt-probe-worker firefly-mqtt-publish-worker)
        endif()
    endif()
    # Build-tree RUNPATH stays absolute so ./build/firefly-demo can find the SDK.
    # cmake --install rewrites it to $ORIGIN/../lib for the relocatable package.
    set_target_properties(firefly-demo PROPERTIES
        INSTALL_RPATH "\$ORIGIN/../lib"
        INSTALL_RPATH_USE_LINK_PATH OFF
        BUILD_WITH_INSTALL_RPATH OFF)
    add_executable(firefly-admin-runtime WorkerMain.cpp)
    target_link_libraries(firefly-admin-runtime PRIVATE firefly_admin_transport firefly_rkllm)
    set_target_properties(firefly-admin-runtime PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()
if(BUILD_TESTING)
    add_executable(operational_voice_fixture "${PROJECT_SOURCE_DIR}/tests/voice/OperationalFixture.cpp")
    target_link_libraries(operational_voice_fixture PRIVATE firefly_admin_transport)
    target_include_directories(operational_voice_fixture PRIVATE "${PROJECT_SOURCE_DIR}/src/admin")
    target_include_directories(operational_voice_fixture SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME VoiceInputHttp COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/voice/VoiceInputHttpTests.py" $<TARGET_FILE:operational_voice_fixture> "${PROJECT_SOURCE_DIR}")
    add_test(NAME OperationalVoiceHttp COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/voice/OperationalHttpTests.py" $<TARGET_FILE:operational_voice_fixture> "${PROJECT_SOURCE_DIR}")
    set_tests_properties(OperationalVoiceHttp PROPERTIES TIMEOUT 60)
    add_test(NAME OperationalFeedbackHttp COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/voice/OperationalFeedbackHttpTests.py" $<TARGET_FILE:operational_voice_fixture> "${PROJECT_SOURCE_DIR}")
    set_tests_properties(OperationalFeedbackHttp PROPERTIES TIMEOUT 30)
    add_executable(operational_dialogue_tests "${PROJECT_SOURCE_DIR}/tests/voice/OperationalDialogueTests.cpp")
    target_link_libraries(operational_dialogue_tests PRIVATE firefly_admin_core)
    target_include_directories(operational_dialogue_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(operational_dialogue_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME OperationalDialogue COMMAND operational_dialogue_tests "${PROJECT_SOURCE_DIR}")
    add_executable(operational_review_tests "${PROJECT_SOURCE_DIR}/tests/voice/OperationalReviewTests.cpp")
    target_link_libraries(operational_review_tests PRIVATE firefly_admin_core)
    target_include_directories(operational_review_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(operational_review_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME OperationalDialogueReview COMMAND operational_review_tests "${PROJECT_SOURCE_DIR}")
    add_executable(operational_feedback_tests "${PROJECT_SOURCE_DIR}/tests/voice/OperationalFeedbackTests.cpp")
    target_link_libraries(operational_feedback_tests PRIVATE firefly_admin_core)
    target_include_directories(operational_feedback_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(operational_feedback_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME OperationalFeedback COMMAND operational_feedback_tests "${PROJECT_SOURCE_DIR}")
    foreach(part Speaker Sentence)
        add_executable(f2_${part}_tests "${PROJECT_SOURCE_DIR}/tests/voice/f2/${part}Tests.cpp")
        target_include_directories(f2_${part}_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/voice" "${PROJECT_SOURCE_DIR}/tests/voice/f2/include")
        target_include_directories(f2_${part}_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
        target_compile_options(f2_${part}_tests PRIVATE -UNDEBUG)
        target_link_libraries(f2_${part}_tests PRIVATE Threads::Threads)
        add_test(NAME F2${part} COMMAND f2_${part}_tests)
    endforeach()
    add_executable(f2_output_tests "${PROJECT_SOURCE_DIR}/tests/voice/f2/OutputTests.cpp"
        "${PROJECT_SOURCE_DIR}/src/voice/F2SpeechOutput.cpp")
    add_dependencies(f2_output_tests firefly_f2_stock)
    target_include_directories(f2_output_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/voice/f2/include" "${PROJECT_BINARY_DIR}/generated")
    target_include_directories(f2_output_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(f2_output_tests PRIVATE -UNDEBUG)
    target_link_libraries(f2_output_tests PRIVATE firefly_config Threads::Threads)
    add_test(NAME F2Output COMMAND f2_output_tests)
    add_test(NAME F2StockIntegrity COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/voice/f2/StockTests.py" "${PROJECT_SOURCE_DIR}")
    add_executable(admin_tests "${PROJECT_SOURCE_DIR}/tests/admin/AdminTests.cpp")
    target_link_libraries(admin_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(admin_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME AdminGenerationApi COMMAND admin_tests "${PROJECT_SOURCE_DIR}")
    # A separate unprivileged helper test binary is compiled with explicit
    # test-only systemctl injection. The production helper does not recognize
    # these runtime overrides.
    add_executable(firefly-mqtt-control-helper-test MqttBrokerControlHelper.cpp)
    target_compile_definitions(firefly-mqtt-control-helper-test
        PRIVATE FIREFLY_MQTT_CONTROL_TEST_ONLY=1)
    target_compile_options(firefly-mqtt-control-helper-test
        PRIVATE -Wall -Wextra -Wpedantic)
    add_executable(mqtt_local_control_tests
        "${PROJECT_SOURCE_DIR}/tests/admin/MqttLocalControlTests.cpp")
    target_link_libraries(mqtt_local_control_tests PRIVATE firefly_admin_core)
    target_include_directories(mqtt_local_control_tests PRIVATE
        "${PROJECT_SOURCE_DIR}/tests/admin"
        "${PROJECT_SOURCE_DIR}/src/admin")
    target_include_directories(mqtt_local_control_tests SYSTEM PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(mqtt_local_control_tests PRIVATE -Wall -Wextra -Wpedantic)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME MqttLocalBrokerControl COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/MqttLocalControlFixture.py"
        $<TARGET_FILE:firefly-mqtt-control-helper-test>
        $<TARGET_FILE:mqtt_local_control_tests>
        "${PROJECT_SOURCE_DIR}")
    set_tests_properties(MqttLocalBrokerControl PROPERTIES TIMEOUT 40)
    add_test(NAME MqttLocalBrokerStaging COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/MqttLocalStagingTests.py"
        "${PROJECT_SOURCE_DIR}")
    set_tests_properties(MqttLocalBrokerStaging PROPERTIES TIMEOUT 20)
    add_executable(mqtt_credential_tests
        "${PROJECT_SOURCE_DIR}/tests/admin/MqttCredentialTests.cpp")
    target_link_libraries(mqtt_credential_tests PRIVATE firefly_admin_core)
    if(FIREFLY_ENABLE_MQTT)
        target_compile_definitions(mqtt_credential_tests PRIVATE FIREFLY_G2_MQTT_AVAILABLE=1)
    endif()
    target_include_directories(mqtt_credential_tests SYSTEM PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(mqtt_credential_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME MqttCredentialLifecycle COMMAND mqtt_credential_tests "${PROJECT_SOURCE_DIR}")
    add_executable(mqtt_probe_tests
        "${PROJECT_SOURCE_DIR}/tests/admin/MqttProbeTests.cpp")
    target_link_libraries(mqtt_probe_tests PRIVATE firefly_admin_core)
    add_dependencies(mqtt_probe_tests firefly-mqtt-probe-worker)
    set_target_properties(mqtt_probe_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
    target_include_directories(mqtt_probe_tests PRIVATE
        "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(mqtt_probe_tests SYSTEM PRIVATE
        "${PROJECT_SOURCE_DIR}/third_party")
    if(FIREFLY_ENABLE_MQTT)
        target_compile_definitions(mqtt_probe_tests PRIVATE FIREFLY_G2_MQTT_AVAILABLE=1)
    endif()
    target_compile_options(mqtt_probe_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME MqttConnectProbe COMMAND mqtt_probe_tests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(MqttConnectProbe PROPERTIES TIMEOUT 25)
    option(FIREFLY_MQTT_NAMESPACE_TESTS
        "Run real DNS/process MQTT acceptance in rootless Linux namespaces" OFF)
    if(FIREFLY_MQTT_NAMESPACE_TESTS)
        if(NOT FIREFLY_ENABLE_MQTT OR NOT FIREFLY_TEST_MOSQUITTO_SERVER OR
           (NOT FIREFLY_HOST_OFFLINE_TESTS AND NOT FIREFLY_MQTT_PACKAGE_ROOT))
            message(FATAL_ERROR "MQTT namespace tests require explicit host-offline or offline-package provisioning, MQTT=ON and a test Mosquitto")
        endif()
        find_program(FIREFLY_UNSHARE_EXECUTABLE NAMES unshare)
        find_program(FIREFLY_MOUNT_EXECUTABLE NAMES mount)
        find_program(FIREFLY_IP_EXECUTABLE NAMES ip)
        if(NOT FIREFLY_UNSHARE_EXECUTABLE OR NOT FIREFLY_MOUNT_EXECUTABLE OR
           NOT FIREFLY_IP_EXECUTABLE)
            message(FATAL_ERROR "MQTT namespace tests require unshare, mount and ip")
        endif()
        add_executable(mqtt_probe_http_fixture
            "${PROJECT_SOURCE_DIR}/tests/admin/MqttProbeHttpFixture.cpp")
        target_link_libraries(mqtt_probe_http_fixture PRIVATE firefly_admin_transport)
        target_include_directories(mqtt_probe_http_fixture PRIVATE
            "${PROJECT_SOURCE_DIR}/tests/admin" "${CMAKE_CURRENT_SOURCE_DIR}")
        target_include_directories(mqtt_probe_http_fixture SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
        target_link_options(mqtt_probe_http_fixture PRIVATE
            "-Wl,--wrap=posix_spawn" "-Wl,--wrap=kill" "-Wl,--wrap=waitpid")
        add_dependencies(mqtt_probe_http_fixture firefly-mqtt-probe-worker)
        set_target_properties(mqtt_probe_http_fixture PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
        add_test(NAME MqttProbeDnsIsolation COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/admin/MqttProbeDnsIsolation.py"
            --server "$<TARGET_FILE:mqtt_probe_http_fixture>"
            --root "${PROJECT_SOURCE_DIR}" --mosquitto "${FIREFLY_TEST_MOSQUITTO_SERVER}"
            --unshare "${FIREFLY_UNSHARE_EXECUTABLE}"
            --mount "${FIREFLY_MOUNT_EXECUTABLE}" --ip "${FIREFLY_IP_EXECUTABLE}")
        set_tests_properties(MqttProbeDnsIsolation PROPERTIES TIMEOUT 35 LABELS "isolated;rootless;mqtt")
        add_executable(mqtt_execution_fixture "${PROJECT_SOURCE_DIR}/tests/execution/MqttExecutionFixture.cpp")
        target_link_libraries(mqtt_execution_fixture PRIVATE firefly_admin_core)
        target_include_directories(mqtt_execution_fixture SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
        set_target_properties(mqtt_execution_fixture PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
        add_test(NAME MqttExecutionDnsIsolation COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/execution/MqttExecutionDnsIsolation.py"
            --http "$<TARGET_FILE:mqtt_probe_http_fixture>" --direct "$<TARGET_FILE:mqtt_execution_fixture>"
            --root "${PROJECT_SOURCE_DIR}" --mosquitto "${FIREFLY_TEST_MOSQUITTO_SERVER}")
        set_tests_properties(MqttExecutionDnsIsolation PROPERTIES TIMEOUT 50 LABELS "isolated;rootless;mqtt")
    endif()
    add_executable(health_reliability_tests "${PROJECT_SOURCE_DIR}/tests/admin/HealthReliabilityTests.cpp")
    target_link_libraries(health_reliability_tests PRIVATE firefly_admin_core)
    target_include_directories(health_reliability_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(health_reliability_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(health_reliability_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME HealthReliability COMMAND health_reliability_tests "${PROJECT_SOURCE_DIR}")
    add_executable(admin_fake_worker "${PROJECT_SOURCE_DIR}/tests/admin/FakeWorker.cpp")
    target_link_libraries(admin_fake_worker PRIVATE firefly_admin_transport)
    target_include_directories(admin_fake_worker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(admin_fake_worker SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME AdminHttp COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/HttpTests.py" $<TARGET_FILE:firefly-admin> $<TARGET_FILE:admin_fake_worker> "${PROJECT_SOURCE_DIR}")
    add_test(NAME ConnectionAdmin COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/ConnectionAdminTests.py" $<TARGET_FILE:firefly-admin> $<TARGET_FILE:admin_fake_worker> "${PROJECT_SOURCE_DIR}")
    if(FIREFLY_BUILD_ASSISTANT)
        add_executable(rkllm_context_refresh_tests "${PROJECT_SOURCE_DIR}/tests/admin/RkllmContextRefreshTests.cpp"
            "${PROJECT_SOURCE_DIR}/tests/FakeRkllmRuntime.cpp" "${PROJECT_SOURCE_DIR}/src/RkllmEngine.cpp")
        target_include_directories(rkllm_context_refresh_tests PRIVATE "${RKLLM_INCLUDE_DIR}" "${PROJECT_SOURCE_DIR}/tests")
        target_link_libraries(rkllm_context_refresh_tests PRIVATE firefly_core Threads::Threads)
        target_compile_options(rkllm_context_refresh_tests PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME RkllmContextRefresh COMMAND rkllm_context_refresh_tests)
    endif()
endif()
if(BUILD_TESTING)
    add_executable(execution_tests "${PROJECT_SOURCE_DIR}/tests/execution/ExecutionTests.cpp")
    target_link_libraries(execution_tests PRIVATE firefly_admin_core)
    target_include_directories(execution_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(execution_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME MockExecutionUnifiedRuntime COMMAND execution_tests "${PROJECT_SOURCE_DIR}")
    add_executable(modbus_test_driver "${PROJECT_SOURCE_DIR}/tests/execution/ModbusDriver.cpp")
    target_link_libraries(modbus_test_driver PRIVATE firefly_execution)
    target_include_directories(modbus_test_driver SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME ModbusIsolatedIntegration COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/execution/ModbusIntegrationTests.py" $<TARGET_FILE:modbus_test_driver> "${PROJECT_SOURCE_DIR}")
    set_tests_properties(ModbusIsolatedIntegration PROPERTIES TIMEOUT 60)
    add_executable(setup_real_model_driver "${PROJECT_SOURCE_DIR}/tests/admin/SetupRealModelDriver.cpp")
    target_link_libraries(setup_real_model_driver PRIVATE firefly_admin_core)
    target_include_directories(setup_real_model_driver SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    if(FIREFLY_ENABLE_CLOUD)
        # Link the real transport into this executable so --wrap always redirects
        # its HTTPS requests to the test server, including shared-library builds.
        add_executable(cloud_chat_tests "${PROJECT_SOURCE_DIR}/tests/admin/CloudChatTests.cpp" CloudChat.cpp)
        target_compile_features(cloud_chat_tests PRIVATE cxx_std_17)
        target_include_directories(cloud_chat_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/include")
        target_include_directories(cloud_chat_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
        target_link_libraries(cloud_chat_tests PRIVATE CURL::libcurl)
        target_link_options(cloud_chat_tests PRIVATE -Wl,--wrap=curl_easy_perform)
        add_test(NAME CloudChat COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/CloudChatTests.py" $<TARGET_FILE:cloud_chat_tests>)
        set_tests_properties(CloudChat PROPERTIES TIMEOUT 30)
        add_executable(cloud_model_tests "${PROJECT_SOURCE_DIR}/tests/admin/CloudModelTests.cpp")
        target_include_directories(cloud_model_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_include_directories(cloud_model_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
        target_link_libraries(cloud_model_tests PRIVATE firefly_admin_core)
        add_test(NAME CloudModelSelection COMMAND cloud_model_tests "${PROJECT_SOURCE_DIR}")
        set_tests_properties(CloudModelSelection PROPERTIES TIMEOUT 30)
    endif()
    add_executable(setup_document_tests "${PROJECT_SOURCE_DIR}/tests/admin/SetupDocumentTests.cpp")
    target_link_libraries(setup_document_tests PRIVATE firefly_admin_core)
    target_include_directories(setup_document_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(setup_document_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME SetupDocument COMMAND setup_document_tests "${PROJECT_SOURCE_DIR}")
    add_executable(setup_source_contract_tests "${PROJECT_SOURCE_DIR}/tests/admin/SetupSourceContractTests.cpp")
    target_link_libraries(setup_source_contract_tests PRIVATE firefly_admin_core)
    if(FIREFLY_ENABLE_MQTT)
        target_compile_definitions(setup_source_contract_tests PRIVATE FIREFLY_G2_MQTT_AVAILABLE=1)
    endif()
    target_include_directories(setup_source_contract_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(setup_source_contract_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME SetupSourceContract COMMAND setup_source_contract_tests "${PROJECT_SOURCE_DIR}")
    add_executable(connectivity_config_tests "${PROJECT_SOURCE_DIR}/tests/execution/ConnectivityConfigTests.cpp")
    target_link_libraries(connectivity_config_tests PRIVATE firefly_admin_core)
    target_include_directories(connectivity_config_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME ConnectivityConfig COMMAND connectivity_config_tests "${PROJECT_SOURCE_DIR}")
    add_executable(hardware_binding_tests "${PROJECT_SOURCE_DIR}/tests/execution/HardwareBindingTests.cpp")
    target_link_libraries(hardware_binding_tests PRIVATE firefly_admin_core)
    target_include_directories(hardware_binding_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_include_directories(hardware_binding_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_compile_options(hardware_binding_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME HardwareBindings COMMAND hardware_binding_tests "${PROJECT_SOURCE_DIR}")
    add_executable(mqtt_observation_tests "${PROJECT_SOURCE_DIR}/tests/execution/MqttObservationTests.cpp")
    target_link_libraries(mqtt_observation_tests PRIVATE firefly_admin_core)
    target_include_directories(mqtt_observation_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME MqttObservationSafety COMMAND mqtt_observation_tests "${PROJECT_SOURCE_DIR}")
    if(FIREFLY_ENABLE_MQTT)
        # Compiles only with the actual pre-provisioned libmosquitto headers and
        # library. The broker test is registered only when the real broker binary
        # exists; it never starts a system or production service.
        add_executable(mqtt_broker_integration_tests
            "${PROJECT_SOURCE_DIR}/tests/execution/MqttBrokerIntegrationTests.cpp")
        target_link_libraries(mqtt_broker_integration_tests
            PRIVATE firefly_admin_core "${FIREFLY_MOSQUITTO_LIBRARY}")
        target_include_directories(mqtt_broker_integration_tests PRIVATE
            "${FIREFLY_MOSQUITTO_INCLUDE_DIR}")
        target_include_directories(mqtt_broker_integration_tests SYSTEM PRIVATE
            "${PROJECT_SOURCE_DIR}/third_party")
        target_compile_options(mqtt_broker_integration_tests PRIVATE -Wall -Wextra -Wpedantic)
        find_program(FIREFLY_TEST_MOSQUITTO_SERVER NAMES mosquitto)
        if(FIREFLY_TEST_MOSQUITTO_SERVER)
            add_test(NAME MqttBrokerIntegration COMMAND
                "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/execution/MqttBrokerFixture.py"
                $<TARGET_FILE:mqtt_broker_integration_tests>
                "${PROJECT_SOURCE_DIR}"
                "${FIREFLY_TEST_MOSQUITTO_SERVER}")
            set_tests_properties(MqttBrokerIntegration PROPERTIES TIMEOUT 70)
            add_test(NAME MqttInitialBrokerRecovery COMMAND
                "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/execution/MqttInitialRecoveryFixture.py"
                $<TARGET_FILE:mqtt_broker_integration_tests>
                "${PROJECT_SOURCE_DIR}"
                "${FIREFLY_TEST_MOSQUITTO_SERVER}")
            set_tests_properties(MqttInitialBrokerRecovery PROPERTIES TIMEOUT 55)
        else()
            message(STATUS "MqttBrokerIntegration NOT_RUN: no provisioned mosquitto binary")
        endif()
    endif()
    add_executable(device_state_tests "${PROJECT_SOURCE_DIR}/tests/execution/DeviceStateTests.cpp")
    target_link_libraries(device_state_tests PRIVATE firefly_admin_core)
    target_include_directories(device_state_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_include_directories(device_state_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_compile_options(device_state_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME DeviceStateLifecycle COMMAND device_state_tests "${PROJECT_SOURCE_DIR}")
    add_test(NAME Esp32Heartbeat COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/esp32/HeartbeatTests.py" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(Esp32Heartbeat PROPERTIES TIMEOUT 40)
    add_executable(v1_prototype_tests "${PROJECT_SOURCE_DIR}/tests/execution/V1PrototypeTests.cpp")
    target_link_libraries(v1_prototype_tests PRIVATE firefly_admin_core)
    target_include_directories(v1_prototype_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_include_directories(v1_prototype_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_compile_options(v1_prototype_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME V1PrototypePipeline COMMAND v1_prototype_tests "${PROJECT_SOURCE_DIR}")
endif()

if(BUILD_TESTING AND FIREFLY_BUILD_VOICE)
    add_executable(unified_speech_replay_tests "${PROJECT_SOURCE_DIR}/tests/execution/UnifiedSpeechReplayTests.cpp")
    target_include_directories(unified_speech_replay_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SHERPA_ONNX_INCLUDE_DIR}")
    target_include_directories(unified_speech_replay_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_link_libraries(unified_speech_replay_tests PRIVATE firefly_admin_core firefly_speech firefly_rkllm firefly_runtime_config firefly_compact_v1_adapter "${SHERPA_ONNX_LIBRARY}")
    set_target_properties(unified_speech_replay_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()
if(BUILD_TESTING AND FIREFLY_BUILD_ASSISTANT)
    add_executable(resource_setup_tests "${PROJECT_SOURCE_DIR}/tests/admin/ResourceSetupTests.cpp"
        "${PROJECT_SOURCE_DIR}/tests/FakeRkllmRuntime.cpp" "${PROJECT_SOURCE_DIR}/src/RkllmEngine.cpp")
    target_include_directories(resource_setup_tests PRIVATE "${RKLLM_INCLUDE_DIR}" "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(resource_setup_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_link_libraries(resource_setup_tests PRIVATE firefly_admin_core)
    target_compile_options(resource_setup_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME ResourceAwareSetup COMMAND resource_setup_tests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(ResourceAwareSetup PROPERTIES TIMEOUT 20)
    add_executable(unified_http_test_app DemoMain.cpp "${PROJECT_SOURCE_DIR}/src/RkllmEngine.cpp" "${PROJECT_SOURCE_DIR}/tests/FakeRkllmRuntime.cpp")
    target_include_directories(unified_http_test_app PRIVATE "${RKLLM_INCLUDE_DIR}" "${PROJECT_SOURCE_DIR}/tests")
    target_compile_definitions(unified_http_test_app PRIVATE FIREFLY_TEST_SETUP_RESOURCES)
    target_link_libraries(unified_http_test_app PRIVATE firefly_admin_transport)
    add_test(NAME ConnectivityHttp COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/execution/ConnectivityHttpTests.py" $<TARGET_FILE:unified_http_test_app> "${PROJECT_SOURCE_DIR}")
    add_test(NAME UnifiedHttp COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/execution/UnifiedHttpTests.py" $<TARGET_FILE:unified_http_test_app> "${PROJECT_SOURCE_DIR}")
    add_test(NAME AdminNetworkSecurity COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/NetworkSecurityTests.py" $<TARGET_FILE:firefly-admin> $<TARGET_FILE:admin_fake_worker> "${PROJECT_SOURCE_DIR}" $<TARGET_FILE:firefly-demo> $<TARGET_FILE:unified_http_test_app>)
endif()

if(BUILD_TESTING)
    add_executable(admin_draft_tests "${PROJECT_SOURCE_DIR}/tests/admin11/AdminDraftTests.cpp")
    target_link_libraries(admin_draft_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_draft_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME GeneralizedAdmin COMMAND admin_draft_tests "${PROJECT_SOURCE_DIR}")
    add_executable(admin_copilot_tests "${PROJECT_SOURCE_DIR}/tests/admin12/AdminCopilotTests.cpp")
    target_link_libraries(admin_copilot_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_copilot_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party" "${PROJECT_SOURCE_DIR}/tests")
    add_test(NAME AdminCopilot COMMAND admin_copilot_tests "${PROJECT_SOURCE_DIR}")
    add_executable(admin_transcribe_tests "${PROJECT_SOURCE_DIR}/tests/admin13/AdminTranscribeTests.cpp")
    target_link_libraries(admin_transcribe_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_transcribe_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party" "${PROJECT_SOURCE_DIR}/tests")
    add_test(NAME AdminTranscribe COMMAND admin_transcribe_tests "${PROJECT_SOURCE_DIR}")
    add_executable(admin_retry_tests "${PROJECT_SOURCE_DIR}/tests/admin11/AdminRetryTests.cpp")
    target_link_libraries(admin_retry_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_retry_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME AdminSuggestionRetry COMMAND admin_retry_tests "${PROJECT_SOURCE_DIR}")
    add_executable(admin_dialogue_contract_tests "${PROJECT_SOURCE_DIR}/tests/admin/DialogueContractTests.cpp")
    target_link_libraries(admin_dialogue_contract_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_dialogue_contract_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(admin_dialogue_contract_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME AdminDialogueContract COMMAND admin_dialogue_contract_tests "${PROJECT_SOURCE_DIR}")
    find_program(FIREFLY_NODE_EXECUTABLE node)
endif()

if(BUILD_TESTING)
    add_executable(typed_mock_tests "${PROJECT_SOURCE_DIR}/tests/admin11/TypedMockTests.cpp")
    target_link_libraries(typed_mock_tests PRIVATE firefly_admin_core firefly_compact_v1_adapter)
    target_include_directories(typed_mock_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME TypedMockConfiguration COMMAND typed_mock_tests "${PROJECT_SOURCE_DIR}")
endif()

if(FIREFLY_BUILD_ASSISTANT)
    add_executable(firefly-latency-benchmark "${PROJECT_SOURCE_DIR}/benchmarks/qwen-latency/Benchmark.cpp")
    target_link_libraries(firefly-latency-benchmark PRIVATE firefly_admin_core firefly_rkllm)
    target_include_directories(firefly-latency-benchmark SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    set_target_properties(firefly-latency-benchmark PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()
if(BUILD_TESTING)
    add_executable(compact_action_tests "${PROJECT_SOURCE_DIR}/tests/llm/CompactActionTests.cpp")
    target_link_libraries(compact_action_tests PRIVATE firefly_admin_core)
    target_include_directories(compact_action_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME CompactActionDecoder COMMAND compact_action_tests "${PROJECT_SOURCE_DIR}")
endif()

if(BUILD_TESTING AND FIREFLY_BUILD_VOICE AND FIREFLY_BUILD_ASSISTANT)
    # Explicit on-board acceptance harness; not run by CTest alongside another NPU owner.
    add_executable(wake_compact_replay "${PROJECT_SOURCE_DIR}/tests/execution/WakeCompactReplay.cpp")
    target_include_directories(wake_compact_replay PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${SHERPA_ONNX_INCLUDE_DIR}")
    target_include_directories(wake_compact_replay SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_link_libraries(wake_compact_replay PRIVATE firefly_admin_core firefly_speech firefly_rkllm "${SHERPA_ONNX_LIBRARY}")
    set_target_properties(wake_compact_replay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
    add_executable(alsa_acknowledgement_smoke "${PROJECT_SOURCE_DIR}/tests/AlsaAcknowledgementSmoke.cpp")
    target_link_libraries(alsa_acknowledgement_smoke PRIVATE firefly_speech)
    set_target_properties(alsa_acknowledgement_smoke PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()

if(BUILD_TESTING)
    add_executable(language_index_tests "${PROJECT_SOURCE_DIR}/tests/language/LanguageTests.cpp")
    target_link_libraries(language_index_tests PRIVATE firefly_admin_core)
    target_include_directories(language_index_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME LanguageIndex COMMAND language_index_tests "${PROJECT_SOURCE_DIR}")
    add_executable(power_intent_tests "${PROJECT_SOURCE_DIR}/tests/language/PowerIntentTests.cpp")
    target_link_libraries(power_intent_tests PRIVATE firefly_admin_core)
    target_include_directories(power_intent_tests PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME PowerIntent COMMAND power_intent_tests "${PROJECT_SOURCE_DIR}")
    add_executable(relative_brightness_tests "${PROJECT_SOURCE_DIR}/tests/admin/RelativeBrightnessTests.cpp")
    target_link_libraries(relative_brightness_tests PRIVATE firefly_admin_core)
    target_include_directories(relative_brightness_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME RelativeBrightness COMMAND relative_brightness_tests "${PROJECT_SOURCE_DIR}")
    add_executable(ai_synonym_setup_tests "${PROJECT_SOURCE_DIR}/tests/language/AISynonymSetupTests.cpp")
    target_link_libraries(ai_synonym_setup_tests PRIVATE firefly_admin_core)
    target_include_directories(ai_synonym_setup_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME AISynonymSetup COMMAND ai_synonym_setup_tests "${PROJECT_SOURCE_DIR}")
    add_executable(power_intent_http_fixture "${PROJECT_SOURCE_DIR}/tests/language/PowerIntentHttpFixture.cpp")
    target_link_libraries(power_intent_http_fixture PRIVATE firefly_admin_transport)
    target_include_directories(power_intent_http_fixture PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party")
    add_dependencies(power_intent_http_fixture firefly-mqtt-probe-worker firefly-mqtt-publish-worker)
    add_executable(language_composition_tests "${PROJECT_SOURCE_DIR}/tests/language/CompositionalTests.cpp")
    target_link_libraries(language_composition_tests PRIVATE firefly_admin_core)
    target_include_directories(language_composition_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME LanguageComposition COMMAND language_composition_tests "${PROJECT_SOURCE_DIR}")
    add_executable(grounding_authorization_tests "${PROJECT_SOURCE_DIR}/tests/language/GroundingAuthorizationTests.cpp")
    target_link_libraries(grounding_authorization_tests PRIVATE firefly_admin_core)
    target_include_directories(grounding_authorization_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(grounding_authorization_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME GroundingAuthorizationHttp COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/language/GroundingHttpTests.py"
        $<TARGET_FILE:grounding_authorization_tests> "${PROJECT_SOURCE_DIR}")
    set_tests_properties(GroundingAuthorizationHttp PROPERTIES TIMEOUT 600)
    if(FIREFLY_ENABLE_MQTT AND FIREFLY_TEST_MOSQUITTO_SERVER)
        add_test(NAME OperationalFeedbackMqtt COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/voice/OperationalFeedbackMqttTests.py"
            $<TARGET_FILE:operational_voice_fixture> "${PROJECT_SOURCE_DIR}" "${FIREFLY_TEST_MOSQUITTO_SERVER}")
        set_tests_properties(OperationalFeedbackMqtt PROPERTIES TIMEOUT 40 LABELS "isolated;mqtt")
        add_test(NAME GroundingAuthorizationMqtt COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/language/GroundingMqttTests.py"
            $<TARGET_FILE:grounding_authorization_tests> "${PROJECT_SOURCE_DIR}"
            "${FIREFLY_TEST_MOSQUITTO_SERVER}")
        set_tests_properties(GroundingAuthorizationMqtt PROPERTIES TIMEOUT 600 LABELS "isolated;mqtt")
    endif()
endif()

if(BUILD_TESTING)
    add_executable(language_index_benchmark "${PROJECT_SOURCE_DIR}/benchmarks/language-index/Benchmark.cpp")
    target_link_libraries(language_index_benchmark PRIVATE firefly_admin_core)
    target_include_directories(language_index_benchmark SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_definitions(language_index_benchmark PRIVATE FIREFLY_LANGUAGE_INDEX)
endif()
if(BUILD_TESTING)
    add_executable(language_admin_tests "${PROJECT_SOURCE_DIR}/tests/language/LanguageAdminTests.cpp")
    target_link_libraries(language_admin_tests PRIVATE firefly_admin_core)
    target_include_directories(language_admin_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME LanguageAdminProfile COMMAND language_admin_tests "${PROJECT_SOURCE_DIR}")
    add_executable(m19_russian_profile_tests "${PROJECT_SOURCE_DIR}/tests/language/M19RussianProfileTests.cpp")
    target_link_libraries(m19_russian_profile_tests PRIVATE firefly_admin_core)
    target_include_directories(m19_russian_profile_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME M19RussianDeviceProfile COMMAND m19_russian_profile_tests "${PROJECT_SOURCE_DIR}")
endif()
if(BUILD_TESTING AND FIREFLY_BUILD_ASSISTANT)
    add_executable(language_production_acceptance "${PROJECT_SOURCE_DIR}/benchmarks/language-index/ProductionAcceptance.cpp")
    target_link_libraries(language_production_acceptance PRIVATE firefly_admin_core firefly_rkllm)
    target_include_directories(language_production_acceptance PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(language_production_acceptance SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_executable(language_admin_smoke "${PROJECT_SOURCE_DIR}/benchmarks/language-index/AdminSmoke.cpp")
    target_link_libraries(language_admin_smoke PRIVATE firefly_admin_core firefly_rkllm)
    target_include_directories(language_admin_smoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(language_admin_smoke SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
endif()
if(BUILD_TESTING)
    find_program(FIREFLY_LANGUAGE_CHROMIUM chromium)
endif()
if(BUILD_TESTING)
    add_executable(setup_tests "${PROJECT_SOURCE_DIR}/tests/admin/SetupTests.cpp")
    target_link_libraries(setup_tests PRIVATE firefly_admin_core)
    target_include_directories(setup_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(setup_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME DialogueSetup COMMAND setup_tests "${PROJECT_SOURCE_DIR}")
endif()
if(FIREFLY_BUILD_ASSISTANT AND FIREFLY_BUILD_VOICE)
    add_executable(dialogue_acceptance "${PROJECT_SOURCE_DIR}/benchmarks/dialogue-setup/Acceptance.cpp")
    target_link_libraries(dialogue_acceptance PRIVATE firefly_admin_core firefly_rkllm firefly_speech)
    target_include_directories(dialogue_acceptance PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(dialogue_acceptance SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
endif()
if(BUILD_TESTING)
    add_test(NAME AdminV2Packaging COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/v2/PackagingTests.py")
    if(FIREFLY_ADMIN_DIST_DIR)
        if(FIREFLY_NODE_EXECUTABLE AND FIREFLY_LANGUAGE_CHROMIUM AND NOT "$ENV{DISPLAY}" STREQUAL "")
            add_test(NAME AdminV2Chromium COMMAND "${FIREFLY_NODE_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/admin/v2/ChromiumTests.js" "$<TARGET_FILE:firefly-admin>"
                "$<TARGET_FILE:admin_fake_worker>" "${PROJECT_SOURCE_DIR}" "${FIREFLY_LANGUAGE_CHROMIUM}"
                "${PROJECT_BINARY_DIR}/v2-acceptance")
            set_tests_properties(AdminV2Chromium PROPERTIES TIMEOUT 180)
        else()
            message(WARNING "AdminV2Chromium NOT registered: Node, Chromium and DISPLAY are required for Web Admin acceptance")
        endif()
    endif()
endif()

if(BUILD_TESTING)
    add_executable(admin_guarded_command_tests "${PROJECT_SOURCE_DIR}/tests/admin/v2/GuardedCommandTests.cpp")
    target_link_libraries(admin_guarded_command_tests PRIVATE firefly_admin_core)
    target_include_directories(admin_guarded_command_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME AdminGuardedCommand COMMAND admin_guarded_command_tests "${PROJECT_SOURCE_DIR}")
    add_test(NAME AdminManualApi COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/v2/ManualApiTests.py" "$<TARGET_FILE:firefly-admin>" "$<TARGET_FILE:admin_manual_worker>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME ProductionApiHardening COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/v2/ProductionApiHardeningTests.py" "$<TARGET_FILE:firefly-admin>" "$<TARGET_FILE:admin_manual_worker>" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(ProductionApiHardening PROPERTIES TIMEOUT 45)
endif()
if(BUILD_TESTING)
    add_executable(admin_manual_worker "${PROJECT_SOURCE_DIR}/tests/admin/v2/ManualWorker.cpp")
    target_link_libraries(admin_manual_worker PRIVATE firefly_admin_transport)
    target_include_directories(admin_manual_worker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(admin_manual_worker SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    if(FIREFLY_ADMIN_DIST_DIR AND FIREFLY_NODE_EXECUTABLE AND FIREFLY_LANGUAGE_CHROMIUM AND NOT "$ENV{DISPLAY}" STREQUAL "")
        add_test(NAME AdminManualChromium COMMAND "${FIREFLY_NODE_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/admin/v2/ManualChromiumTests.js" "$<TARGET_FILE:firefly-admin>"
            "$<TARGET_FILE:admin_manual_worker>" "${PROJECT_SOURCE_DIR}" "${FIREFLY_LANGUAGE_CHROMIUM}"
            "${PROJECT_BINARY_DIR}/b2-acceptance")
        set_tests_properties(AdminManualChromium PROPERTIES TIMEOUT 240)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(admin_setup_v2_worker "${PROJECT_SOURCE_DIR}/tests/admin/v2/SetupWorker.cpp")
    target_link_libraries(admin_setup_v2_worker PRIVATE firefly_admin_transport)
    target_include_directories(admin_setup_v2_worker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(admin_setup_v2_worker SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_executable(m19_test_worker "${PROJECT_SOURCE_DIR}/tests/admin/v2/SetupWorker.cpp")
    target_compile_definitions(m19_test_worker PRIVATE FIREFLY_M19_TEST_DRIVER)
    target_link_libraries(m19_test_worker PRIVATE firefly_admin_transport)
    target_include_directories(m19_test_worker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/tests/admin")
    target_include_directories(m19_test_worker SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    add_test(NAME M19PrivateDemoHarness COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/v2/M19HarnessTests.py" "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}")
    set_tests_properties(M19PrivateDemoHarness PROPERTIES TIMEOUT 40)
    if(FIREFLY_ADMIN_DIST_DIR AND FIREFLY_NODE_EXECUTABLE AND FIREFLY_LANGUAGE_CHROMIUM AND NOT "$ENV{DISPLAY}" STREQUAL "")
        add_test(NAME AdminSetupV2Chromium COMMAND "${FIREFLY_NODE_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/admin/v2/SetupChromiumTests.js" "$<TARGET_FILE:firefly-admin>"
            "$<TARGET_FILE:admin_setup_v2_worker>" "${PROJECT_SOURCE_DIR}" "${FIREFLY_LANGUAGE_CHROMIUM}" "${PROJECT_BINARY_DIR}/b3-acceptance")
        set_tests_properties(AdminSetupV2Chromium PROPERTIES TIMEOUT 180)
        add_test(NAME M19DemoVerticalSlice COMMAND "${FIREFLY_NODE_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/admin/v2/M19ChromiumTests.js" "$<TARGET_FILE:firefly-admin>"
            "$<TARGET_FILE:m19_test_worker>" "${PROJECT_SOURCE_DIR}" "${FIREFLY_LANGUAGE_CHROMIUM}" "${PROJECT_BINARY_DIR}/m19-acceptance")
        set_tests_properties(M19DemoVerticalSlice PROPERTIES TIMEOUT 180)
    endif()
endif()

if(FIREFLY_BUILD_ASSISTANT)
    add_executable(admin_b3_acceptance "${PROJECT_SOURCE_DIR}/benchmarks/web-admin-b3/Acceptance.cpp")
    target_link_libraries(admin_b3_acceptance PRIVATE firefly_admin_core firefly_rkllm)
    target_include_directories(admin_b3_acceptance PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(admin_b3_acceptance SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
endif()
if(BUILD_TESTING)
    add_test(NAME AdminSetupV2Api COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/v2/SetupApiTests.py"
        "$<TARGET_FILE:firefly-admin>" "$<TARGET_FILE:admin_setup_v2_worker>" "${PROJECT_SOURCE_DIR}")
    add_test(NAME AdminV2Migration COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/admin/v2/MigrationTests.py"
        "$<TARGET_FILE:firefly-admin>" "$<TARGET_FILE:admin_fake_worker>" "${PROJECT_SOURCE_DIR}")
endif()

# DemoMain also logs the opt-in wake verifier's bounded JSON transcript. Keep
# the vendored header private to each real/test entrypoint, not public API.
foreach(entrypoint firefly-demo operational_voice_native unified_http_test_app)
    if(TARGET ${entrypoint})
        target_include_directories(${entrypoint} SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    endif()
endforeach()
# Exercise the real appliance entrypoint without linking the vendor runtime.
if(BUILD_TESTING)
    add_executable(voice_recovery_tests "${PROJECT_SOURCE_DIR}/tests/admin/VoiceRecoveryTests.cpp")
    target_link_libraries(voice_recovery_tests PRIVATE firefly_admin_core)
    target_include_directories(voice_recovery_tests SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_options(voice_recovery_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME VoiceRecovery COMMAND voice_recovery_tests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(VoiceRecovery PROPERTIES TIMEOUT 15)
endif()
# Missing speech paths stop before ALSA/KWS/STT model creation.
if(BUILD_TESTING AND FIREFLY_BUILD_ASSISTANT AND FIREFLY_BUILD_VOICE)
    add_executable(production_startup_fixture DemoMain.cpp
        "${PROJECT_SOURCE_DIR}/tests/FakeRkllmRuntime.cpp"
        "${PROJECT_SOURCE_DIR}/src/RkllmEngine.cpp")
    target_include_directories(production_startup_fixture PRIVATE "${RKLLM_INCLUDE_DIR}" "${PROJECT_SOURCE_DIR}/tests")
    target_include_directories(production_startup_fixture SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_definitions(production_startup_fixture PRIVATE FIREFLY_WITH_VOICE FIREFLY_TEST_SETUP_RESOURCES)
    target_compile_options(production_startup_fixture PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(production_startup_fixture PRIVATE firefly_admin_transport firefly_speech)
    add_test(NAME ProductionStartup COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/ProductionStartupTests.py"
        "$<TARGET_FILE:production_startup_fixture>" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(ProductionStartup PROPERTIES TIMEOUT 90)
    add_executable(voice_recovery_fixture DemoMain.cpp
        "${PROJECT_SOURCE_DIR}/tests/admin/FakeVoiceDevices.cpp"
        "${PROJECT_SOURCE_DIR}/tests/FakeRkllmRuntime.cpp"
        "${PROJECT_SOURCE_DIR}/src/RkllmEngine.cpp")
    target_include_directories(voice_recovery_fixture PRIVATE "${RKLLM_INCLUDE_DIR}" "${PROJECT_SOURCE_DIR}/tests")
    target_include_directories(voice_recovery_fixture SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party")
    target_compile_definitions(voice_recovery_fixture PRIVATE FIREFLY_WITH_VOICE FIREFLY_TEST_SETUP_RESOURCES)
    target_compile_options(voice_recovery_fixture PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(voice_recovery_fixture PRIVATE firefly_admin_transport)
    add_test(NAME WakeAcknowledgementOptions COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/WakeAcknowledgementOptionsTests.py"
        "$<TARGET_FILE:voice_recovery_fixture>" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(WakeAcknowledgementOptions PROPERTIES TIMEOUT 45)
    add_test(NAME WakeConfirmationOptions COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/WakeConfirmationOptionsTests.py"
        "$<TARGET_FILE:voice_recovery_fixture>" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(WakeConfirmationOptions PROPERTIES TIMEOUT 60)
    add_test(NAME VoiceRecoveryIntegration COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/admin/VoiceRecoveryIntegrationTests.py"
        "$<TARGET_FILE:voice_recovery_fixture>" "${PROJECT_SOURCE_DIR}")
    set_tests_properties(VoiceRecoveryIntegration PROPERTIES TIMEOUT 60)
endif()

# Building any Admin/runtime/test entry point also builds its command worker.
get_property(mqtt_consumers DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(consumer IN LISTS mqtt_consumers)
    get_target_property(consumer_type "${consumer}" TYPE)
    if(consumer_type STREQUAL "EXECUTABLE" AND
       NOT consumer STREQUAL "firefly-mqtt-publish-worker" AND
       NOT consumer STREQUAL "firefly-mqtt-probe-worker")
        add_dependencies("${consumer}" firefly-mqtt-publish-worker)
    endif()
endforeach()

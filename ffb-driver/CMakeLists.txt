cmake_minimum_required(VERSION 3.24)
project(DfgtDirectInputFfb LANGUAGES CXX)
enable_testing()

add_library(DfgtDirectInputFfb SHARED
    src/DfgtDirectInputFfb.cpp
    src/DfgtDirectInputFfb.def)

target_compile_features(DfgtDirectInputFfb PRIVATE cxx_std_20)
target_compile_definitions(DfgtDirectInputFfb PRIVATE
    UNICODE
    _UNICODE
    DIRECTINPUT_VERSION=0x0800
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtDirectInputFfb PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtDirectInputFfb PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtDirectInputFfb PRIVATE dxguid)

set_target_properties(DfgtDirectInputFfb PROPERTIES
    OUTPUT_NAME "DfgtDirectInputFfb"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtFfbComSmoke tests/ComAbiSmoke.cpp)
target_compile_features(DfgtFfbComSmoke PRIVATE cxx_std_20)
target_compile_definitions(DfgtFfbComSmoke PRIVATE
    UNICODE
    _UNICODE
    DIRECTINPUT_VERSION=0x0800
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtFfbComSmoke PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtFfbComSmoke PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtFfbComSmoke PRIVATE dxguid)
set_target_properties(DfgtFfbComSmoke PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtFfbBroker broker/DfgtFfbBroker.cpp shared/NativeDeviceDiscovery.cpp shared/NativeModeTransition.cpp)
target_compile_features(DfgtFfbBroker PRIVATE cxx_std_20)
target_compile_definitions(DfgtFfbBroker PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtFfbBroker PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtFfbBroker PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtFfbBroker PRIVATE hid advapi32 setupapi cfgmgr32)
set_target_properties(DfgtFfbBroker PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtProtocolTests tests/ProtocolTests.cpp)
target_compile_features(DfgtProtocolTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtProtocolTests PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtProtocolTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtProtocolTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
set_target_properties(DfgtProtocolTests PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME protocol-vectors COMMAND DfgtProtocolTests)

add_executable(DfgtBrokerRangeSmoke tests/BrokerRangeSmoke.cpp)
target_compile_features(DfgtBrokerRangeSmoke PRIVATE cxx_std_20)
target_compile_definitions(DfgtBrokerRangeSmoke PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtBrokerRangeSmoke PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtBrokerRangeSmoke PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
set_target_properties(DfgtBrokerRangeSmoke PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtControlSmoke tests/ControlSmoke.cpp)
target_compile_features(DfgtControlSmoke PRIVATE cxx_std_20)
target_compile_definitions(DfgtControlSmoke PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtControlSmoke PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtControlSmoke PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
set_target_properties(DfgtControlSmoke PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtAgent WIN32
    agent/DfgtAgent.cpp
    agent/ControlClient.cpp
    agent/DeviceDiscovery.cpp
    shared/NativeDeviceDiscovery.cpp
    agent/ProfileStore.cpp
    agent/DfgtAgent.rc)
target_include_directories(DfgtAgent PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../assets")
target_compile_features(DfgtAgent PRIVATE cxx_std_20)
target_compile_definitions(DfgtAgent PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX)
target_compile_options(DfgtAgent PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtAgent PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtAgent PRIVATE
    hid
    setupapi
    cfgmgr32
    shell32
    user32
    windowsapp)
set_target_properties(DfgtAgent PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtAgentProfileTests tests/AgentProfileTests.cpp agent/ProfileStore.cpp)
target_compile_features(DfgtAgentProfileTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtAgentProfileTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtAgentProfileTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtAgentProfileTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtAgentProfileTests PRIVATE shell32 windowsapp)
add_test(NAME agent-profile-preservation COMMAND DfgtAgentProfileTests)

# Standalone read-only diagnostic; never started automatically with hardware.
add_executable(DfgtRawInputBaseline tests/RawInputBaseline.cpp)
target_compile_features(DfgtRawInputBaseline PRIVATE cxx_std_20)
target_compile_definitions(DfgtRawInputBaseline PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtRawInputBaseline PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtRawInputBaseline PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtRawInputBaseline PRIVATE user32)
set_target_properties(DfgtRawInputBaseline PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME raw-input-statistics COMMAND DfgtRawInputBaseline --self-test)

# Isolated named-pipe performance experiment, no hardware or real broker.
add_executable(DfgtIpcLatencyBenchmark tests/IpcLatencyBenchmark.cpp)
target_compile_features(DfgtIpcLatencyBenchmark PRIVATE cxx_std_20)
target_compile_definitions(DfgtIpcLatencyBenchmark PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtIpcLatencyBenchmark PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtIpcLatencyBenchmark PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
set_target_properties(DfgtIpcLatencyBenchmark PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_test(NAME ipc-latency-smoke COMMAND DfgtIpcLatencyBenchmark --self-test)
set_tests_properties(ipc-latency-smoke PROPERTIES TIMEOUT 30)

add_executable(DfgtOverlappedPipeTests tests/OverlappedPipeTests.cpp)
target_compile_features(DfgtOverlappedPipeTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtOverlappedPipeTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtOverlappedPipeTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtOverlappedPipeTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME overlapped-pipe-safety COMMAND DfgtOverlappedPipeTests)
set_tests_properties(overlapped-pipe-safety PROPERTIES TIMEOUT 20)

add_executable(DfgtTimingSamplesTests tests/TimingSamplesTests.cpp)
target_compile_features(DfgtTimingSamplesTests PRIVATE cxx_std_20)
target_compile_options(DfgtTimingSamplesTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtTimingSamplesTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME bounded-timing-statistics COMMAND DfgtTimingSamplesTests)

add_executable(DfgtConstantReportCacheTests tests/ConstantReportCacheTests.cpp)
target_compile_features(DfgtConstantReportCacheTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtConstantReportCacheTests PRIVATE NOMINMAX)
target_compile_options(DfgtConstantReportCacheTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtConstantReportCacheTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME constant-report-cache COMMAND DfgtConstantReportCacheTests)

# Read-only enumeration of compatible driver candidates for native DFGT nodes.
add_executable(DfgtDeviceBindingCandidates tests/DeviceBindingCandidates.cpp)
target_compile_features(DfgtDeviceBindingCandidates PRIVATE cxx_std_20)
target_compile_definitions(DfgtDeviceBindingCandidates PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtDeviceBindingCandidates PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtDeviceBindingCandidates PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtDeviceBindingCandidates PRIVATE setupapi)
set_target_properties(DfgtDeviceBindingCandidates PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Read-only report capabilities for the observed wheel identities.
add_executable(DfgtHidCapabilities tests/HidCapabilities.cpp)
target_compile_features(DfgtHidCapabilities PRIVATE cxx_std_20)
target_compile_definitions(DfgtHidCapabilities PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtHidCapabilities PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtHidCapabilities PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtHidCapabilities PRIVATE hid setupapi)
set_target_properties(DfgtHidCapabilities PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Opt-in one-shot lab probe; not installed or automatically executed.
add_executable(DfgtNativeModeProbe tests/NativeModeProbe.cpp shared/NativeDeviceDiscovery.cpp shared/NativeModeTransition.cpp)
target_compile_features(DfgtNativeModeProbe PRIVATE cxx_std_20)
target_compile_definitions(DfgtNativeModeProbe PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtNativeModeProbe PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtNativeModeProbe PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtNativeModeProbe PRIVATE hid setupapi cfgmgr32)
set_target_properties(DfgtNativeModeProbe PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Isolated watchdog test client; no automatic execution or installation.
add_executable(DfgtWatchdogProbe tests/WatchdogProbe.cpp)
target_compile_features(DfgtWatchdogProbe PRIVATE cxx_std_20)
target_compile_definitions(DfgtWatchdogProbe PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtWatchdogProbe PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtWatchdogProbe PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
set_target_properties(DfgtWatchdogProbe PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Deterministic stop-report failure injection, with no HID access.
add_executable(DfgtStopSequenceTests tests/StopSequenceTests.cpp)
target_compile_features(DfgtStopSequenceTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtStopSequenceTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtStopSequenceTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtStopSequenceTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME stop-sequence-fault-injection COMMAND DfgtStopSequenceTests)

# Real broker session loop, private pipes and an inert fake device.
add_executable(DfgtBrokerSessionFaultTests tests/BrokerSessionFaultTests.cpp shared/NativeDeviceDiscovery.cpp shared/NativeModeTransition.cpp)
target_compile_features(DfgtBrokerSessionFaultTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtBrokerSessionFaultTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtBrokerSessionFaultTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtBrokerSessionFaultTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtBrokerSessionFaultTests PRIVATE hid advapi32 setupapi cfgmgr32)
add_test(NAME broker-session-fault-injection COMMAND DfgtBrokerSessionFaultTests)
set_tests_properties(broker-session-fault-injection PROPERTIES TIMEOUT 20)

# Pure agent startup/automation policy, no process launches or HID access.
add_executable(DfgtBrokerSafetyGateTests tests/BrokerSafetyGateTests.cpp)
target_compile_features(DfgtBrokerSafetyGateTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtBrokerSafetyGateTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtBrokerSafetyGateTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtBrokerSafetyGateTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME agent-broker-safety-gate COMMAND DfgtBrokerSafetyGateTests)

# Prototype durable safety record; no broker, HID or installed state.
add_executable(DfgtDurableSafetyRecordTests tests/DurableSafetyRecordTests.cpp)
target_compile_features(DfgtDurableSafetyRecordTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtDurableSafetyRecordTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtDurableSafetyRecordTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtDurableSafetyRecordTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME durable-safety-record COMMAND DfgtDurableSafetyRecordTests)
set_tests_properties(durable-safety-record PROPERTIES TIMEOUT 20)

# Exercise the experimental output transport through private pipes only.
add_executable(DfgtOverlappedHidOutputTests tests/OverlappedHidOutputTests.cpp)
target_compile_features(DfgtOverlappedHidOutputTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtOverlappedHidOutputTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtOverlappedHidOutputTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtOverlappedHidOutputTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME overlapped-hid-output-smoke COMMAND DfgtOverlappedHidOutputTests)
set_tests_properties(overlapped-hid-output-smoke PROPERTIES TIMEOUT 20)

# Game-facing DirectInput runtime inventory, no acquisition or effects.
add_executable(DfgtDirectInputInventory tests/DirectInputInventory.cpp)
target_compile_features(DfgtDirectInputInventory PRIVATE cxx_std_20)
target_compile_definitions(DfgtDirectInputInventory PRIVATE UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800 WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtDirectInputInventory PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtDirectInputInventory PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtDirectInputInventory PRIVATE dinput8 dxguid user32)
set_target_properties(DfgtDirectInputInventory PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_test(NAME directinput-input-qualification-policy COMMAND DfgtDirectInputInventory --self-test)

# Unregistered, unpackaged provider variant: fixed isolated timing pipe.
add_library(DfgtDirectInputFfbTimingLab SHARED src/DfgtDirectInputFfb.cpp src/DfgtDirectInputFfbTimingLab.def)
target_compile_features(DfgtDirectInputFfbTimingLab PRIVATE cxx_std_20)
target_compile_definitions(DfgtDirectInputFfbTimingLab PRIVATE DFGT_TIMING_LAB UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800 WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtDirectInputFfbTimingLab PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtDirectInputFfbTimingLab PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtDirectInputFfbTimingLab PRIVATE dxguid)
set_target_properties(DfgtDirectInputFfbTimingLab PROPERTIES PREFIX "" MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DfgtFfbTimingProbe tests/FfbTimingProbe.cpp shared/NativeDeviceDiscovery.cpp)
target_compile_features(DfgtFfbTimingProbe PRIVATE cxx_std_20)
target_compile_definitions(DfgtFfbTimingProbe PRIVATE UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800 WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtFfbTimingProbe PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtFfbTimingProbe PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtFfbTimingProbe PRIVATE dxguid hid setupapi cfgmgr32)
set_target_properties(DfgtFfbTimingProbe PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_dependencies(DfgtFfbTimingProbe DfgtDirectInputFfbTimingLab)

# Real provider and broker dispatch over an isolated pipe with an inert device.
foreach(target IN ITEMS DfgtProviderSchedulerTests DfgtProviderIntegrationTests)
    add_executable(${target} tests/ProviderSchedulerTests.cpp
        shared/NativeDeviceDiscovery.cpp shared/NativeModeTransition.cpp)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE
        UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800 WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(${target} PRIVATE /W4 /WX /permissive- /guard:cf)
    target_link_options(${target} PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
    target_link_libraries(${target} PRIVATE dxguid hid advapi32 setupapi cfgmgr32)
    set_target_properties(${target} PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endforeach()
target_compile_definitions(DfgtProviderSchedulerTests PRIVATE DFGT_TIMING_LAB)
add_test(NAME provider-integration COMMAND DfgtProviderIntegrationTests)
# Both targets exercise multiple scheduler configurations and real timeout
# scenarios. Keep finite test deadlines with headroom on hosted runners.
set_tests_properties(provider-integration PROPERTIES TIMEOUT 60)
add_test(NAME provider-scheduler COMMAND DfgtProviderSchedulerTests)
set_tests_properties(provider-scheduler PROPERTIES TIMEOUT 35)

# Exercise the real tray control client against a process-private pipe.
add_executable(DfgtControlClientTests tests/ControlClientTests.cpp agent/ControlClient.cpp)
target_compile_features(DfgtControlClientTests PRIVATE cxx_std_20)
target_compile_definitions(DfgtControlClientTests PRIVATE DFGT_CONTROL_CLIENT_TEST UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtControlClientTests PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtControlClientTests PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
add_test(NAME control-client-transaction-safety COMMAND DfgtControlClientTests)
set_tests_properties(control-client-transaction-safety PROPERTIES TIMEOUT 20)

# Never packaged. Automated runs use private pipes only.
add_executable(DfgtFfbRehearsal tests/FfbRehearsal.cpp shared/NativeDeviceDiscovery.cpp)
target_compile_features(DfgtFfbRehearsal PRIVATE cxx_std_20)
target_compile_definitions(DfgtFfbRehearsal PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(DfgtFfbRehearsal PRIVATE /W4 /WX /permissive- /guard:cf)
target_link_options(DfgtFfbRehearsal PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT)
target_link_libraries(DfgtFfbRehearsal PRIVATE hid setupapi cfgmgr32)
add_test(NAME ffb-rehearsal COMMAND DfgtFfbRehearsal --self-test)
set_tests_properties(ffb-rehearsal PROPERTIES TIMEOUT 10)

#include <iostream>
#include "../agent/BrokerSafetyGate.h"

int main() {
    using dfgt::agent::BrokerSafetyGate;
    const auto missing = HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    const auto busy = HRESULT_FROM_WIN32(ERROR_PIPE_BUSY);
    const auto timeout = HRESULT_FROM_WIN32(ERROR_SEM_TIMEOUT);
    const auto denied = E_ACCESSDENIED;

    BrokerSafetyGate startup;
    if (startup.AllowsProfiles() || startup.AllowLaunch(missing) ||
        startup.MarkReady() || !startup.BeginStartup() ||
        startup.BeginStartup() || startup.AllowLaunch(busy) ||
        startup.AllowLaunch(timeout) || startup.AllowLaunch(denied) ||
        startup.AllowLaunch(S_OK) || !startup.AllowLaunch(missing) ||
        startup.AllowLaunch(missing) || !startup.MarkReady() ||
        !startup.AllowsProfiles() || startup.AllowLaunch(missing)) return 1;

    startup.Block(); // connection loss / emergency stop / reported fault
    if (startup.AllowsProfiles() || startup.BeginStartup() ||
        startup.AllowLaunch(missing) || startup.MarkReady()) return 2;

    BrokerSafetyGate existing;
    if (!existing.BeginStartup() || !existing.MarkReady() ||
        !existing.AllowsProfiles() || existing.AllowLaunch(missing)) return 3;
    existing.Block();
    if (existing.AllowsProfiles() || existing.BeginStartup()) return 4;

    BrokerSafetyGate failed;
    if (!failed.BeginStartup() || !failed.AllowLaunch(missing)) return 5;
    failed.Block();
    if (failed.MarkReady() || failed.AllowLaunch(missing) ||
        failed.AllowsProfiles() || failed.BeginStartup()) return 6;

    BrokerSafetyGate faultAtStartup;
    if (!faultAtStartup.BeginStartup()) return 7;
    faultAtStartup.Block();
    if (faultAtStartup.MarkReady() || faultAtStartup.AllowLaunch(missing) ||
        faultAtStartup.AllowsProfiles()) return 8;
    BrokerSafetyGate switching;
    if (switching.AllowNativeSwitch(true, true) ||
        !switching.BeginStartup() || switching.AllowNativeSwitch(true, true) ||
        !switching.MarkReady() || switching.AllowNativeSwitch(false, true) ||
        switching.AllowNativeSwitch(true, false) ||
        !switching.AllowNativeSwitch(true, true) ||
        switching.AllowNativeSwitch(true, true)) return 9;
    using dfgt::ipc::control::DeviceState;
    dfgt::ipc::control::Response reply{};
    reply.result = HRESULT_FROM_WIN32(ERROR_BUSY);
    reply.status.connected = 1;
    reply.status.state = DeviceState::GameActive;
    if (!BrokerSafetyGate::ProfileDeferred(reply.result, true, reply) ||
        BrokerSafetyGate::ProfileDeferred(reply.result, false, reply) ||
        BrokerSafetyGate::ProfileDeferred(E_FAIL, true, reply)) return 11;
    reply.status.state = DeviceState::Faulted;
    if (BrokerSafetyGate::ProfileDeferred(reply.result, true, reply)) return 12;
    switching.Block();
    if (switching.AllowNativeSwitch(true, true)) return 10;
    std::cout << "Agent one-shot launch, native-switch and automation gate checks passed\n";
    return 0;
}

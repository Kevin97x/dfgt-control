#pragma once
#include <windows.h>
#include "../shared/BrokerProtocol.h"

namespace dfgt::agent {

// This policy is intentionally process-local. It does not claim to protect
// against restarting the agent itself or against another broker launcher.
class BrokerSafetyGate final {
public:
    bool BeginStartup() noexcept {
        if (phase_ != Phase::Startup) return false;
        phase_ = Phase::Connecting;
        return true;
    }

    bool AllowLaunch(HRESULT connectResult) noexcept {
        if (phase_ != Phase::Connecting || launchAttempted_ ||
            connectResult != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
            return false;
        launchAttempted_ = true;
        return true;
    }

    bool MarkReady() noexcept {
        if (phase_ != Phase::Connecting) return false;
        phase_ = Phase::Ready;
        return true;
    }

    // An explicit lab opt-in, a ready agent and idle broker are all required.
    // Consume permission before the first potentially uncertain operation.
    bool AllowNativeSwitch(bool labEnabled, bool brokerIdle) noexcept {
        if (phase_ != Phase::Ready || !labEnabled || !brokerIdle || switchAttempted_)
            return false;
        switchAttempted_ = true;
        return true;
    }

    // Only defer a confirmed refusal before output. A failed exchange or
    // an actual HID busy error (sticky device fault) must block automation.
    static bool ProfileDeferred(HRESULT result, bool connected,
                                const dfgt::ipc::control::Response& response) noexcept {
        using dfgt::ipc::control::DeviceState;
        return connected && result == HRESULT_FROM_WIN32(ERROR_BUSY) &&
            response.result == result && response.status.connected &&
            (response.status.state == DeviceState::GameActive ||
             response.status.state == DeviceState::ProfileActive ||
             response.status.state == DeviceState::Ready);
    }

    void Block() noexcept { phase_ = Phase::Blocked; }
    bool AllowsProfiles() const noexcept { return phase_ == Phase::Ready; }

private:
    enum class Phase { Startup, Connecting, Ready, Blocked };
    Phase phase_{Phase::Startup};
    bool launchAttempted_{false};
    bool switchAttempted_{false};
};

} // namespace dfgt::agent

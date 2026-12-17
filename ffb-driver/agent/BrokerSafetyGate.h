#pragma once
#include <windows.h>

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

    void Block() noexcept { phase_ = Phase::Blocked; }
    bool AllowsProfiles() const noexcept { return phase_ == Phase::Ready; }

private:
    enum class Phase { Startup, Connecting, Ready, Blocked };
    Phase phase_{Phase::Startup};
    bool launchAttempted_{false};
    bool switchAttempted_{false};
};

} // namespace dfgt::agent

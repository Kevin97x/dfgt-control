#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

#include "../shared/BrokerProtocol.h"
#include "../shared/OverlappedPipe.h"

namespace dfgt::agent {

class ControlClient final {
public:
    ~ControlClient();

    HRESULT Connect() noexcept;
#ifdef DFGT_CONTROL_CLIENT_TEST
    HRESULT ConnectForTest(const wchar_t* name) noexcept { return ConnectTo(name); }
#endif
    void Close() noexcept;
    [[nodiscard]] bool Connected() const noexcept;

    HRESULT AttachDevice(const std::wstring& path) noexcept;
    HRESULT InitializeNative(const std::wstring& path) noexcept;
    HRESULT ParkWheel() noexcept;
    HRESULT ApplyProfile(
        const dfgt::ipc::control::Profile& profile) noexcept;
    HRESULT EmergencyStop() noexcept;
    HRESULT DetachDevice() noexcept;
    HRESULT GetStatus(
        dfgt::ipc::control::Status& status) noexcept;

private:
    HRESULT ConnectTo(const wchar_t* name) noexcept;
    HRESULT Exchange(
        dfgt::ipc::control::Request& request,
        dfgt::ipc::control::Response& response) noexcept;

    // The agent's window thread owns the client and serializes exchanges.
    dfgt::pipe::Operation operation_;
    HANDLE pipe_{INVALID_HANDLE_VALUE};
    std::uint32_t sequence_{0};
};

} // namespace dfgt::agent

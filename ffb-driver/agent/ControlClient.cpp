#include "ControlClient.h"
#include "BrokerSafetyGate.h"

namespace dfgt::agent {

ControlClient::~ControlClient() {
    Close();
}

HRESULT ControlClient::Connect(DWORD expectedServer) noexcept {
    return ConnectTo(dfgt::ipc::ControlPipeName, expectedServer);
}

HRESULT ControlClient::ConnectTo(const wchar_t* name, DWORD expectedServer) noexcept {
    Close();
    if (!WaitNamedPipeW(name, 2000)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    pipe_ = CreateFileW(
        name,
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);
    if (pipe_ == INVALID_HANDLE_VALUE) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    ULONG server{};
    if (expectedServer && (!GetNamedPipeServerProcessId(pipe_, &server) || server != expectedServer)) {
        Close();
        return E_ACCESSDENIED;
    }
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(pipe_, &mode, nullptr, nullptr)) {
        const auto result = HRESULT_FROM_WIN32(GetLastError());
        Close();
        return result;
    }
    sequence_ = 0;
    return S_OK;
}

void ControlClient::Close() noexcept {
    if (pipe_ == INVALID_HANDLE_VALUE) return;
    CloseHandle(pipe_);
    pipe_ = INVALID_HANDLE_VALUE;
}

bool ControlClient::Connected() const noexcept {
    return pipe_ != INVALID_HANDLE_VALUE;
}

HRESULT ControlClient::AttachDevice(
    const std::wstring& path) noexcept {
    if (path.empty() ||
        path.size() >= dfgt::ipc::DevicePathCharacters) {
        return E_INVALIDARG;
    }
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command =
        dfgt::ipc::control::Command::AttachDevice;
    if (wcsncpy_s(
            request.devicePath,
            path.c_str(),
            _TRUNCATE) != 0) {
        return E_INVALIDARG;
    }
    return Exchange(request, response);
}

HRESULT ControlClient::InitializeNative(const std::wstring& path) noexcept {
    if (path.empty() || path.size() >= dfgt::ipc::DevicePathCharacters)
        return E_INVALIDARG;
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command = dfgt::ipc::control::Command::InitializeNative;
    if (wcsncpy_s(request.devicePath, path.c_str(), _TRUNCATE) != 0)
        return E_INVALIDARG;
    return Exchange(request, response);
}

HRESULT ControlClient::ParkWheel() noexcept {
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command = dfgt::ipc::control::Command::ParkWheel;
    return Exchange(request, response);
}

HRESULT ControlClient::ApplyProfile(
    const dfgt::ipc::control::Profile& profile) noexcept {
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command =
        dfgt::ipc::control::Command::ApplyProfile;
    request.profile = profile;
    const auto result = Exchange(request, response);
    if (BrokerSafetyGate::ProfileDeferred(result, Connected(), response)) return S_FALSE;
    return result;
}

HRESULT ControlClient::EmergencyStop() noexcept {
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command =
        dfgt::ipc::control::Command::EmergencyStop;
    return Exchange(request, response);
}

HRESULT ControlClient::DetachDevice() noexcept {
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command =
        dfgt::ipc::control::Command::DetachDevice;
    return Exchange(request, response);
}

HRESULT ControlClient::GetStatus(
    dfgt::ipc::control::Status& status) noexcept {
    dfgt::ipc::control::Request request{};
    dfgt::ipc::control::Response response{};
    request.command =
        dfgt::ipc::control::Command::GetStatus;
    const auto result = Exchange(request, response);
    if (SUCCEEDED(result)) status = response.status;
    return result;
}

HRESULT ControlClient::Exchange(
    dfgt::ipc::control::Request& request,
    dfgt::ipc::control::Response& response) noexcept {
    if (pipe_ == INVALID_HANDLE_VALUE) {
        return HRESULT_FROM_WIN32(ERROR_PIPE_NOT_CONNECTED);
    }
    request.sequence = ++sequence_;
    using dfgt::ipc::control::Command;
    // A status poll must not hang the tray indefinitely. Mutations get
    // extra time for the complete stop sequence. The explicitly isolated
    // native switch has its own longer enumeration/transition budget.
    // These are cancellation-request budgets, not physical stop bounds.
    const DWORD budget = request.command == Command::GetStatus ? 1000u :
        request.command == Command::InitializeNative ? 15000u : 2000u;
    const auto deadline = GetTickCount64() + budget;
    const auto check = [deadline]() noexcept -> DWORD {
        return GetTickCount64() >= deadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
    };
    auto error = operation_.Transfer(pipe_, true, &request,
        static_cast<DWORD>(sizeof(request)), check);
    if (error == ERROR_SUCCESS)
        error = operation_.Transfer(pipe_, false, &response,
            static_cast<DWORD>(sizeof(response)), check);
    if (error != ERROR_SUCCESS) {
        // The broker may already have consumed the request. Never replay
        // or reconnect here, and never describe timeout as a stopped motor.
        Close();
        return HRESULT_FROM_WIN32(error);
    }
    if (response.magic != dfgt::ipc::control::Magic ||
        response.version != dfgt::ipc::control::Version ||
        response.size != sizeof(response) ||
        response.sequence != request.sequence) {
        Close();
        return E_INVALIDARG;
    }
    return response.result;
}

} // namespace dfgt::agent

#include <windows.h>
#include <iostream>
#include <string>
#include "../shared/OverlappedHidOutput.h"
#include "../shared/OverlappedPipe.h"

namespace {
class Handle final {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { if (value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE Get() const noexcept { return value_; }
    bool Valid() const noexcept { return value_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE value_;
};

bool Run() {
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtHidOutputTest.") +
        std::to_wstring(GetCurrentProcessId());
    Handle server(CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    if (!server.Valid()) return false;
    Handle client(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, 0, nullptr));
    if (!client.Valid()) return false;
    dfgt::pipe::Operation connect;
    if (connect.Connect(server.Get()) != ERROR_SUCCESS) return false;

    dfgt::hid::OverlappedOutput writer;
    const auto stop = dfgt::reports::StopAll();
    if (writer.Send(INVALID_HANDLE_VALUE, stop, 1000) != E_INVALIDARG ||
        writer.Send(server.Get(), stop, 0) != E_INVALIDARG ||
        writer.Send(server.Get(), stop, INFINITE) != E_INVALIDARG)
        return false;

    // Real overlapped writes with a private named pipe instead of HID.
    // Repeated reports prove event reuse and exact wire bytes.
    for (const auto& report : {stop, dfgt::reports::DisableAutoCenter(),
                              dfgt::reports::Range(900), stop}) {
        if (writer.Send(server.Get(), report, 1000) != S_OK) return false;
        dfgt::reports::OutputReport received{};
        DWORD bytes = 0;
        if (!ReadFile(client.Get(), received.data(),
                      static_cast<DWORD>(received.size()), &bytes, nullptr) ||
            bytes != received.size() || received != report) return false;
    }
    if (!DisconnectNamedPipe(server.Get())) return false;
    if (SUCCEEDED(writer.Send(server.Get(), stop, 1000))) return false;
    return true;
}
}

int main() {
    if (!Run()) {
        std::cerr << "Overlapped output transport smoke test failed\n";
        return 1;
    }
    std::cout << "Overlapped output: invalid arguments, exact bytes, event reuse and disconnect passed\n";
    return 0;
}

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

bool BackpressureFailure(const char* stage, DWORD detail) {
    std::cerr << "Backpressure stage: " << stage
        << "; detail=" << detail << '\n';
    return false;
}

bool RunBackpressure() {
    // No receiver drains this message-mode pipe. Fill its output quota until
    // an actual overlapped write remains pending and must be canceled.
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtHidOutputBlocked.") +
        std::to_wstring(GetCurrentProcessId());
    dfgt::hid::OverlappedOutput writer;
    const auto report = dfgt::reports::StopAll();
    {
        Handle server(CreateNamedPipeW(name.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1, 4096, 4096, 0, nullptr));
        if (!server.Valid()) return BackpressureFailure("create blocked server", GetLastError());
        Handle client(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, 0, nullptr));
        if (!client.Valid()) return BackpressureFailure("open blocked client", GetLastError());
        dfgt::pipe::Operation connect;
        const auto connected = connect.Connect(server.Get());
        if (connected != ERROR_SUCCESS) return BackpressureFailure("connect blocked server", connected);

        bool canceled = false;
        unsigned completed = 0;
        // Bound memory use and attempts; the outer CTest also has a timeout.
        for (unsigned i = 0; i < 8192; ++i) {
            dfgt::hid::OutputAttempt attempt{};
            const auto result = writer.Send(server.Get(), report, 250, &attempt);
            if (result == S_OK) {
                if (attempt.cancellationRequested)
                    return BackpressureFailure("unexpected cancellation on success", i);
                ++completed;
                continue;
            }
            if (result != HRESULT_FROM_WIN32(ERROR_TIMEOUT) ||
                !attempt.cancellationRequested ||
                attempt.completionError != ERROR_OPERATION_ABORTED) {
                std::cerr << "Expected pending-write cancellation; got "
                    << result << " cancellationRequested=" << attempt.cancellationRequested
                    << " completion=" << attempt.completionError << '\n';
                return false;
            }
            canceled = true;
            break;
        }
        if (!canceled || completed == 0)
            return BackpressureFailure("did not fill and cancel pipe", completed);
        std::cout << "Pending write canceled and drained after "
            << completed << " completed writes\n";
        // Never replay the uncertain write. Tear down the old pipe entirely.
        if (!DisconnectNamedPipe(server.Get()))
            return BackpressureFailure("disconnect blocked server", GetLastError());
    }

    // Reuse the same writer/event on a genuinely fresh pipe instance.
    // Avoid relying on reconnect semantics of a disconnected server handle.
    const auto freshName = name + L".fresh";
    Handle freshServer(CreateNamedPipeW(freshName.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    if (!freshServer.Valid()) return BackpressureFailure("create fresh server", GetLastError());
    Handle next(CreateFileW(freshName.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, 0, nullptr));
    if (!next.Valid()) return BackpressureFailure("open fresh client", GetLastError());
    dfgt::pipe::Operation connect;
    const auto connected = connect.Connect(freshServer.Get());
    if (connected != ERROR_SUCCESS) return BackpressureFailure("connect fresh server", connected);
    const auto fresh = dfgt::reports::Range(900);
    dfgt::hid::OutputAttempt attempt{};
    const auto sent = writer.Send(freshServer.Get(), fresh, 1000, &attempt);
    if (sent != S_OK || attempt.cancellationRequested)
        return BackpressureFailure("send fresh report", static_cast<DWORD>(sent));
    dfgt::reports::OutputReport received{};
    DWORD bytes = 0;
    if (!ReadFile(next.Get(), received.data(), static_cast<DWORD>(received.size()),
                  &bytes, nullptr))
        return BackpressureFailure("read fresh report", GetLastError());
    if (bytes != received.size() || received != fresh)
        return BackpressureFailure("fresh report mismatch", bytes);
    if (!DisconnectNamedPipe(freshServer.Get()))
        return BackpressureFailure("disconnect fresh server", GetLastError());
    return true;
}
}

int main() {
    if (!Run()) {
        std::cerr << "Overlapped output transport smoke test failed\n";
        return 1;
    }
    if (!RunBackpressure()) {
        std::cerr << "Overlapped output backpressure/cancellation test failed\n";
        return 2;
    }
    std::cout << "Overlapped output: exact bytes, disconnect, pending-write cancellation and fresh-session event reuse passed\n";
    return 0;
}

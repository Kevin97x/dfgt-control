#include <windows.h>
#include <algorithm>
#include <iostream>
#include "../shared/BrokerProtocol.h"
#include "../shared/OverlappedPipe.h"

namespace {
class Pipe {
public:
    explicit Pipe(HANDLE value) : value_(value) {}
    ~Pipe() { if (valid()) CloseHandle(value_); }
    Pipe(const Pipe&) = delete;
    Pipe& operator=(const Pipe&) = delete;
    bool valid() const { return value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }
private:
    HANDLE value_;
};

DWORD Transfer(HANDLE pipe, bool write, void* buffer, DWORD bytes) {
    const auto deadline = GetTickCount64() + 2000;
    dfgt::pipe::Operation operation;
    return operation.Transfer(pipe, write, buffer, bytes, [&]() noexcept -> DWORD {
        return GetTickCount64() >= deadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
    });
}

bool Send(HANDLE pipe, dfgt::ipc::Command command, std::uint32_t sequence,
          std::int32_t value = 0, const wchar_t* path = nullptr) {
    dfgt::ipc::Message request{};
    request.command = command;
    request.sequence = sequence;
    request.value = value;
    if (path) {
        const auto length = wcsnlen(path, dfgt::ipc::DevicePathCharacters);
        if (length == 0 || length >= dfgt::ipc::DevicePathCharacters) return false;
        std::copy_n(path, length + 1, request.devicePath);
    }
    auto status = Transfer(pipe, true, &request, static_cast<DWORD>(sizeof(request)));
    dfgt::ipc::Response response{};
    if (status == ERROR_SUCCESS)
        status = Transfer(pipe, false, &response, static_cast<DWORD>(sizeof(response)));
    if (status != ERROR_SUCCESS ||
        response.magic != dfgt::ipc::Magic ||
        response.version != dfgt::ipc::Version ||
        response.size != sizeof(response) ||
        response.sequence != sequence ||
        response.result != S_OK) {
        std::wcerr << L"Command failed: sequence=" << sequence
                   << L" win32=" << status << L" result=" << response.result << L"\n";
        return false;
    }
    return true;
}
}

int wmain(int argc, wchar_t** argv) {
    const bool disconnect = argc == 3 && wcscmp(argv[2], L"--disconnect") == 0;
    const bool expire = argc == 3 && wcscmp(argv[2], L"--expire") == 0;
    if (!disconnect && !expire) {
        std::wcerr << L"usage: DfgtWatchdogProbe <native HID path> --disconnect|--expire\n"
                      L"Disconnect motor power. Start isolated --diagnostics-watchdog-test broker.\n";
        return 2;
    }
    if (!WaitNamedPipeW(dfgt::ipc::WatchdogTestPipeName, 2000)) {
        std::wcerr << L"Isolated watchdog pipe unavailable: " << GetLastError() << L"\n";
        return 3;
    }
    Pipe pipe(CreateFileW(dfgt::ipc::WatchdogTestPipeName,
        GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED, nullptr));
    if (!pipe.valid()) return 4;
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(pipe.get(), &mode, nullptr, nullptr)) return 5;
    using dfgt::ipc::Command;
    if (!Send(pipe.get(), Command::Open, 1, 0, argv[1]) ||
        !Send(pipe.get(), Command::StopAll, 2) ||
        !Send(pipe.get(), Command::Constant, 3, 500)) return 6;
    const auto acknowledged = GetTickCount64();
    if (disconnect) {
        std::wcout << L"{\"scenario\":\"disconnect\",\"simulatedForce\":true,"
                      L"\"ackTickMs\":" << acknowledged << L"}\n" << std::flush;
        return 0; // Close transport without protocol Close or StopAll.
    }
    // Send no heartbeats or further commands. The broker must close on expiry.
    dfgt::ipc::Response unused{};
    const auto status = Transfer(pipe.get(), false, &unused, static_cast<DWORD>(sizeof(unused)));
    const bool closed = status == ERROR_BROKEN_PIPE ||
        status == ERROR_PIPE_NOT_CONNECTED || status == ERROR_NO_DATA;
    std::wcout << L"{\"scenario\":\"expire\",\"simulatedForce\":true,"
                  L"\"ackTickMs\":" << acknowledged
               << L",\"elapsedMs\":" << GetTickCount64() - acknowledged
               << L",\"readWin32\":" << status
               << L",\"closedByBroker\":" << (closed ? L"true" : L"false")
               << L"}\n";
    return closed ? 0 : 7;
}

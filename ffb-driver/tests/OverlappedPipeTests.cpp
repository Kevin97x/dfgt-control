#include <windows.h>
#include <iostream>
#include <string>
#include <array>
#include "../shared/OverlappedPipe.h"

namespace {
class Handle {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { if (valid()) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return value_; }
    bool valid() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE value_;
};

bool Run(unsigned scenario) {
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtPipeTest.") +
        std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(scenario);
    Handle server(CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    if (!server.valid()) return false;
    Handle client(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, 0, nullptr));
    if (!client.valid()) return false;
    dfgt::pipe::Operation connection;
    if (connection.Connect(server.get()) != ERROR_SUCCESS) return false;
    DWORD value = 0;
    const auto deadline = GetTickCount64() + 1000;
    unsigned checks = 0;
    auto check = [&]() noexcept -> DWORD {
        ++checks;
        if (scenario == 2 && checks >= 3) return ERROR_TIMEOUT;
        if (scenario == 4) return ERROR_TIMEOUT; // pre-submission refusal
        if (scenario == 5 && checks >= 2) return ERROR_TIMEOUT; // completion refusal
        if (scenario == 7 && checks == 2) {
            // Complete the pending read while its maintenance callback is
            // executing, then reject it. Cancellation may lose this race.
            const DWORD payload = 4321;
            DWORD written = 0;
            if (!WriteFile(client.get(), &payload, sizeof(payload), &written, nullptr) ||
                written != sizeof(payload)) return ERROR_WRITE_FAULT;
            return ERROR_TIMEOUT;
        }
        if (scenario == 8 && checks >= 4) return ERROR_TIMEOUT; // response completion refusal
        return GetTickCount64() >= deadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
    };
    if (scenario == 3) {
        DisconnectNamedPipe(server.get());
    } else if (scenario != 2 && scenario != 7) {
        DWORD written = 0;
        const std::array<DWORD, 2> payload{1234, 5678};
        const DWORD size = scenario == 1 ? 1u : scenario == 6
            ? static_cast<DWORD>(sizeof(payload)) : static_cast<DWORD>(sizeof(DWORD));
        if (!WriteFile(client.get(), payload.data(), size, &written, nullptr) ||
            written != size) return false;
    }
    dfgt::pipe::Operation transfer;
    const auto status = transfer.Transfer(server.get(), false, &value,
        static_cast<DWORD>(sizeof(value)), check);
    if (scenario == 1) return status == ERROR_INVALID_DATA;
    if (scenario == 2) return status == ERROR_TIMEOUT && checks >= 3;
    if (scenario == 3) return status != ERROR_SUCCESS && status != ERROR_TIMEOUT;
    if (scenario == 4) return status == ERROR_TIMEOUT && checks == 1 && value == 0;
    if (scenario == 5) return status == ERROR_TIMEOUT && checks >= 2;
    if (scenario == 6) return status == ERROR_MORE_DATA;
    if (scenario == 7) return status == ERROR_TIMEOUT && checks >= 2;
    if (status != ERROR_SUCCESS || value != 1234 || checks < 2) return false;
    const auto writeStatus = transfer.Transfer(server.get(), true, &value,
        static_cast<DWORD>(sizeof(value)), check);
    if (scenario == 8) return writeStatus == ERROR_TIMEOUT && checks >= 4;
    if (writeStatus != ERROR_SUCCESS) return false;
    DWORD bytes = 0;
    DWORD response = 0;
    if (!ReadFile(client.get(), &response, static_cast<DWORD>(sizeof(response)),
        &bytes, nullptr) || bytes != sizeof(response) || response != value) return false;
    // A prior successful response must not complete the next pending read.
    unsigned polls{};
    const auto canceled = transfer.Transfer(server.get(), false, &value,
        static_cast<DWORD>(sizeof(value)), [&]() -> DWORD {
            return ++polls >= 3 ? ERROR_TIMEOUT : ERROR_SUCCESS;
        });
    return canceled == ERROR_TIMEOUT && polls == 3;
}
}
int main() {
    for (unsigned scenario = 0; scenario < 9; ++scenario) {
        if (!Run(scenario)) {
            std::cerr << "Pipe scenario failed: " << scenario << "\n";
            return 1;
        }
    }
    std::cout << "Nine isolated pipe scenarios passed\n";
    return 0;
}

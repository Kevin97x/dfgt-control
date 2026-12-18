// Unpackaged. No powered mode, user-specified pipe, force or duration.
// Only the isolated watchdog broker suppresses the simulated constant.
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <thread>
#include "../shared/BrokerProtocol.h"
#include "../shared/NativeDeviceDiscovery.h"
#include "../shared/OverlappedPipe.h"

namespace {
using namespace dfgt::ipc;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    ~Handle() { if (valid()) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool valid() const { return value && value != INVALID_HANDLE_VALUE; }
};

// Consumes a connection exactly once. Closing on an uncertain exchange
// delegates cleanup to the broker. Never consume a late ACK as a new one.
HRESULT Rehearse(HANDLE connection, const std::wstring& path) {
    Handle pipe(connection);
    if (!pipe.valid() || path.empty() || path.size() >= DevicePathCharacters)
        return E_INVALIDARG;
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(connection, &mode, nullptr, nullptr))
        return HRESULT_FROM_WIN32(GetLastError());
    Handle alarm(CreateWaitableTimerW(nullptr, TRUE, nullptr));
    if (!alarm.valid()) return HRESULT_FROM_WIN32(GetLastError());
    dfgt::pipe::Operation operation;
    unsigned sequence{};
    auto exchange = [&](Command command, Clock::time_point deadline) -> HRESULT {
        Message request{};
        request.sequence = ++sequence;
        request.command = command;
        if (command == Command::Open)
            std::copy(path.begin(), path.end(), request.devicePath);
        if (command == Command::Constant) request.value = 500;
        const auto check = [&]() noexcept -> DWORD {
            return Clock::now() >= deadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
        };
        Response reply{};
        auto error = operation.Transfer(connection, true, &request, sizeof(request),
            check, 2000, alarm.value);
        if (!error) error = operation.Transfer(connection, false, &reply, sizeof(reply),
            check, 2000, alarm.value);
        if (error == ERROR_OPERATION_ABORTED &&
            WaitForSingleObject(alarm.value, 0) == WAIT_OBJECT_0) error = ERROR_TIMEOUT;
        if (error) return HRESULT_FROM_WIN32(error);
        if (reply.magic != Magic || reply.version != Version || reply.size != sizeof(reply) ||
            reply.sequence != request.sequence) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        return reply.result == S_OK || FAILED(reply.result) ? reply.result : E_UNEXPECTED;
    };
    auto arm = [&](LONG milliseconds) -> HRESULT {
        LARGE_INTEGER due{};
        due.QuadPart = -10000LL * milliseconds;
        return SetWaitableTimer(alarm.value, &due, 0, nullptr, nullptr, FALSE)
            ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    };
    const auto setup = Clock::now() + 2s;
    auto result = arm(2000);
    if (SUCCEEDED(result)) result = exchange(Command::Open, setup);
    if (SUCCEEDED(result)) result = exchange(Command::StopAll, setup);
    if (FAILED(result)) return result;

    // One nonrenewable budget across both commands, including ACK waits.
    // Aim for an early stop. No heartbeat or catch-up after a stall.
    const auto start = Clock::now();
    const auto end = start + 250ms;
    result = arm(250);
    if (SUCCEEDED(result)) result = exchange(Command::Constant, end);
    if (FAILED(result)) return result;
    std::this_thread::sleep_until(start + 100ms);
    result = exchange(Command::StopAll, end);
    if (FAILED(result)) return result;
    const auto stopped = Clock::now();
    result = arm(2000);
    if (SUCCEEDED(result)) result = exchange(Command::Close, stopped + 2s);
    if (SUCCEEDED(result))
        std::cout << "simulated=true stopAckUs=" <<
            std::chrono::duration_cast<std::chrono::microseconds>(stopped - start).count() << "\n";
    return result;
}

enum class Fault { None, RefuseBaseline, Disconnect, WrongSequence, Missing, StopFailure, LateStop };

bool Test(Fault fault) {
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtRehearsal.") +
        std::to_wstring(GetCurrentProcessId());
    Handle server(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    if (!server.valid()) return false;
    const auto client = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (client == INVALID_HANDLE_VALUE) return false;
    constexpr Command expected[]{Command::Open, Command::StopAll, Command::Constant,
        Command::StopAll, Command::Close};
    unsigned received{};
    bool valid = true;
    std::thread peer([&] {
        Message m{};
        DWORD bytes{};
        while (ReadFile(server.value, &m, sizeof(m), &bytes, nullptr)) {
            if (bytes != sizeof(m) || received >= std::size(expected) ||
                m.command != expected[received] || m.sequence != received + 1 ||
                m.value != (received == 2 ? 500 : 0) || m.auxiliary) {
                valid = false;
                DisconnectNamedPipe(server.value);
                return;
            }
            Response reply{};
            reply.sequence = ++received;
            if (received == 2 && fault == Fault::RefuseBaseline) reply.result = E_ACCESSDENIED;
            if (received == 3 && fault == Fault::Disconnect) {
                DisconnectNamedPipe(server.value);
                return;
            }
            if (received == 3 && fault == Fault::WrongSequence) ++reply.sequence;
            if (received == 3 && fault == Fault::Missing) continue;
            if (received == 4 && fault == Fault::StopFailure) reply.result = E_FAIL;
            if (received == 4 && fault == Fault::LateStop) continue;
            if (!WriteFile(server.value, &reply, sizeof(reply), &bytes, nullptr)) {
                valid = false;
                return;
            }
        }
    });
    const auto hr = Rehearse(client, L"inert");
    peer.join();
    if (!valid) return false;
    switch (fault) {
    case Fault::None: return hr == S_OK && received == 5;
    case Fault::RefuseBaseline: return hr == E_ACCESSDENIED && received == 2;
    case Fault::Disconnect: return FAILED(hr) && received == 3;
    case Fault::WrongSequence: return hr == HRESULT_FROM_WIN32(ERROR_INVALID_DATA) && received == 3;
    case Fault::Missing: return hr == HRESULT_FROM_WIN32(ERROR_TIMEOUT) && received == 3;
    case Fault::StopFailure: return hr == E_FAIL && received == 4;
    case Fault::LateStop: return hr == HRESULT_FROM_WIN32(ERROR_TIMEOUT) && received == 4;
    }
    return false;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && wcscmp(argv[1], L"--self-test") == 0) {
        for (auto fault : {Fault::None, Fault::RefuseBaseline, Fault::Disconnect,
                Fault::WrongSequence, Fault::Missing, Fault::StopFailure, Fault::LateStop}) {
            if (!Test(fault)) {
                std::cerr << "Failed scenario " << static_cast<int>(fault) << "\n";
                return 1;
            }
        }
        return 0;
    }
    if (argc != 2 || wcscmp(argv[1], L"--isolated-motor-disconnected") != 0) return 2;
    using namespace dfgt::native_mode;
    std::vector<Candidate> devices;
    ReferenceProfile profile{};
    if (!Scan(devices) || devices.size() != 1 || devices.front().pid != 0xC29A ||
        devices.front().location.empty() || !ReadProfile(devices.front(), profile) ||
        !IsReferenceNative(profile)) return 3;
    const auto pipe = CreateFileW(WatchdogTestPipeName, GENERIC_READ | GENERIC_WRITE,
        0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT |
        SECURITY_IDENTIFICATION, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return 4;
    const auto hr = Rehearse(pipe, devices.front().path);
    if (FAILED(hr)) {
        std::cerr << "Unconfirmed cleanup. Keep motor power disconnected. HRESULT 0x"
            << std::hex << static_cast<unsigned long>(hr) << "\n";
        return 5;
    }
    return 0;
}

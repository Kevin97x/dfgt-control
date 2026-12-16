// Hardware-free comparison of the old polling pattern and event-driven
// named-pipe reads. This is NOT a production broker or a motor test.
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <locale>
#include <numeric>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
constexpr DWORD kTimeoutMs = 2000;
constexpr unsigned kWarmup = 10;
constexpr unsigned kSamples = 200;

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (valid()) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool valid() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }
private:
    HANDLE value_;
};

// Same payload size as the current FFB request, but no protocol commands.
// A private test pipe is never connected to the real broker.
struct Payload {
    LONGLONG sent{};
    std::uint32_t sequence{};
    std::uint8_t padding[1052]{};
};
static_assert(sizeof(Payload) == 1064);

bool Wait(HANDLE event) {
    return WaitForSingleObject(event, kTimeoutMs) == WAIT_OBJECT_0;
}

bool FinishRead(HANDLE pipe, OVERLAPPED& operation, DWORD& bytes) {
    if (Wait(operation.hEvent)) {
        return GetOverlappedResult(pipe, &operation, &bytes, FALSE) != FALSE;
    }
    // Drain cancellation before the stack buffer or OVERLAPPED goes away.
    CancelIoEx(pipe, &operation);
    GetOverlappedResult(pipe, &operation, &bytes, TRUE);
    return false;
}

struct Result {
    std::vector<double> samples;
    bool ok{};
};

Result Run(bool eventDriven, unsigned sampleCount) {
    Result result;
    result.samples.reserve(sampleCount);
    LARGE_INTEGER frequency{};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return result;
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtBenchmark.") +
        std::to_wstring(GetCurrentProcessId()) + L"." +
        std::to_wstring(GetTickCount64()) + (eventDriven ? L".event" : L".poll");
    Handle server(CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    if (!server.valid()) return result;
    Handle client(CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr,
        OPEN_EXISTING, 0, nullptr));
    if (!client.valid()) return result;
    Handle ready(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Handle done(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Handle io(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!ready.valid() || !done.valid() || !io.valid()) return result;
    OVERLAPPED connection{};
    connection.hEvent = io.get();
    if (!ConnectNamedPipe(server.get(), &connection)) {
        const auto error = GetLastError();
        if (error == ERROR_IO_PENDING) {
            DWORD transferred{};
            if (!FinishRead(server.get(), connection, transferred)) return result;
        } else if (error != ERROR_PIPE_CONNECTED) {
            return result;
        }
    }

    std::atomic<bool> failed{false};
    const auto total = kWarmup + sampleCount;
    std::jthread receiver([&] {
        for (unsigned index = 0; index < total; ++index) {
            Payload payload{};
            DWORD bytes{};
            OVERLAPPED operation{};
            operation.hEvent = io.get();
            ResetEvent(io.get());
            bool success = false;
            if (eventDriven) {
                const bool immediate = ReadFile(server.get(), &payload,
                    static_cast<DWORD>(sizeof(payload)), &bytes, &operation) != FALSE;
                const auto error = immediate ? ERROR_SUCCESS : GetLastError();
                SetEvent(ready.get());
                if (immediate) success = true;
                else if (error == ERROR_IO_PENDING) success = FinishRead(server.get(), operation, bytes);
            } else {
                SetEvent(ready.get());
                const auto deadline = GetTickCount64() + kTimeoutMs;
                while (GetTickCount64() < deadline) {
                    DWORD available{};
                    if (!PeekNamedPipe(server.get(), nullptr, 0, nullptr, &available, nullptr)) break;
                    if (available >= sizeof(payload)) {
                        const bool immediate = ReadFile(server.get(), &payload,
                            static_cast<DWORD>(sizeof(payload)), &bytes, &operation) != FALSE;
                        if (immediate) success = true;
                        else if (GetLastError() == ERROR_IO_PENDING) success = FinishRead(server.get(), operation, bytes);
                        break;
                    }
                    Sleep(5);
                }
            }
            LARGE_INTEGER received{};
            QueryPerformanceCounter(&received);
            if (!success || bytes != sizeof(payload) ||
                payload.sequence != index || payload.sent <= 0 || received.QuadPart < payload.sent) {
                failed.store(true);
                SetEvent(done.get());
                return;
            }
            if (index >= kWarmup) {
                result.samples.push_back(static_cast<double>(received.QuadPart - payload.sent) *
                    1000.0 / static_cast<double>(frequency.QuadPart));
            }
            SetEvent(done.get());
        }
    });

    for (unsigned index = 0; index < total; ++index) {
        if (!Wait(ready.get())) { failed.store(true); break; }
        Payload payload{};
        payload.sequence = index;
        LARGE_INTEGER sent{};
        QueryPerformanceCounter(&sent);
        payload.sent = sent.QuadPart;
        DWORD written{};
        // Only one small message is outstanding; the private pipe buffer is
        // larger than the payload. The receiver acknowledges each sample.
        if (!WriteFile(client.get(), &payload, static_cast<DWORD>(sizeof(payload)), &written, nullptr) ||
            written != sizeof(payload) || !Wait(done.get()) || failed.load()) {
            failed.store(true);
            break;
        }
    }
    receiver.join();
    result.ok = !failed.load() && result.samples.size() == sampleCount;
    return result;
}

double Percentile(const std::vector<double>& sorted, double p) {
    const auto rank = static_cast<std::size_t>(
        std::ceil(p * static_cast<double>(sorted.size())));
    return sorted[std::max<std::size_t>(1, rank) - 1];
}

void Print(const char* label, Result& result) {
    std::sort(result.samples.begin(), result.samples.end());
    const auto mean = std::accumulate(result.samples.begin(), result.samples.end(), 0.0) /
        static_cast<double>(result.samples.size());
    std::cout << "  \"" << label << "\": {\"samples\": " << result.samples.size()
        << ", \"meanMs\": " << mean
        << ", \"p50Ms\": " << Percentile(result.samples, 0.50)
        << ", \"p95Ms\": " << Percentile(result.samples, 0.95)
        << ", \"p99Ms\": " << Percentile(result.samples, 0.99)
        << ", \"maxMs\": " << result.samples.back() << "}";
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool smoke = argc == 2 && std::wstring_view(argv[1]) == L"--self-test";
    if (argc != 1 && !smoke) return 2;
    const unsigned count = smoke ? 20u : kSamples;
    auto polling = Run(false, count);
    auto events = Run(true, count);
    if (!polling.ok || !events.ok) {
        std::cerr << "IPC capture failed; no valid comparison.\n";
        return 1;
    }
    std::cout.imbue(std::locale::classic());
    std::cout << std::fixed << std::setprecision(3)
        << "{\n  \"measurement\": \"synthetic-one-way-local-ipc\",\n";
    Print("polling", polling);
    std::cout << ",\n";
    Print("eventDriven", events);
    std::cout << ",\n  \"productionBrokerMeasured\": false,\n"
        << "  \"hardwareLatencyMeasured\": false\n}\n";
    // CI validates successful transport and sample counts only, not speed.
    return 0;
}

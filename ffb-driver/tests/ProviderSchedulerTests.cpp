// Compile the real provider against a process-specific, inert message pipe.
#define DFGT_TIMING_LAB
#define DFGT_PROVIDER_TEST
#include "../src/DfgtDirectInputFfb.cpp"
#include <chrono>
#include <iostream>

namespace {
using namespace std::chrono_literals;
using dfgt::ipc::Command;
using dfgt::ipc::Message;
using dfgt::ipc::Response;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << std::endl;
        std::exit(1);
    }
}

wchar_t kBrokerPipe[128]{};
struct Endpoint {
    HANDLE pipe = CreateNamedPipeW(kBrokerPipe,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr);
    std::atomic<LONG> value{}, periodic{};
    std::atomic<unsigned> constants{}, stops{}, springs{}, beats{}, closes{};
    std::atomic<Command> fail{};
    std::atomic<bool> failClose{};
    std::thread server;

    Endpoint() {
        Check(pipe != INVALID_HANDLE_VALUE, "private endpoint");
        testClient = CreateFileW(kBrokerPipe, GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, 0, nullptr);
        Check(testClient != INVALID_HANDLE_VALUE, "test client");
        DWORD mode = PIPE_READMODE_MESSAGE;
        Check(SetNamedPipeHandleState(testClient, &mode, nullptr, nullptr) != 0, "message mode");
        server = std::thread([this] {
            Check(ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED,
                "connect");
            DWORD bytes{};
            Message m{};
            unsigned sequence = 0;
            while (ReadFile(pipe, &m, sizeof(m), &bytes, nullptr)) {
                Check(bytes == sizeof(m) && m.sequence == ++sequence, "message sequence");
                Response reply{};
                reply.sequence = m.sequence;
                if (m.command == fail) reply.result = E_ACCESSDENIED;
                switch (m.command) {
                case Command::Constant:
                    value = m.value;
                    periodic = m.auxiliary;
                    ++constants;
                    break;
                case Command::Spring: ++springs; break;
                case Command::StopAll: value = periodic = 0; ++stops; break;
                case Command::Heartbeat: ++beats; break;
                case Command::Close:
                    ++closes;
                    if (failClose) reply.result = E_FAIL;
                    break;
                case Command::Open: break;
                default: Check(false, "unexpected command");
                }
                Check(WriteFile(pipe, &reply, sizeof(reply), &bytes, nullptr) &&
                    bytes == sizeof(reply), "reply");
            }
        });
    }
    ~Endpoint() {
        server.join();
        CloseHandle(pipe);
    }
};

template<class Predicate>
void Await(Predicate predicate, const char* label) {
    const auto limit = std::chrono::steady_clock::now() + 2s;
    while (!predicate()) {
        Check(std::chrono::steady_clock::now() < limit, label);
        Sleep(1);
    }
}

struct Session {
    Endpoint endpoint;
    EffectDriver driver;
    DIHIDFFINITINFO init{};
    DWORD axis = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(0);
    LONG direction = 1;
    DICONSTANTFORCE force{500};
    DIEFFECT e{};
    DWORD handle{};
    Session() {
        wchar_t path[] = L"inert";
        init.dwSize = sizeof(init);
        init.pwszDeviceInterface = path;
        const auto hr = driver.DeviceID(0x0800, 1, TRUE, 0, &init);
        if (FAILED(hr)) std::cerr << "begin HRESULT " << std::hex << hr << '\n';
        Check(hr == S_OK, "begin");
        init.pwszDeviceInterface = nullptr;
        e.dwSize = sizeof(e);
        e.dwFlags = DIEFF_OBJECTIDS | DIEFF_CARTESIAN;
        e.dwDuration = 250000;
        e.dwGain = 10000;
        e.cAxes = 1;
        e.rgdwAxes = &axis;
        e.rglDirection = &direction;
        e.cbTypeSpecificParams = sizeof(force);
        e.lpvTypeSpecificParams = &force;
        Check(driver.DownloadEffect(1, 0, &handle, &e, 0) == S_OK, "download");
    }
    HRESULT End() { return driver.DeviceID(0x0800, 1, FALSE, 0, &init); }
    void CommandOk(DWORD cmd) {
        Check(driver.SendForceFeedbackCommand(1, cmd) == S_OK, "command");
    }
};

ULONG64 CpuTime() {
    FILETIME creation{}, exit{}, kernel{}, user{};
    Check(GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user) != 0, "CPU");
    const auto ticks = [](FILETIME t) {
        return (static_cast<ULONG64>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    };
    return ticks(kernel) + ticks(user);
}

void Expiry(bool measure) {
    Session s;
    auto& d = s.driver;
    auto& p = s.endpoint;
    using Clock = std::chrono::steady_clock;
    const auto idle = Clock::now();
    ULONG64 before{}, after{};
    Check(QueryProcessCycleTime(GetCurrentProcess(), &before) != 0, "cycles");
    const auto cpu = CpuTime();
    Sleep(measure ? 5000 : 30);
    const auto elapsedCpu = CpuTime() - cpu;
    Check(QueryProcessCycleTime(GetCurrentProcess(), &after) != 0, "cycles");
    const auto start = Clock::now();
    Check(p.stops == 1 && !p.constants && !p.beats, "quiet idle");
    Check(d.StartEffect(1, s.handle, 0, 1) == S_OK && p.value == 500, "wake");
    Await([&] { return p.constants >= 2; }, "natural expiry");
    const auto end = Clock::now();
    DWORD status{};
    Check(d.GetEffectStatus(1, s.handle, &status) == S_OK && !status &&
        p.value == 0 && p.constants == 2 && end - start >= 250ms, "expiry state");
    Check(s.End() == S_OK && p.closes == 1, "cleanup");
    std::cout << "idleSeconds=" << std::chrono::duration<double>(start-idle).count()
        << " cpuMs=" << static_cast<double>(elapsedCpu) / 10000.0 << " cycles=" << after-before << " expiryMs="
        << std::chrono::duration<double, std::milli>(end-start).count()
        << " constants=" << p.constants << " stops=" << p.stops
        << " heartbeats=" << p.beats << '\n';
}

void StateChanges() {
    Session s;
    auto& d = s.driver;
    auto& p = s.endpoint;
    s.e.dwDuration = INFINITE;
    Check(d.DownloadEffect(1, 0, &s.handle, &s.e, DIEP_START) == S_OK, "download start");
    DWORD other{};
    s.force.lMagnitude = 300;
    Check(d.DownloadEffect(1, 0, &other, &s.e, DIEP_START) == S_OK && p.value == 800, "mix");
    s.force.lMagnitude = 100;
    Check(d.DownloadEffect(1, 0, &other, &s.e, 0) == S_OK && p.value == 600, "update");
    Check(d.SetGain(1, 5000) == S_OK && p.value == 300, "gain");
    s.CommandOk(DISFFC_PAUSE);
    Check(!p.value, "pause");
    s.CommandOk(DISFFC_CONTINUE);
    Check(p.value == 300, "continue");
    s.CommandOk(DISFFC_SETACTUATORSOFF);
    Check(!p.value, "off");
    s.CommandOk(DISFFC_SETACTUATORSON);
    Check(d.DestroyEffect(1, other) == S_OK && p.value == 250, "destroy");
    s.CommandOk(DISFFC_RESET);
    Check(d.StartEffect(1, other, 0, 1) == DIERR_NOTDOWNLOADED, "reset");
    DICONDITION spring{};
    spring.lPositiveCoefficient = 500;
    s.e.lpvTypeSpecificParams = &spring;
    s.e.cbTypeSpecificParams = sizeof(spring);
    s.e.dwStartDelay = 50000;
    s.e.dwDuration = 100000;
    other = 0;
    Check(d.DownloadEffect(1, 7, &other, &s.e, DIEP_START) == S_OK, "delayed spring");
    const auto stops = p.stops.load();
    Await([&] { return p.springs == 1; }, "condition start");
    Await([&] { return p.stops > stops; }, "condition expiry");
    s.CommandOk(DISFFC_RESET);
    DIPERIODIC square{400, 0, 0, 10000000};
    s.e.dwDuration = INFINITE;
    s.e.dwStartDelay = 0;
    s.e.lpvTypeSpecificParams = &square;
    s.e.cbTypeSpecificParams = sizeof(square);
    other = 0;
    Check(d.DownloadEffect(1, 2, &other, &s.e, DIEP_START) == S_OK &&
        p.periodic == 200, "periodic output");
    s.CommandOk(DISFFC_STOPALL);
    const auto sent = p.constants.load();
    Sleep(50);
    Check(!p.periodic && p.constants == sent, "no stale periodic output after stop");
    Check(s.End() == S_OK, "end");
}

void LongDeadline() {
    Session s;
    s.e.dwDuration = INFINITE - 1;
    auto& d = s.driver;
    wchar_t path[] = L"inert";
    s.init.pwszDeviceInterface = path;
    Check(d.DeviceID(0x0800, 2, TRUE, 0, &s.init) == DIERR_ALREADYINITIALIZED &&
        d.SetGain(2, 0) == E_INVALIDARG, "no session replacement");
    Check(d.DownloadEffect(1, 0, &s.handle, &s.e, 0) == S_OK, "long effect");
    Check(d.StartEffect(1, s.handle, 0, INFINITE - 1) == S_OK, "long start");
    Await([&] { return s.endpoint.beats >= 2; }, "active heartbeat");
    Check(s.endpoint.value == 500, "deadline did not wrap");
    s.CommandOk(DISFFC_STOPALL);
    Check(s.End() == S_OK && d.SetGain(1, 5000) == E_INVALIDARG, "closed identity");
}

void Failures() {
    {
        Session s;
        s.endpoint.fail = Command::Heartbeat;
        s.e.dwDuration = INFINITE;
        Check(s.driver.DownloadEffect(1, 0, &s.handle, &s.e, DIEP_START) == S_OK, "heartbeat start");
        Await([&] { return s.endpoint.stops >= 3; }, "heartbeat cleanup");
        DWORD status{};
        Check(s.driver.GetEffectStatus(1, s.handle, &status) == E_ACCESSDENIED &&
            s.endpoint.constants == 1 && s.endpoint.beats == 1, "heartbeat failure latched");
        Check(s.End() == E_ACCESSDENIED, "heartbeat failure preserved");
    }
    {
        Session s;
        Check(s.driver.StartEffect(1, s.handle, 0, 1) == S_OK, "expiry start");
        s.endpoint.fail = Command::Constant;
        Await([&] { return s.endpoint.stops >= 3; }, "failed expiry cleanup");
        Check(s.endpoint.constants == 2 && s.End() == E_ACCESSDENIED, "timer failure");
    }
    {
        Session s;
        s.endpoint.fail = Command::Constant;
        Check(s.driver.StartEffect(1, s.handle, 0, 1) == E_ACCESSDENIED, "failed start");
        Sleep(40);
        Check(s.endpoint.constants == 1, "no ambiguous force retry");
        Check(FAILED(s.End()), "preserve transport failure");
    }
    {
        Session s;
        s.endpoint.failClose = true;
        Check(s.End() == E_FAIL, "close failure");
    }
    {
        Session s;
        s.endpoint.fail = Command::StopAll;
        s.endpoint.failClose = true;
        Check(s.End() == E_ACCESSDENIED && s.endpoint.closes == 1, "first failure");
    }
}
}

int main(int argc, char** argv) {
    Check(swprintf_s(kBrokerPipe, LR"(\\.\pipe\DfgtProviderTest.%lu)",
        GetCurrentProcessId()) > 0, "pipe name");
    const bool measure = argc == 2 && std::strcmp(argv[1], "--measure") == 0;
    Check(SetEnvironmentVariableW(L"DFGT_TIMING_FAST_START", L"0") != 0, "fast start off");
    for (const auto option : {L"0", L"1"}) {
        Check(SetEnvironmentVariableW(L"DFGT_TIMING_IDLE_SCHEDULER", option) != 0, "mode");
        std::cout << "idleScheduler=" << (option[0] == L'1') << " ";
        Expiry(measure);
        StateChanges();
        LongDeadline();
        Failures();
        Check(DllCanUnloadNow() == S_OK, "unload");
    }
}

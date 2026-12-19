// Compile the real provider against a process-specific, inert message pipe.
#define DFGT_PROVIDER_TEST
#include "../src/DfgtDirectInputFfb.cpp"
#define wmain DfgtBrokerUnusedEntryPoint
#include "../broker/DfgtFfbBroker.cpp"
#undef wmain
#include <psapi.h>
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
struct InertDevice {
    std::atomic<LONG> value{}, periodic{}, spring{}, damper{}, friction{}, saturation{};
    std::atomic<unsigned> damperWrites{}, springs{};
    bool open{};
    bool IsOpen() const { return open; }
    HRESULT Open(const wchar_t*) { open = true; return S_OK; }
    HRESULT SetRange(LONG) { return S_OK; }
    HRESULT Constant(LONG v, LONG aux) {
        value = v;
        periodic = aux;
        return S_OK;
    }
    HRESULT StopAll() {
        value = periodic = spring = damper = friction = 0;
        return S_OK;
    }
    HRESULT Spring(LONG, LONG positive, LONG, LONG, LONG, LONG clip) {
        spring = positive;
        saturation = clip;
        ++springs;
        return S_OK;
    }
    HRESULT Damper(LONG, LONG positive, LONG, LONG) {
        damper = positive;
        ++damperWrites;
        return S_OK;
    }
    HRESULT Friction(LONG, LONG positive, LONG, LONG) {
        friction = positive;
        return S_OK;
    }
};

using MeasureClock = std::chrono::steady_clock;
using Microseconds = std::chrono::microseconds;

struct ActiveCapture {
    dfgt::timing::Samples<2048> intervals, statusCalls;
    MeasureClock::time_point previous{};
    dfgt::reports::OutputReport last{};
    unsigned repeated{}, late{};
    DWORD delayMs{};

    void Record(LONG magnitude) {
        const auto now = MeasureClock::now();
        const auto report = dfgt::reports::Constant(magnitude);
        if (previous != MeasureClock::time_point{}) {
            const auto dt = std::chrono::duration_cast<Microseconds>(now - previous).count();
            intervals.Add(0, dt);
            if (dt > 2000) ++late;
            if (report == last) ++repeated;
        }
        last = report;
        previous = now;
        if (delayMs) Sleep(delayMs);
    }
};

struct Endpoint : InertDevice {
    std::atomic<ActiveCapture*> capture{};
    // Only the private server thread invokes the real command dispatcher.
    struct State {
        HANDLE owner{GetCurrentProcess()};
        std::mutex mutex;
        InertDevice& device;
        bool ffbClientConnected{}, controlClientConnected{}, parked{};
        bool forceActive{}, sessionRevoked{};
        HRESULT lastResult{S_OK}, faultLatch{S_OK};
        explicit State(InertDevice& target) : device(target) {}
    };

    HANDLE pipe = CreateNamedPipeW(kBrokerPipe,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr);
    std::atomic<unsigned> constants{}, stops{}, beats{}, closes{};
    std::atomic<bool> leased{};
    std::atomic<unsigned> zeroes{};
    std::atomic<DWORD> zeroDelayMs{};
    std::atomic<bool> holdSample{}, samplePending{};
    std::atomic<Command> fail{};
    std::atomic<bool> failClose{};
    std::atomic<Command> dropReply{}, corruptReply{}, shortReply{};
    std::atomic<bool> disconnected{};
    std::thread server;

    Endpoint() {
        Check(pipe != INVALID_HANDLE_VALUE, "private endpoint");
        testClient = CreateFileW(kBrokerPipe, GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        Check(testClient != INVALID_HANDLE_VALUE, "test client");
        DWORD mode = PIPE_READMODE_MESSAGE;
        Check(SetNamedPipeHandleState(testClient, &mode, nullptr, nullptr) != 0, "message mode");
        server = std::thread([this] {
            Check(ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED,
                "connect");
            State state(*this);
            bool opened{};
            DWORD bytes{};
            Message m{};
            unsigned sequence = 0;
            while (ReadFile(pipe, &m, sizeof(m), &bytes, nullptr)) {
                Check(bytes == sizeof(m) && m.sequence == ++sequence, "message sequence");
                Response reply{};
                reply.sequence = m.sequence;
                reply.result = ProcessMessage(m, state, opened, false, GetTickCount64() + kReadTimeoutMs);
                leased = state.forceActive;
                // Inject a failed acknowledgement after dispatch, when the
                // provider cannot assume that the write had no effect.
                if (m.command == fail) reply.result = E_ACCESSDENIED;
                if (m.command == Command::Constant) {
                    if (auto* sample = capture.load()) sample->Record(m.value);
                    if (!m.value && !m.auxiliary) {
                        ++zeroes;
                        if (const auto delay = zeroDelayMs.load()) Sleep(delay);
                    }
                    if (m.value && holdSample) {
                        samplePending = true;
                        const auto limit = GetTickCount64() + 2000;
                        while (holdSample && GetTickCount64() < limit) Sleep(1);
                        if (fail == Command::Constant) reply.result = E_ACCESSDENIED;
                        samplePending = false;
                    }
                    ++constants;
                }
                if (m.command == Command::StopAll) ++stops;
                if (m.command == Command::Heartbeat) ++beats;
                if (m.command == Command::Close) {
                    ++closes;
                    if (failClose) reply.result = E_FAIL;
                }
                if (m.command == dropReply) continue;
                if (m.command == corruptReply) ++reply.sequence;
                const auto replyBytes = static_cast<DWORD>(
                    m.command == shortReply ? sizeof(reply) - 1 : sizeof(reply));
                Check(WriteFile(pipe, &reply, replyBytes, &bytes, nullptr) &&
                    bytes == replyBytes, "reply");
            }
            disconnected = true;
        });
    }
    ~Endpoint() {
        if (server.joinable()) server.join();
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

DWORD Condition(Session& s, DWORD id, LONG strength, DWORD duration = INFINITE,
                DWORD delay = 0, DWORD handle = 0, DWORD flags = DIEP_START,
                DWORD gain = 10000) {
    DICONDITION parameters{};
    parameters.lPositiveCoefficient = strength;
    parameters.lNegativeCoefficient = -strength;
    parameters.dwPositiveSaturation = parameters.dwNegativeSaturation = 10000;
    auto e = s.e;
    e.dwDuration = duration;
    e.dwStartDelay = delay;
    e.dwGain = gain;
    e.lpvTypeSpecificParams = &parameters;
    e.cbTypeSpecificParams = sizeof(parameters);
    Check(s.driver.DownloadEffect(1, id, &handle, &e, flags) == S_OK, "condition");
    return handle;
}

void CustomCapacity(bool measure) {
    Session s;
    std::array<LONG, 4096> samples{};
    samples.front() = 750;
    DICUSTOMFORCE custom{1, 1000000, static_cast<DWORD>(samples.size()), samples.data()};
    auto e = s.e;
    e.dwDuration = INFINITE;
    e.lpvTypeSpecificParams = &custom;
    e.cbTypeSpecificParams = sizeof(custom);
    auto& d = s.driver;
    DWORD h{};
    const auto start = MeasureClock::now();
    for (unsigned i = 0; i < (measure ? 10000u : 2u); ++i) {
        Check(d.DownloadEffect(1, kCustomForceEffectId, &h, &e, DIEP_NODOWNLOAD) == S_OK &&
            !h, "validate maximum custom");
    }
    if (measure) std::cout << "customValidationUs=" << std::chrono::duration_cast<Microseconds>(
        MeasureClock::now() - start).count() << std::endl;
    samples.back() = 10001;
    Check(d.DownloadEffect(1, kCustomForceEffectId, &h, &e, DIEP_NODOWNLOAD) ==
        DIERR_INVALIDPARAM && !h, "invalid last sample");
    samples.back() = 0;
    ++custom.cSamples;
    Check(d.DownloadEffect(1, kCustomForceEffectId, &h, &e, 0) == DIERR_INVALIDPARAM && !h,
        "oversized sample count");
    --custom.cSamples;
    for (unsigned i = 1; i < kMaximumEffects; ++i) {
        h = 0;
        Check(d.DownloadEffect(1, kCustomForceEffectId, &h, &e, 0) == S_OK && h,
            "custom capacity");
    }
    DWORD extra{};
    Check(d.DownloadEffect(1, kCustomForceEffectId, &extra, &e, 0) == DIERR_DEVICEFULL &&
        !extra, "bounded effect store");
    samples.front() = -750;
    Check(d.StartEffect(1, h, 0, 1) == S_OK && s.endpoint.value == 750,
        "download owns sample data");
    Check(s.End() == S_OK, "custom cleanup");
}

void HeartbeatCadence() {
    Session s;
    DIRAMPFORCE ramp{100, 9000};
    s.e.dwDuration = 2000000;
    s.e.lpvTypeSpecificParams = &ramp;
    s.e.cbTypeSpecificParams = sizeof(ramp);
    const auto start = MeasureClock::now();
    Check(s.driver.DownloadEffect(1, kRampEffectId, &s.handle, &s.e, DIEP_START) == S_OK,
        "active ramp");
    Await([&] { return s.endpoint.constants >= 12 && s.endpoint.beats >= 3; }, "active ramp beats");
    const auto beats = s.endpoint.beats.load();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        MeasureClock::now() - start).count();
    Check(beats <= 1 + elapsed / 100, "heartbeat frequency independent of samples");
    s.CommandOk(DISFFC_STOPALL);
    const auto stopped = s.endpoint.beats.load();
    Sleep(130);
    Check(s.endpoint.beats == stopped && !s.endpoint.leased && !s.endpoint.value,
        "no stale heartbeat after stop");
    Check(s.End() == S_OK, "ramp cleanup");
}

void PendingSampleStatus(bool reject) {
    Session s;
    DIRAMPFORCE ramp{100, 9000};
    s.e.dwDuration = 3000000;
    s.e.lpvTypeSpecificParams = &ramp;
    s.e.cbTypeSpecificParams = sizeof(ramp);
    Check(s.driver.DownloadEffect(1, kRampEffectId, &s.handle, &s.e, DIEP_START) == S_OK,
        "pending ramp");
    auto& p = s.endpoint;
    p.holdSample = true;
    Await([&] { return p.samplePending.load(); }, "hold timer ACK");
    DWORD status{};
    DIDEVICESTATE state{};
    state.dwSize = sizeof(state);
    Check(s.driver.GetEffectStatus(1, s.handle, &status) == S_OK && status == DIEGES_PLAYING &&
        s.driver.GetForceFeedbackState(1, &state) == S_OK &&
        (state.dwState & DIGFFS_ACTUATORSON) && p.samplePending, "read during timer ACK");
    const auto count = p.constants.load();
    if (reject) p.fail = Command::Constant;
    p.holdSample = false;
    if (reject) {
        Await([&] { return !p.leased; }, "pending failure cleanup");
        Check(s.driver.GetEffectStatus(1, s.handle, &status) == E_ACCESSDENIED &&
            s.driver.GetForceFeedbackState(1, &state) == E_ACCESSDENIED &&
            p.constants == count + 1 && s.End() == E_ACCESSDENIED, "pending failure latched");
        return;
    }
    Check(s.driver.StopEffect(1, s.handle) == S_OK && !p.leased && !p.value, "ordered stop");
    Check(s.End() == S_OK, "pending cleanup");
}

void MeasureActive(DWORD delayMs) {
    ActiveCapture capture;
    capture.delayMs = delayMs;
    Session s;
    auto& p = s.endpoint;
    Condition(s, 7, 3000);
    Condition(s, 8, 2000);
    Condition(s, 10, 1000);
    DIRAMPFORCE ramp{100, 1600};
    s.e.dwDuration = 3000000;
    s.e.lpvTypeSpecificParams = &ramp;
    s.e.cbTypeSpecificParams = sizeof(ramp);
    Check(s.driver.DownloadEffect(1, kRampEffectId, &s.handle, &s.e, 0) == S_OK, "ramp");
    p.capture = &capture;
    ULONG64 before{}, after{};
    Check(QueryProcessCycleTime(GetCurrentProcess(), &before) != 0, "active cycles");
    const auto cpu = CpuTime();
    const auto beats = p.beats.load();
    const auto start = MeasureClock::now();
    Check(s.driver.StartEffect(1, s.handle, 0, 1) == S_OK, "ramp start");
    while (MeasureClock::now() - start < 2s) {
        DWORD status{};
        const auto t = MeasureClock::now();
        Check(s.driver.GetEffectStatus(1, s.handle, &status) == S_OK &&
            status == DIEGES_PLAYING, "active status");
        capture.statusCalls.Add(0, std::chrono::duration_cast<Microseconds>(
            MeasureClock::now() - t).count());
        Sleep(5);
    }
    const auto elapsed = std::chrono::duration<double>(MeasureClock::now() - start).count();
    const auto elapsedCpu = CpuTime() - cpu;
    Check(QueryProcessCycleTime(GetCurrentProcess(), &after) != 0, "active cycles");
    PROCESS_MEMORY_COUNTERS_EX memory{};
    Check(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(
        &memory), sizeof(memory)) != 0, "private bytes");
    Check(s.End() == S_OK, "active cleanup");
    p.server.join();
    const auto gaps = capture.intervals.Finish();
    const auto queries = capture.statusCalls.Finish();
    Check(!gaps.dropped && !queries.dropped && gaps.count && queries.count &&
        gaps.count + 1 == p.constants && !p.zeroes, "complete samples");
    std::cout << "delayMs=" << delayMs << " seconds=" << elapsed
        << " cycles=" << after - before << " cpuMs=" << static_cast<double>(elapsedCpu) / 10000
        << " privateBytes=" << memory.PrivateUsage << " beats=" << p.beats - beats
        << " repeatedBytes=" << capture.repeated << " over2ms=" << capture.late;
    const auto print = [](const char* name, const dfgt::timing::Summary& stats) {
        std::cout << " " << name << "(n,p50,p95,p99,max)=" << stats.count << ","
            << stats.p50 << "," << stats.p95 << "," << stats.p99 << "," << stats.maximum;
    };
    print("gapUs", gaps);
    print("statusUs", queries);
    std::cout << std::endl;
}

void MixedEffects() {
    Session s;
    auto& p = s.endpoint;
    auto& d = s.driver;
    const auto spring = Condition(s, 7, 4000);
    Condition(s, 8, 3000);
    Condition(s, 10, 2000);
    Check(d.StartEffect(1, s.handle, 0, 1) == S_OK && p.value == 500, "mixed start");
    Await([&] { return p.constants >= 2; }, "software expiry");
    DWORD status{};
    // Status takes the provider state lock, so the entire render has finished.
    Check(d.GetEffectStatus(1, spring, &status) == S_OK && status == DIEGES_PLAYING &&
        p.leased && p.value == 0 && p.spring == 4000 && p.damper == 3000 && p.friction == 2000,
        "zero constant must not strand logical conditions");
    const auto beats = p.beats.load();
    Await([&] { return p.beats >= beats + 2; }, "continued condition lease");
    Check(d.SetGain(1, 5000) == S_OK && p.spring == 2000 && p.damper == 1500 &&
        p.friction == 1000, "combined gain");
    Condition(s, 7, 6000, INFINITE, 0, spring, 0, 5000);
    Check(p.spring == 1500 && p.saturation == 2500, "per-effect gain");
    s.CommandOk(DISFFC_PAUSE);
    Check(!p.spring && !p.damper && !p.friction, "paused slots");
    s.CommandOk(DISFFC_CONTINUE);
    Check(p.spring == 1500 && p.damper == 1500 && p.friction == 1000, "resume");
    Check(d.StartEffect(1, s.handle, DIES_SOLO, 1) == S_OK &&
        !p.spring && !p.damper && !p.friction &&
        d.GetEffectStatus(1, spring, &status) == S_OK && !status, "solo");
    Check(s.End() == S_OK, "mixed cleanup");
}

void Ownership() {
    Session s;
    auto& p = s.endpoint;
    auto& d = s.driver;
    const auto old = Condition(s, 8, 2000);
    const auto recent = Condition(s, 9, 6000);
    Check(p.damper == 6000 && p.damperWrites == 2, "one shared slot owner");
    Condition(s, 8, 3000, INFINITE, 0, old, 0);
    Check(p.damper == 6000 && p.damperWrites == 3, "update preserves priority");
    Check(d.DestroyEffect(1, recent) == S_OK && p.damper == 3000, "fallback owner");
    Condition(s, 9, 4000, 200000, 50000);
    Await([&] { return p.damper == 4000; }, "delayed takeover");
    Await([&] { return p.damper == 3000; }, "natural fallback");
    Check(d.StopEffect(1, old) == S_OK && !p.damper, "last owner stopped");
    Check(s.End() == S_OK, "ownership cleanup");
}

void PeriodicAndDeadlines() {
    Session s;
    auto& p = s.endpoint;
    auto& d = s.driver;
    const auto h = Condition(s, 7, 5000);
    DIPERIODIC square{400, 0, 0, 10000000};
    DWORD periodic{};
    s.e.dwDuration = 150000;
    s.e.lpvTypeSpecificParams = &square;
    s.e.cbTypeSpecificParams = sizeof(square);
    Check(d.DownloadEffect(1, 2, &periodic, &s.e, DIEP_START) == S_OK &&
        p.periodic == 400 && p.spring == 5000, "periodic overlap");
    Await([&] { return p.constants >= 2; }, "periodic expiry");
    DWORD status{};
    Check(d.GetEffectStatus(1, periodic, &status) == S_OK && !status &&
        p.spring == 5000 && p.leased, "periodic zero restores spring");
    Check(d.SetGain(1, 0) == S_OK && !p.spring && !p.saturation, "zero gain");
    Check(d.SetGain(1, 10000) == S_OK && p.spring == 5000, "gain restored");

    // Shorten the original lifetime without restarting or reviving it.
    Condition(s, 7, 5000, 1, 0, h, 0);
    Check(d.GetEffectStatus(1, h, &status) == S_OK && !status && !p.spring &&
        !p.leased, "shorter lifetime");
    Condition(s, 7, 5000, INFINITE, 0, h, 0);
    Check(!p.spring, "no implicit restart");
    Condition(s, 7, 3000, 0, 0, h, 0);
    Check(d.StartEffect(1, h, 0, INFINITE) == S_OK && !p.spring &&
        d.GetEffectStatus(1, h, &status) == S_OK && !status, "zero duration");
    Check(s.End() == S_OK, "periodic cleanup");
}

void SuppressedConditions() {
    Session s;
    auto& p = s.endpoint;
    s.CommandOk(DISFFC_SETACTUATORSOFF);
    Condition(s, 10, 1000, INFINITE, 10000);
    const auto stops = p.stops.load();
    Sleep(100);
    Check(p.stops == stops && !p.friction && !p.leased, "no repeated stop while disabled");
    s.CommandOk(DISFFC_SETACTUATORSON);
    Check(p.friction == 1000 && p.leased, "delayed condition on enable");
    s.CommandOk(DISFFC_RESET);
    Check(!p.friction && !p.leased && s.End() == S_OK, "condition reset");
}

void ConditionFailures() {
    {
        Session zero;
        Condition(zero, 7, 5000);
        Check(zero.driver.StartEffect(1, zero.handle, 0, 1) == S_OK, "zero failure start");
        zero.endpoint.fail = Command::Constant;
        Await([&] { return zero.endpoint.constants == 2; }, "zero failure");
        Check(zero.End() == E_ACCESSDENIED && zero.endpoint.springs == 2 &&
            !zero.endpoint.spring, "no restore on failed zero");
    }
    Session s;
    auto& p = s.endpoint;
    const auto h = Condition(s, 7, 4000);
    Check(s.driver.StartEffect(1, s.handle, 0, 1) == S_OK, "mixed failure start");
    p.fail = Command::Spring;
    const auto stops = p.stops.load();
    Await([&] { return p.stops > stops; }, "failed restore cleanup");
    DWORD status{};
    Check(s.driver.GetEffectStatus(1, h, &status) == E_ACCESSDENIED &&
        !p.spring && p.springs == 3 && s.End() == E_ACCESSDENIED, "restore fault");
}

void RepeatedZeroes() {
    Session s;
    auto& p = s.endpoint;
    auto& d = s.driver;
    Condition(s, 7, 4000);
    LONG samples[]{500, 0, -500, 0};
    DICUSTOMFORCE custom{1, 60000, 4, samples};
    auto e = s.e;
    e.dwDuration = INFINITE;
    e.lpvTypeSpecificParams = &custom;
    e.cbTypeSpecificParams = sizeof(custom);
    DWORD handle{};
    p.zeroDelayMs = 12;
    Check(d.DownloadEffect(1, kCustomForceEffectId, &handle, &e, DIEP_START) == S_OK,
        "custom waveform");
    // The timer owns the state lock during the delayed response. A competing
    // gain change must serialize and all later restores must use the new gain.
    Await([&] { return p.zeroes >= 1; }, "first zero");
    Check(d.SetGain(1, 5000) == S_OK, "gain during zero");
    Await([&] { return p.zeroes >= 5; }, "repeated zeroes");
    Check(d.StopEffect(1, handle) == S_OK && p.spring == 2000 && p.leased &&
        !p.value && p.springs == p.zeroes + 4, "one restore per acknowledged zero");
    // Initial spring, waveform start, gain change and waveform stop each
    // render once in addition to the natural zero transitions above.
    Check(s.End() == S_OK && !p.spring, "waveform cleanup");
}

void FastStartIsolation() {
    Check(SetEnvironmentVariableW(L"DFGT_TIMING_FAST_START", L"1") != 0, "enable lab gate");
    Session s;
    auto& p = s.endpoint;
    auto& d = s.driver;
    Check(d.StartEffect(1, s.handle, 0, 1) == S_OK && p.stops == 2, "first start guarded");
    Check(d.StopEffect(1, s.handle) == S_OK && p.stops == 3, "explicit stop retained");
#ifdef DFGT_TIMING_LAB
    Check(d.StartEffect(1, s.handle, 0, 1) == S_OK && p.stops == 3 &&
        p.value == 500, "one acknowledged fast start");
#else
    Check(d.StartEffect(1, s.handle, 0, 1) == S_OK && p.stops == 4 &&
        p.value == 500, "normal restart always stops first");
#endif
    Check(d.StopEffect(1, s.handle) == S_OK, "second stop");
    Condition(s, 7, 3000);
    const auto stops = p.stops.load();
    Check(d.StartEffect(1, s.handle, 0, 1) == S_OK && p.stops == stops + 1 &&
        p.spring == 3000 && p.value == 500, "mixed effects never take shortcut");
    Check(s.End() == S_OK, "fast cleanup");
    Check(SetEnvironmentVariableW(L"DFGT_TIMING_FAST_START", L"0") != 0, "reset lab gate");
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

void UncertainReply(unsigned scenario) {
    Session s;
    auto& p = s.endpoint;
    const auto expected = HRESULT_FROM_WIN32(
        scenario == 0 ? ERROR_TIMEOUT : ERROR_INVALID_DATA);
    if (scenario == 0) p.dropReply = Command::Constant;
    else if (scenario == 1) p.corruptReply = Command::Constant;
    else p.shortReply = Command::Constant;
    const auto begin = MeasureClock::now();
    const auto result = s.driver.StartEffect(1, s.handle, 0, 1);
    const auto elapsed = MeasureClock::now() - begin;
    Check(result == expected && elapsed < 2s, "uncertain reply fails without indefinite wait");
    if (scenario == 0) Check(elapsed >= 200ms, "timeout did not fire prematurely");
    Await([&] { return p.disconnected.load(); }, "uncertain reply disconnects");
    DWORD status{};
    DIDEVICESTATE state{};
    state.dwSize = sizeof(state);
    Check(s.driver.GetEffectStatus(1, s.handle, &status) == expected &&
        s.driver.GetForceFeedbackState(1, &state) == expected, "both status APIs preserve transport fault");
    Check(s.driver.StartEffect(1, s.handle, 0, 1) == expected &&
        s.End() == expected, "no rearm and first error preserved");
    Check(p.constants == 1 && p.stops == 2 && !p.beats && !p.closes,
        "no replay or new frame on uncertain stream");
}

void MissingCloseReply() {
    Session s;
    s.endpoint.dropReply = Command::Close;
    const auto begin = MeasureClock::now();
    Check(s.End() == HRESULT_FROM_WIN32(ERROR_TIMEOUT) &&
        MeasureClock::now() - begin < 2s, "missing Close reply fails");
    Await([&] { return s.endpoint.disconnected.load(); }, "Close timeout disconnects");
    Check(s.endpoint.closes == 1 && s.endpoint.stops == 2 &&
        !s.endpoint.constants, "Close never replayed");
}

void Failures() {
    {
        Session s;
        s.endpoint.fail = Command::Heartbeat;
        s.e.dwDuration = INFINITE;
        Check(s.driver.DownloadEffect(1, 0, &s.handle, &s.e, DIEP_START) == S_OK, "heartbeat start");
        Await([&] { return s.endpoint.stops >= 3; }, "heartbeat cleanup");
        DWORD status{};
        DIDEVICESTATE state{};
        state.dwSize = sizeof(state);
        Check(s.driver.GetEffectStatus(1, s.handle, &status) == E_ACCESSDENIED &&
            s.driver.GetForceFeedbackState(1, &state) == E_ACCESSDENIED &&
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
    const bool idle = argc == 2 && std::strcmp(argv[1], "--active-idle") == 0;
    const bool precise = argc == 2 && std::strcmp(argv[1], "--active-precise") == 0;
    const bool deadline = argc == 2 && std::strcmp(argv[1], "--active-deadline") == 0;
    Check(SetEnvironmentVariableW(L"DFGT_TIMING_PRECISE_TICK", precise ? L"1" : L"0"), "tick");
    Check(SetEnvironmentVariableW(L"DFGT_TIMING_DEADLINE_TICK", deadline ? L"1" : L"0"), "deadline tick");
    if (idle || precise || deadline || (argc == 2 && std::strcmp(argv[1], "--active") == 0)) {
        std::cout << "activeMode=" << (idle ? "idle" : deadline ? "deadline" : precise ? "precise" : "relative")
            << " processBits=" << sizeof(void*) * 8 << std::endl;
        Check(SetEnvironmentVariableW(L"DFGT_TIMING_IDLE_SCHEDULER", (idle || precise) ? L"1" : L"0"), "mode");
        CustomCapacity(true);
        MeasureActive(0);
        MeasureActive(1);
        return 0;
    }
#ifdef DFGT_TIMING_LAB
    constexpr unsigned modes = 2;
#else
    constexpr unsigned modes = 4;
#endif
    for (unsigned mode = 0; mode < modes; ++mode) {
        const auto option = mode == 1 || mode == 2 ? L"1" : L"0";
        const bool highResolution = mode == 2;
        const bool deadlineMode = mode == 3;
        if (measure && (highResolution || deadlineMode)) break;
        Check(SetEnvironmentVariableW(L"DFGT_TIMING_PRECISE_TICK", highResolution ? L"1" : L"0"), "tick");
        Check(SetEnvironmentVariableW(L"DFGT_TIMING_DEADLINE_TICK", deadlineMode ? L"1" : L"0"), "deadline tick");
        Check(SetEnvironmentVariableW(L"DFGT_TIMING_IDLE_SCHEDULER", option) != 0, "mode");
        std::cout << "precise=" << highResolution << " deadline=" << deadlineMode
            << " idleScheduler=" << (option[0] == L'1') << " ";
        Expiry(measure);
        StateChanges();
        CustomCapacity(false);
        HeartbeatCadence();
        PendingSampleStatus(false);
        PendingSampleStatus(true);
        MixedEffects();
        Ownership();
        PeriodicAndDeadlines();
        SuppressedConditions();
        ConditionFailures();
        RepeatedZeroes();
        FastStartIsolation();
        LongDeadline();
        Failures();
        for (unsigned scenario = 0; scenario < 3; ++scenario) UncertainReply(scenario);
        MissingCloseReply();
        Check(DllCanUnloadNow() == S_OK, "unload");
    }
}

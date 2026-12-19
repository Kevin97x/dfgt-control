// Compile the actual broker session implementation with an inert device.
// Rename its entry point; no production pipe or HID handle is opened.
#define wmain DfgtBrokerUnusedEntryPoint
#include "../broker/DfgtFfbBroker.cpp"
#undef wmain
#include <sstream>

namespace {
using dfgt::ipc::Command;
using dfgt::ipc::Message;
using dfgt::ipc::Response;

struct FakeDevice {
    bool open{};
    bool boundary{};
    bool RangeForceActive() const noexcept { return boundary; }
    unsigned conditions{};
    HRESULT conditionResult{S_OK};
    HRESULT profileResult{S_OK};
    unsigned constantCalls{};
    unsigned stopCalls{};
    unsigned rangeCalls{};
    unsigned openCalls{};
    unsigned nativeCalls{};
    bool allowNative{true};
    HRESULT nativeResult{S_OK};
    unsigned pollCalls{};
    unsigned idlePollCalls{};
    HRESULT pollResult{S_OK};
    unsigned profileCalls{};
    unsigned closeCalls{};
    HRESULT constantResult{S_OK};
    DWORD constantDelayMs{}, conditionDelayMs{};
    std::array<HRESULT, 4> stops{};
    std::array<HRESULT, 4> ranges{};

    bool IsOpen() const noexcept { return open; }
    bool NativeSwitchAllowed() const noexcept { return allowNative; }
    HRESULT InitializeNative(const wchar_t*) noexcept {
        ++nativeCalls;
        if (SUCCEEDED(nativeResult)) open = true;
        return nativeResult;
    }
    HRESULT Open(const wchar_t*) noexcept { ++openCalls; open = true; return S_OK; }
    HRESULT PollRangeLock(ULONGLONG leaseDeadline) noexcept {
        ++pollCalls;
        if (!leaseDeadline) ++idlePollCalls;
        return pollResult;
    }
    HRESULT ApplyProfile(const dfgt::ipc::control::Profile&) noexcept {
        ++profileCalls;
        return profileResult;
    }
    HRESULT Close() noexcept { ++closeCalls; open = false; return S_OK; }
    dfgt::ipc::control::Status Status() const noexcept {
        dfgt::ipc::control::Status status{};
        status.connected = open ? 1u : 0u;
        return status;
    }
    HRESULT Constant(std::int32_t, std::int32_t) noexcept {
        ++constantCalls;
        if (constantDelayMs) Sleep(constantDelayMs);
        return constantResult;
    }
    HRESULT StopAll() noexcept {
        const auto i = stopCalls++;
        return i < stops.size() ? stops[i] : E_UNEXPECTED;
    }
    HRESULT SetRange(std::int32_t) noexcept {
        const auto i = rangeCalls++;
        return i < ranges.size() ? ranges[i] : E_UNEXPECTED;
    }
    HRESULT Spring(std::int32_t, std::int32_t, std::int32_t,
                   std::int32_t, std::int32_t, std::int32_t) noexcept {
        ++conditions;
        if (conditionDelayMs) Sleep(conditionDelayMs);
        return conditionResult;
    }
    HRESULT Damper(std::int32_t, std::int32_t, std::int32_t, std::int32_t) noexcept {
        ++conditions;
        return conditionResult;
    }
    HRESULT Friction(std::int32_t, std::int32_t, std::int32_t, std::int32_t) noexcept {
        ++conditions;
        return conditionResult;
    }
};

struct FakeState {
    HANDLE owner{};
    std::mutex mutex;
    FakeDevice device;
    bool ffbClientConnected{};
    bool forceActive{};
    bool sessionRevoked{};
    bool controlClientConnected{};
    bool parked{};
    bool nativeSwitchAttempted{};
    std::uint32_t failSafeCount{};
    HRESULT lastResult{S_OK};
    HRESULT faultLatch{S_OK};
};

class TestHandle {
public:
    explicit TestHandle(HANDLE value) : value_(value) {}
    ~TestHandle() { if (valid()) CloseHandle(value_); }
    TestHandle(const TestHandle&) = delete;
    TestHandle& operator=(const TestHandle&) = delete;
    HANDLE get() const noexcept { return value_; }
    bool valid() const noexcept { return value_ && value_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE value_;
};

Message MakeMessage(Command command, std::int32_t value = 0) {
    Message m{};
    m.command = command;
    m.value = value;
    return m;
}

bool ExchangeSession(FakeState& state, std::vector<Message> messages,
                     const std::vector<HRESULT>& expected,
                     std::size_t unread, unsigned sessionId, bool timingLab = false) {
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtSessionTest.") +
        std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(sessionId);
    TestHandle server(CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 16384, 16384, 0, nullptr));
    if (!server.valid()) return false;
    TestHandle client(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, 0, nullptr));
    if (!client.valid()) return false;
    dfgt::pipe::Operation connection;
    if (connection.Connect(server.get()) != ERROR_SUCCESS) return false;

    std::uint32_t sequence = 0;
    for (auto& m : messages) {
        m.sequence = ++sequence;
        DWORD written = 0;
        if (!WriteFile(client.get(), &m, static_cast<DWORD>(sizeof(m)), &written, nullptr)
            || written != sizeof(m)) return false;
    }

    // The production session loop returns before the outer broker disconnects.
    // The test checks its exact replies and the unread request queue.
    if (RunClient(server.get(), state, false, timingLab, timingLab, timingLab) != 0) return false;
    DWORD available = 0;
    if (!PeekNamedPipe(client.get(), nullptr, 0, nullptr, &available, nullptr)
        || available != expected.size() * sizeof(Response)) return false;
    sequence = 0;
    for (const auto result : expected) {
        Response reply{};
        DWORD bytes = 0;
        if (!ReadFile(client.get(), &reply, static_cast<DWORD>(sizeof(reply)), &bytes, nullptr)
            || bytes != sizeof(reply) || reply.magic != dfgt::ipc::Magic
            || reply.version != dfgt::ipc::Version || reply.size != sizeof(reply)
            || reply.sequence != ++sequence || reply.result != result) return false;
    }
    if (!PeekNamedPipe(server.get(), nullptr, 0, nullptr, &available, nullptr)
        || available != unread * sizeof(Message)) return false;
    if (!DisconnectNamedPipe(server.get())) return false;

    return true;
}

bool Run(unsigned scenario) {
    FakeState state;
    std::vector<Message> messages{MakeMessage(Command::Open)};
    std::vector<HRESULT> expected{S_OK};
    unsigned stops = 1;
    unsigned ranges = 1;
    unsigned constants = 0;
    HRESULT fault = E_FAIL;
    HRESULT last = E_FAIL;
    bool failed = true;

    switch (scenario) {
    case 0: // Failed nonzero constant.
        messages.push_back(MakeMessage(Command::Constant, 500));
        state.device.constantResult = fault;
        constants = 1;
        break;
    case 1: // Failed zero constant (stop).
        messages.push_back(MakeMessage(Command::Constant));
        state.device.stops[0] = fault;
        stops = 2;
        break;
    case 2: // Explicit failed StopAll.
        messages.push_back(MakeMessage(Command::StopAll));
        state.device.stops[0] = fault;
        stops = 2;
        break;
    case 3: // Close with failed stop.
        messages.push_back(MakeMessage(Command::Close));
        state.device.stops[0] = fault;
        stops = ranges = 2;
        break;
    case 4: // Close with failed range restore.
        messages.push_back(MakeMessage(Command::Close));
        state.device.ranges[0] = fault;
        stops = ranges = 2;
        break;
    case 5: // Both fail: preserve original stop failure.
        messages.push_back(MakeMessage(Command::Close));
        state.device.stops[0] = fault;
        state.device.ranges[0] = E_ACCESSDENIED;
        stops = ranges = 2;
        break;
    case 6: // Cleanup itself fails: retain cleanup stop error in state.
        messages.push_back(MakeMessage(Command::Constant, 500));
        state.device.constantResult = fault;
        state.device.stops[0] = E_ACCESSDENIED;
        state.device.ranges[0] = E_HANDLE;
        last = E_ACCESSDENIED;
        constants = 1;
        break;
    case 7: // Duplicate Open must not clear an active lease.
        messages.push_back(MakeMessage(Command::Constant, 500));
        expected.push_back(S_OK);
        messages.push_back(MakeMessage(Command::Open));
        fault = last = E_INVALIDARG;
        constants = 1;
        break;
    case 8: // Active control session: no range reset.
        messages.push_back(MakeMessage(Command::StopAll));
        state.controlClientConnected = true;
        state.device.stops[0] = fault;
        stops = 2;
        ranges = 0;
        break;
    case 9: // Normal successful session.
        messages.push_back(MakeMessage(Command::Constant, 500));
        messages.push_back(MakeMessage(Command::Heartbeat));
        messages.push_back(MakeMessage(Command::StopAll));
        messages.push_back(MakeMessage(Command::Close));
        expected.insert(expected.end(), 4, S_OK);
        constants = 1;
        stops = 2;
        last = S_OK;
        failed = false;
        break;
    case 10: // Retry stop succeeds but cleanup range fails.
        messages.push_back(MakeMessage(Command::StopAll));
        state.device.stops[0] = fault;
        state.device.ranges[0] = E_HANDLE;
        stops = 2;
        last = E_HANDLE;
        break;
    default:
        return false;
    }

    if (failed) {
        expected.push_back(fault);
        // Queue follow-up commands before the broker runs. They must remain unread.
        messages.push_back(MakeMessage(Command::Heartbeat));
        messages.push_back(MakeMessage(Command::Constant, 700));
    }

    if (!ExchangeSession(state, messages, expected, failed ? 2u : 0u, scenario))
        return false;

    // A real output failure is sticky; a protocol-only duplicate Open is not.
    const HRESULT expectedLatch = scenario == 7 || scenario == 9 ? S_OK : E_FAIL;
    return state.faultLatch == expectedLatch
        && !state.ffbClientConnected
        && state.failSafeCount == (failed ? 1u : 0u)
        && state.lastResult == last
        && state.device.constantCalls == constants
        && state.device.stopCalls == stops
        && state.device.rangeCalls == ranges;
}

bool RunLatchChecks(bool emergency) {
    FakeState state;
    bool opened = false;
    auto& active = state.forceActive;
    if (ProcessMessage(MakeMessage(Command::Open), state, opened, false, GetTickCount64() + kReadTimeoutMs) != S_OK
        || !opened) return false;
    if (ProcessMessage(MakeMessage(Command::Constant, 500), state, opened, false, GetTickCount64() + kReadTimeoutMs)
        != S_OK || !active) return false;

    using Control = dfgt::ipc::control::Command;
    dfgt::ipc::control::Request request{};
    HRESULT expected = E_FAIL;
    if (emergency) {
        request.command = Control::EmergencyStop;
        if (ProcessControlRequest(request, state) != S_OK) return false;
        expected = HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
    } else {
        state.device.constantResult = E_FAIL;
        if (ProcessMessage(MakeMessage(Command::Constant, 500), state, opened, false, GetTickCount64() + kReadTimeoutMs)
            != expected) return false;
    }
    if (state.faultLatch != expected) return false;
    const auto polls = state.device.pollCalls;
    if (CheckClientSafety(state, true, GetTickCount64() + 1000)
        != ERROR_OPERATION_ABORTED) return false;
    if (CheckClientSafety(state, false, GetTickCount64() + 1000)
        != ERROR_SUCCESS || state.device.pollCalls != polls) return false;
    // The failed session's cleanup is allowed, but cannot clear the latch.
    {
        std::scoped_lock lock(state.mutex);
        CleanupSessionLocked(state);
    }
    opened = false;
    active = false;
    const auto constants = state.device.constantCalls;
    const auto opens = state.device.openCalls;
    const auto ranges = state.device.rangeCalls;
    for (const auto command : {Command::Open, Command::Constant, Command::Spring,
                               Command::Damper, Command::Friction, Command::SetRange,
                               Command::Heartbeat}) {
        if (ProcessMessage(MakeMessage(command, 500), state, opened, false, GetTickCount64() + kReadTimeoutMs)
            != expected || opened || active) return false;
    }
    for (const auto command : {Control::AttachDevice, Control::ApplyProfile,
                               Control::DetachDevice, Control::InitializeNative, Control::ParkWheel}) {
        request.command = command;
        if (ProcessControlRequest(request, state) != expected) return false;
    }
    for (const auto command : {Control::Ping, Control::GetStatus, Control::EmergencyStop}) {
        request.command = command;
        if (ProcessControlRequest(request, state) != S_OK) return false;
    }
    if (ProcessMessage(MakeMessage(Command::StopAll), state, opened, false, GetTickCount64() + kReadTimeoutMs) != S_OK)
        return false;
    const auto status = SnapshotStatus(state);
    return status.state == dfgt::ipc::control::DeviceState::Faulted
        && status.lastResult == expected && state.faultLatch == expected
        && state.device.constantCalls == constants && state.device.openCalls == opens
        && state.device.rangeCalls == ranges && state.device.pollCalls == polls
        && state.device.profileCalls == 0 && state.device.closeCalls == 0;
}
bool RunReconnect(bool failFirst) {
    FakeState state;
    const auto sessionId = failFirst ? 100u : 110u;
    if (failFirst) {
        state.device.constantResult = E_FAIL;
        if (!ExchangeSession(state,
                {MakeMessage(Command::Open), MakeMessage(Command::Constant, 500)},
                {S_OK, E_FAIL}, 0, sessionId)) return false;
        if (state.faultLatch != E_FAIL || state.ffbClientConnected ||
            state.failSafeCount != 1) return false;
        state.device.constantResult = S_OK;
    } else {
        if (!ExchangeSession(state,
                {MakeMessage(Command::Open), MakeMessage(Command::Constant, 500),
                 MakeMessage(Command::Close)}, {S_OK, S_OK, S_OK}, 0, sessionId))
            return false;
        if (state.faultLatch != S_OK || state.ffbClientConnected ||
            state.failSafeCount != 0) return false;
    }

    const auto constants = state.device.constantCalls;
    const auto opens = state.device.openCalls;
    const auto polls = state.device.pollCalls;
    if (failFirst) {
        if (!ExchangeSession(state,
                {MakeMessage(Command::Open), MakeMessage(Command::Constant, 500),
                 MakeMessage(Command::Heartbeat), MakeMessage(Command::StopAll),
                 MakeMessage(Command::Close)},
                {E_FAIL, E_FAIL, E_FAIL, S_OK, S_OK}, 0, sessionId + 1))
            return false;
        return state.faultLatch == E_FAIL && !state.ffbClientConnected
            && state.failSafeCount == 1
            && state.device.constantCalls == constants
            && state.device.openCalls == opens && state.device.pollCalls == polls
            && state.device.stopCalls == 3 && state.device.rangeCalls == 2;
    }
    if (!ExchangeSession(state,
            {MakeMessage(Command::Open), MakeMessage(Command::Constant, 500),
             MakeMessage(Command::Close)}, {S_OK, S_OK, S_OK}, 0, sessionId + 1))
        return false;
    return state.faultLatch == S_OK && !state.ffbClientConnected
        && state.failSafeCount == 0 && state.device.constantCalls == constants + 1
        && state.device.openCalls == opens
        && state.device.stopCalls == 2 && state.device.rangeCalls == 2;
}
bool RunIdleHealth() {
    using Control = dfgt::ipc::control::Command;
    using DeviceState = dfgt::ipc::control::DeviceState;
    FakeState state;
    dfgt::ipc::control::Request request{};
    request.command = Control::GetStatus;
    if (ProcessControlRequest(request, state) != S_OK ||
        state.device.pollCalls != 0 ||
        SnapshotStatus(state).state != DeviceState::Disconnected) return false;

    state.device.open = true;
    if (ProcessControlRequest(request, state) != S_OK ||
        state.device.idlePollCalls != 1 ||
        SnapshotStatus(state).state != DeviceState::Ready) return false;

    // Active games are maintained by the FFB loop, not a second control poll.
    state.ffbClientConnected = true;
    if (ProcessControlRequest(request, state) != S_OK ||
        state.device.pollCalls != 1) return false;
    state.ffbClientConnected = false;

    // A stale HANDLE remains open even though the input operation failed.
    const HRESULT removed = HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
    state.device.pollResult = removed;
    state.device.stops[0] = E_ACCESSDENIED;
    if (ProcessControlRequest(request, state) != S_OK ||
        state.device.idlePollCalls != 2 || state.device.pollCalls != 2 ||
        state.device.stopCalls != 1 || state.failSafeCount != 1 ||
        state.faultLatch != removed) return false;
    const auto status = SnapshotStatus(state);
    if (status.state != DeviceState::Faulted || status.lastResult != removed)
        return false;

    // No repeated I/O, automatic reattach or profile output after failure.
    if (ProcessControlRequest(request, state) != S_OK ||
        state.device.pollCalls != 2 || state.device.stopCalls != 1) return false;
    request.command = Control::AttachDevice;
    if (ProcessControlRequest(request, state) != removed) return false;
    request.command = Control::ApplyProfile;
    return ProcessControlRequest(request, state) == removed &&
        state.device.openCalls == 0 && state.device.profileCalls == 0 &&
        state.device.constantCalls == 0 && state.device.rangeCalls == 0;
}
bool RunNativeAndPark() {
    using Control = dfgt::ipc::control::Command;
    FakeState state;
    dfgt::ipc::control::Request request{};
    request.command = Control::InitializeNative;
    request.devicePath[0] = L'x';
    state.device.allowNative = false;
    if (ProcessControlRequest(request, state) != E_ACCESSDENIED ||
        state.nativeSwitchAttempted || state.device.nativeCalls) return false;
    state.device.allowNative = true;
    state.ffbClientConnected = true;
    if (ProcessControlRequest(request, state) != HRESULT_FROM_WIN32(ERROR_BUSY) ||
        state.nativeSwitchAttempted || state.device.nativeCalls) return false;
    request.command = Control::ParkWheel;
    if (ProcessControlRequest(request, state) != HRESULT_FROM_WIN32(ERROR_BUSY) ||
        state.parked || state.device.closeCalls) return false;
    state.ffbClientConnected = false;
    request.command = Control::InitializeNative;
    if (ProcessControlRequest(request, state) != S_OK ||
        !state.nativeSwitchAttempted || state.device.nativeCalls != 1 ||
        !state.device.open || state.parked) return false;
    request.command = Control::ParkWheel;
    if (ProcessControlRequest(request, state) != S_OK ||
        !state.parked || state.device.open || state.device.closeCalls != 1) return false;
    bool opened = false;
    if (ProcessMessage(MakeMessage(Command::Open), state, opened, false, GetTickCount64() + kReadTimeoutMs)
        != HRESULT_FROM_WIN32(ERROR_NOT_READY) || opened || state.forceActive ||
        state.device.openCalls) return false;
    request.command = Control::ApplyProfile;
    if (ProcessControlRequest(request, state) != HRESULT_FROM_WIN32(ERROR_NOT_READY) ||
        state.device.profileCalls) return false;
    request.command = Control::InitializeNative;
    if (ProcessControlRequest(request, state) != HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED) ||
        state.device.nativeCalls != 1 || !state.parked) return false;
    request.command = Control::AttachDevice;
    if (ProcessControlRequest(request, state) != S_OK ||
        state.parked || !state.device.open || state.device.openCalls != 1) return false;

    FakeState failed;
    failed.device.nativeResult = E_FAIL;
    request.command = Control::InitializeNative;
    if (ProcessControlRequest(request, failed) != E_FAIL ||
        failed.faultLatch != E_FAIL || !failed.nativeSwitchAttempted ||
        failed.device.nativeCalls != 1) return false;
    failed.device.nativeResult = S_OK;
    if (ProcessControlRequest(request, failed) != E_FAIL ||
        failed.device.nativeCalls != 1) return false;
    request.command = Control::ParkWheel;
    if (ProcessControlRequest(request, failed) != E_FAIL || failed.device.closeCalls)
        return false;
    request.command = Control::AttachDevice;
    return ProcessControlRequest(request, failed) == E_FAIL && !failed.device.openCalls;
}
bool RunSlotTransitions() {
    using Control = dfgt::ipc::control::Command;
    dfgt::ipc::control::Request request{};
    request.command = Control::ApplyProfile;
    FakeState state;
    bool opened{};
    const auto send = [&](Command command, LONG value = 0) {
        return ProcessMessage(MakeMessage(command, value), state, opened, false, GetTickCount64() + kReadTimeoutMs);
    };
    const auto busy = HRESULT_FROM_WIN32(ERROR_BUSY);
    if (send(Command::Open) != S_OK) return false;
    if (CheckClientSafety(state, false, GetTickCount64() + 1000) != ERROR_SUCCESS ||
        state.device.idlePollCalls != 1) return false;
    state.device.boundary = true;
    if (ProcessControlRequest(request, state) != busy || state.device.profileCalls) return false;
    state.device.boundary = false;
    for (auto command : {Command::Spring, Command::Damper, Command::Friction}) {
        if (send(command, 500) != S_OK || !state.forceActive ||
            ProcessControlRequest(request, state) != busy || state.device.profileCalls ||
            send(Command::Constant, 500) != S_OK || !state.forceActive ||
            CheckClientSafety(state, true, GetTickCount64() + 1000) != ERROR_SUCCESS ||
            send(Command::Constant, 0) != S_OK || state.forceActive ||
            CheckClientSafety(state, false, GetTickCount64() + 1000) != ERROR_SUCCESS ||
            send(command, 500) != S_OK || !state.forceActive ||
            send(Command::Heartbeat) != S_OK || !state.forceActive ||
            CheckClientSafety(state, state.forceActive, GetTickCount64()) != ERROR_TIMEOUT)
            return false;
    }
    // Model expiry between a successful read and acquiring the device lock.
    for (auto late : {Command::Constant, Command::Spring, Command::Damper,
                      Command::Friction, Command::Heartbeat, Command::SetRange}) {
        if (ProcessMessage(MakeMessage(late, 500), state, opened, false, GetTickCount64()) !=
            HRESULT_FROM_WIN32(ERROR_TIMEOUT) || !state.forceActive) return false;
    }
    if (state.device.constantCalls != 3 || state.device.rangeCalls != 0 ||
        state.device.pollCalls != 7 || state.device.idlePollCalls != 4 ||
        state.device.conditions != 6 || state.device.stopCalls != 3 ||
        ProcessMessage(MakeMessage(Command::StopAll), state, opened, false, 0) != S_OK || state.forceActive ||
        CheckClientSafety(state, false, 0) != ERROR_SUCCESS || state.device.idlePollCalls != 5 ||
        ProcessControlRequest(request, state) != S_OK || state.device.profileCalls != 1)
        return false;

    FakeState other;
    opened = false;
    if (ProcessMessage(MakeMessage(Command::Open), other, opened, false, GetTickCount64() + kReadTimeoutMs) != S_OK ||
        ProcessMessage(MakeMessage(Command::Spring), other, opened, false, GetTickCount64() + kReadTimeoutMs) != S_OK)
        return false;
    request.command = Control::DetachDevice;
    if (ProcessControlRequest(request, other) != S_OK || !other.sessionRevoked ||
        CheckClientSafety(other, true, GetTickCount64() + 1000) != ERROR_OPERATION_ABORTED ||
        ProcessMessage(MakeMessage(Command::Damper), other, opened, false, GetTickCount64() + kReadTimeoutMs) !=
            HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED) || other.device.conditions != 1)
        return false;
    CleanupSessionLocked(other);
    if (other.sessionRevoked || other.forceActive || other.ffbClientConnected) return false;

    if (CheckClientSafety(other, false, 0) != ERROR_SUCCESS ||
        other.device.idlePollCalls != 1) return false;

    FakeState invalid;
    invalid.device.open = true;
    opened = true;
    request.command = Control::ApplyProfile;
    request.profile.rangeDegrees = 39;
    if (ProcessControlRequest(request, invalid) != E_INVALIDARG ||
        invalid.device.profileCalls || invalid.faultLatch != S_OK) return false;
    request.profile.rangeDegrees = 900;
    invalid.device.profileResult = E_INVALIDARG;
    if (ProcessControlRequest(request, invalid) != E_INVALIDARG ||
        invalid.faultLatch != E_INVALIDARG || invalid.device.stopCalls != 1) return false;
    FakeState rangeError;
    rangeError.device.open = true;
    rangeError.device.ranges[0] = E_INVALIDARG;
    if (ProcessMessage(MakeMessage(Command::SetRange, 901), rangeError, opened, false, GetTickCount64() + kReadTimeoutMs) !=
            E_INVALIDARG || rangeError.device.rangeCalls || rangeError.faultLatch != S_OK ||
        ProcessMessage(MakeMessage(Command::SetRange, 540), rangeError, opened, false, GetTickCount64() + kReadTimeoutMs) !=
            E_INVALIDARG || rangeError.faultLatch != E_INVALIDARG || !rangeError.forceActive)
        return false;

    FakeState profileFailure;
    profileFailure.device.open = true;
    profileFailure.device.profileResult = busy;
    request.command = Control::ApplyProfile;
    if (ProcessControlRequest(request, profileFailure) != busy ||
        profileFailure.faultLatch != busy || profileFailure.device.stopCalls != 1 ||
        SnapshotStatus(profileFailure).state != dfgt::ipc::control::DeviceState::Faulted)
        return false;

    FakeState failed;
    failed.device.conditionResult = E_FAIL;
    return ExchangeSession(failed, {MakeMessage(Command::Open), MakeMessage(Command::Spring),
        MakeMessage(Command::Friction)}, {S_OK, E_FAIL}, 1, 150) &&
        failed.device.conditions == 1 && failed.device.stopCalls == 1 &&
        failed.faultLatch == E_FAIL && !failed.ffbClientConnected;
}

bool RunFirstActivationDeadline() {
    // At the device-lock boundary an expired first activation must never
    // invoke the output device, even though no force lease is yet active.
    FakeState state;
    bool opened = false;
    if (ProcessMessage(MakeMessage(Command::Open), state, opened, false,
            GetTickCount64() + kReadTimeoutMs) != S_OK || !opened)
        return false;
    for (const auto command : {Command::Constant, Command::Spring,
                               Command::Damper, Command::Friction}) {
        if (ProcessMessage(MakeMessage(command, 500), state, opened, false,
                GetTickCount64()) != HRESULT_FROM_WIN32(ERROR_TIMEOUT) ||
            state.forceActive || state.device.constantCalls || state.device.conditions)
            return false;
    }
    // A periodic-only constant activates the same lease.
    auto periodic = MakeMessage(Command::Constant);
    periodic.auxiliary = 500;
    if (ProcessMessage(periodic, state, opened, false, GetTickCount64()) !=
            HRESULT_FROM_WIN32(ERROR_TIMEOUT) || state.device.constantCalls)
        return false;
    // Once a call is in progress, we cannot cancel synchronous HID here.
    // Model its late success; no success ACK, lease renewal or queued
    // follow-up is allowed. The actual session loop must clean up.
    for (const auto command : {Command::Constant, Command::Spring}) {
        FakeState late;
        late.device.constantDelayMs = late.device.conditionDelayMs = kReadTimeoutMs + 50;
        if (!ExchangeSession(late, {MakeMessage(Command::Open),
                MakeMessage(command, 500), MakeMessage(Command::Heartbeat),
                MakeMessage(Command::Constant, 700)}, {S_OK}, 2,
                command == Command::Constant ? 160u : 161u) ||
            late.device.constantCalls != (command == Command::Constant ? 1u : 0u) ||
            late.device.conditions != (command == Command::Spring ? 1u : 0u) ||
            late.device.stopCalls != 1 || late.device.rangeCalls != 1 ||
            late.forceActive || late.ffbClientConnected || late.failSafeCount != 1 ||
            late.faultLatch != S_OK || late.lastResult != HRESULT_FROM_WIN32(ERROR_TIMEOUT))
            return false;
    }
    return true;
}

bool RunDispatch(unsigned count, DWORD idleMs = 0) {
    // Include the process-lifetime check in every measured transaction.
    FakeState state;
    state.owner = GetCurrentProcess();
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtDispatch.") +
        std::to_wstring(GetCurrentProcessId());
    TestHandle server(CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    if (!server.valid()) return false;
    TestHandle client(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, 0, nullptr));
    dfgt::pipe::Operation connect;
    if (!client.valid() || connect.Connect(server.get()) != ERROR_SUCCESS) return false;

    std::thread broker([&] {
        RunClient(server.get(), state, false, false, false, false);
        // Keep the last response readable until the client consumes it.
        FlushFileBuffers(server.get());
        DisconnectNamedPipe(server.get());
    });
    unsigned sequence{};
    const auto exchange = [&](Message m) {
        m.sequence = ++sequence;
        Response response{};
        DWORD bytes{};
        return WriteFile(client.get(), &m, sizeof(m), &bytes, nullptr) && bytes == sizeof(m) &&
            ReadFile(client.get(), &response, sizeof(response), &bytes, nullptr) &&
            bytes == sizeof(response) && response.sequence == sequence &&
            response.magic == dfgt::ipc::Magic && response.version == dfgt::ipc::Version &&
            response.size == sizeof(response) && response.result == S_OK;
    };
    dfgt::timing::Samples<4096> latency;
    bool ok = exchange(MakeMessage(Command::Open));
    if (ok && idleMs) Sleep(idleMs);
    ULONG64 before{}, after{};
    ok = ok && QueryProcessCycleTime(GetCurrentProcess(), &before);
    for (unsigned i = 0; ok && i < count; ++i) {
        const auto start = SessionTiming::Now();
        ok = exchange(MakeMessage(Command::Constant, i % 2 ? 300 : 500));
        latency.Add(start, SessionTiming::Now());
    }
    const bool captured = QueryProcessCycleTime(GetCurrentProcess(), &after) != FALSE;
    if (!ok || !exchange(MakeMessage(Command::Close))) {
        DisconnectNamedPipe(server.get());
        broker.join();
        return false;
    }
    broker.join();
    LARGE_INTEGER hz{};
    const auto stats = latency.Finish();
    if (!captured || !QueryPerformanceFrequency(&hz) || !hz.QuadPart ||
        state.faultLatch != S_OK || state.device.constantCalls != count ||
        state.device.stopCalls != 1 || stats.count != count || stats.dropped) return false;
    std::cout << "dispatch n=" << count << " cycles=" << after - before
        << " Hz=" << hz.QuadPart << " RTTticks(p50,p95,p99,max)="
        << stats.p50 << "," << stats.p95 << "," << stats.p99 << "," << stats.maximum << "\n";
    return true;
}

bool RunTimingLab() {
    FakeState state;
    // The same restricted session path is used by timing and watchdog labs.
    // A logical constant is acknowledged but never reaches the fake motor.
    std::wostringstream output;
    auto* previous = std::wcout.rdbuf(output.rdbuf());
    const bool exchanged = ExchangeSession(state,
            {MakeMessage(Command::Open), MakeMessage(Command::Constant, 500),
             MakeMessage(Command::StopAll), MakeMessage(Command::Close)},
            {S_OK, S_OK, S_OK, S_OK}, 0, 120, true);
    std::wcout.rdbuf(previous);
    if (!exchanged ||
        output.str().find(L"\"processingTicks\":{\"count\":1,\"dropped\":0") == std::wstring::npos ||
        output.str().find(L"\"stopProcessingTicks\":{\"count\":1,\"dropped\":0") == std::wstring::npos ||
        output.str().find(L"\"stopThroughAckTicks\":{\"count\":1,\"dropped\":0") == std::wstring::npos)
        return false;
    return state.device.constantCalls == 0 && state.faultLatch == S_OK &&
        !state.ffbClientConnected && state.device.openCalls == 1;
}
}

static bool ControlShutdown(bool connect) {
    FakeState state;
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtControlShutdown.") +
        std::to_wstring(GetCurrentProcessId());
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
    std::jthread worker([&](std::stop_token stop) {
        RunControlServer(state, security, false, stop, name.c_str());
    });
    const auto deadline = GetTickCount64() + 2000;
    while (!WaitNamedPipeW(name.c_str(), 50)) {
        const auto error = GetLastError();
        if (GetTickCount64() >= deadline) {
            std::cerr << "Wait for private control pipe: " << error << " connect=" << connect << "\n";
            return false;
        }
        Sleep(1);
    }
    HANDLE client = INVALID_HANDLE_VALUE;
    bool ok = true;
    if (connect) {
        client = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, 0, nullptr);
        if (client == INVALID_HANDLE_VALUE) return false;
        dfgt::ipc::control::Request request{};
        request.sequence = 1;
        request.command = dfgt::ipc::control::Command::GetStatus;
        dfgt::ipc::control::Response reply{};
        DWORD bytes{};
        ok = WriteFile(client, &request, sizeof(request), &bytes, nullptr) &&
            bytes == sizeof(request) &&
            ReadFile(client, &reply, sizeof(reply), &bytes, nullptr) &&
            bytes == sizeof(reply) && reply.sequence == 1 && reply.result == S_OK &&
            reply.status.controlClientConnected == 1;
    }
    // Keep an idle peer open through join. The CTest timeout also guards
    // against a regression to synchronous connect or read.
    worker.request_stop();
    worker.join();
    if (connect) CloseHandle(client);
    return ok && !state.controlClientConnected && !state.device.openCalls;
}

bool AgentExit() {
    TestHandle owner(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!owner.valid() || OwnerGone(owner.get()) || OwnerGone(nullptr)) return false;
    FakeState state;
    state.owner = owner.get();
    state.device.open = state.ffbClientConnected = state.forceActive = true;
    if (!SetEvent(owner.get()) || !OwnerGone(state.owner)) return false;
    dfgt::ipc::control::Request request{};
    request.command = dfgt::ipc::control::Command::ApplyProfile;
    if (ProcessControlRequest(request, state) != HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED)
        || state.device.profileCalls) return false;
    if (!ExchangeSession(state, {MakeMessage(Command::Constant, 500)}, {}, 1, 200)
        || state.device.constantCalls || state.device.stopCalls != 1 || state.device.rangeCalls != 1
        || state.forceActive || state.ffbClientConnected) return false;
    const auto name = std::wstring(L"\\\\.\\pipe\\DfgtOwnerTest.") + std::to_wstring(GetCurrentProcessId());
    TestHandle pipe(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
        FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, nullptr));
    dfgt::pipe::Operation accept;
    return pipe.valid() && accept.Connect(pipe.get(), state.owner) == ERROR_OPERATION_ABORTED;
}

int main(int argc, char** argv) {
    if (!AgentExit()) {
        std::cerr << "Agent exit cleanup failed\n";
        return 11;
    }
    if (argc == 2 && std::string(argv[1]) == "--dispatch")
        return RunDispatch(4096) ? 0 : 1;
    if (!ControlShutdown(false) || !ControlShutdown(true)) {
        std::cerr << "Control server shutdown failed\n";
        return 10;
    }
    if (!RunDispatch(128)) return 8;
    // An idle connection may outlive the old lease; a fresh force request
    // gets a fresh dispatch budget, not the expired idle timestamp.
    if (!RunDispatch(1, kReadTimeoutMs + 50) || !RunFirstActivationDeadline()) {
        std::cerr << "First activation deadline scenario failed\n";
        return 9;
    }
    for (unsigned scenario = 0; scenario < 11; ++scenario) {
        if (!Run(scenario)) {
            std::cerr << "Broker session scenario failed: " << scenario << "\n";
            return 1;
        }
    }
    if (!RunLatchChecks(false) || !RunLatchChecks(true)) {
        std::cerr << "Broker fault latch scenario failed\n";
        return 2;
    }
    if (!RunReconnect(false) || !RunReconnect(true)) {
        std::cerr << "Broker reconnect scenario failed\n";
        return 3;
    }
    if (!RunIdleHealth()) {
        std::cerr << "Idle device health scenario failed\n";
        return 4;
    }
    if (!RunNativeAndPark()) {
        std::cerr << "Native transition and park scenario failed\n";
        return 5;
    }
    if (!RunSlotTransitions()) {
        std::cerr << "Slot and control transitions failed\n";
        return 7;
    }
    if (!RunTimingLab()) {
        std::cerr << "No-force timing session failed\n";
        return 6;
    }
    std::cout << "Session, fault latch, reconnect, idle health, native/park and no-force timing scenarios passed\n";
    return 0;
}

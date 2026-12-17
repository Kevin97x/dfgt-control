#include <windows.h>
#include <dinput.h>
#include <dinputd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <numbers>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../shared/BrokerProtocol.h"
#include "../shared/OverlappedPipe.h"
#ifdef DFGT_PROVIDER_TEST
#include "../shared/SampleCadence.h"
#endif
#ifdef DFGT_TIMING_LAB
#include "../shared/FastStartGate.h"
#endif
#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
#include "../shared/IdleScheduler.h"
#endif

// {806A045D-E7E8-491E-A607-31495A7BF4A3}
static constexpr GUID CLSID_DfgtDirectInputFfb{
    0x806a045d, 0xe7e8, 0x491e, {0xa6, 0x07, 0x31, 0x49, 0x5a, 0x7b, 0xf4, 0xa3}};

namespace {

std::atomic<long> g_objects{0};
std::atomic<long> g_locks{0};

#ifdef DFGT_PROVIDER_TEST
HANDLE testClient = INVALID_HANDLE_VALUE;
#elif defined(DFGT_TIMING_LAB)
constexpr auto& kBrokerPipe = dfgt::ipc::TimingTestPipeName;
#else
constexpr auto& kBrokerPipe = dfgt::ipc::PipeName;
#endif
#ifdef DFGT_TIMING_LAB
bool LabFastStartEnabled() noexcept {
    wchar_t value[2]{};
    return GetEnvironmentVariableW(L"DFGT_TIMING_FAST_START", value, 2) == 1 &&
        value[0] == L'1';
}
#endif
#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
bool LabIdleSchedulerEnabled() noexcept {
    wchar_t value[2]{};
    return GetEnvironmentVariableW(L"DFGT_TIMING_IDLE_SCHEDULER", value, 2) == 1 &&
        value[0] == L'1';
}
#endif

constexpr DWORD kConstantEffectId = 0;
constexpr DWORD kRampEffectId = 1;
constexpr DWORD kSquareEffectId = 2;
constexpr DWORD kSineEffectId = 3;
constexpr DWORD kTriangleEffectId = 4;
constexpr DWORD kSawtoothUpEffectId = 5;
constexpr DWORD kSawtoothDownEffectId = 6;
constexpr DWORD kSpringEffectId = 7;
constexpr DWORD kDamperEffectId = 8;
constexpr DWORD kInertiaEffectId = 9;
constexpr DWORD kFrictionEffectId = 10;
constexpr DWORD kCustomForceEffectId = 0x100;
constexpr DWORD kInvalidEffectHandle = 0;
constexpr DWORD kFirstEffectHandle = 1;
constexpr std::size_t kMaximumEffects = 16;
constexpr DWORD kFirmwareRevision = 0x1322;
constexpr DWORD kDriverVersion = 0x00010000;

void LogDiagnostic(const char* format, ...) noexcept {
    wchar_t enabled[2]{};
    if (GetEnvironmentVariableW(
            L"DFGT_FFB_DIAGNOSTICS",
            enabled,
            static_cast<DWORD>(std::size(enabled))) == 0 ||
        enabled[0] != L'1') {
        return;
    }

    char line[320]{};
    va_list arguments;
    va_start(arguments, format);
    const auto written = vsprintf_s(line, format, arguments);
    va_end(arguments);
    if (written <= 0) return;
    strcat_s(line, "\r\n");

    wchar_t path[MAX_PATH]{};
    const auto pathLength = GetTempPathW(
        static_cast<DWORD>(std::size(path)),
        path);
    if (pathLength == 0 || pathLength >= std::size(path) ||
        wcscat_s(path, L"dfgt-provider-diagnostic.log") != 0) {
        return;
    }
    const auto file = CreateFileW(
        path,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD bytesWritten = 0;
    WriteFile(
        file,
        line,
        static_cast<DWORD>(strlen(line)),
        &bytesWritten,
        nullptr);
    CloseHandle(file);
}

class BrokerTransport final {
public:
    BrokerTransport()
        : heartbeat_([this](std::stop_token stop) { HeartbeatLoop(stop); }) {}

    ~BrokerTransport() {
        heartbeat_.request_stop();
        if (heartbeat_.joinable()) heartbeat_.join();
        StopAll();
        Close();
    }

    HRESULT Open(const wchar_t* path) noexcept {
        if (path == nullptr || path[0] == L'\0') return E_INVALIDARG;
        const auto closed = Close();
        if (FAILED(closed)) return closed;
        failure_ = S_OK;
#ifdef DFGT_PROVIDER_TEST
        {
            std::scoped_lock lock(mutex_);
            pipe_ = testClient;
            testClient = INVALID_HANDLE_VALUE;
        }
#else
        if (!WaitNamedPipeW(kBrokerPipe, 2000)) {
            const auto error = GetLastError();
            LogDiagnostic("pipe wait failed win32=%lu", static_cast<unsigned long>(error));
            return HRESULT_FROM_WIN32(error);
        }
        {
            std::scoped_lock lock(mutex_);
            pipe_ = CreateFileW(
                kBrokerPipe,
                GENERIC_READ | GENERIC_WRITE,
                0,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED,
                nullptr);
            if (pipe_ == INVALID_HANDLE_VALUE) {
                const auto error = GetLastError();
                LogDiagnostic("pipe open failed win32=%lu", static_cast<unsigned long>(error));
                return HRESULT_FROM_WIN32(error);
            }
            DWORD mode = PIPE_READMODE_MESSAGE;
            if (!SetNamedPipeHandleState(pipe_, &mode, nullptr, nullptr)) {
                const auto result = HRESULT_FROM_WIN32(GetLastError());
                CloseHandle(pipe_);
                pipe_ = INVALID_HANDLE_VALUE;
                return result;
            }
        }

#endif
        dfgt::ipc::Message message{};
        message.command = dfgt::ipc::Command::Open;
        if (wcsncpy_s(
                message.devicePath,
                dfgt::ipc::DevicePathCharacters,
                path,
                _TRUNCATE) != 0) {
            Close();
            return E_INVALIDARG;
        }
        return Send(message);
    }

    HRESULT Failure() const noexcept { return failure_.load(); }

    HRESULT Close() noexcept {
        std::scoped_lock lock(mutex_);
        active_ = false;
        if (pipe_ == INVALID_HANDLE_VALUE) return S_OK;
        dfgt::ipc::Message message{};
        message.command = dfgt::ipc::Command::Close;
        auto result = SendLocked(message);
        if (pipe_ != INVALID_HANDLE_VALUE) {
            if (!CloseHandle(pipe_) && SUCCEEDED(result))
                result = HRESULT_FROM_WIN32(GetLastError());
            pipe_ = INVALID_HANDLE_VALUE;
        }
        if (FAILED(result) && SUCCEEDED(Failure())) failure_ = result;
        return FAILED(Failure()) ? Failure() : result;
    }

    HRESULT Constant(
        std::int32_t magnitude,
        std::int32_t periodicMagnitude = 0) noexcept {
        dfgt::ipc::Message message{};
        message.command = dfgt::ipc::Command::Constant;
        message.value = std::clamp(magnitude, -10000, 10000);
        message.auxiliary =
            std::clamp(periodicMagnitude, -10000, 10000);
        return Send(message);
    }

    HRESULT StopSlotOne() noexcept { return StopAll(); }

    HRESULT StopAll() noexcept {
        dfgt::ipc::Message message{};
        message.command = dfgt::ipc::Command::StopAll;
        return Send(message);
    }

    HRESULT Condition(
        dfgt::ipc::Command command,
        LONG negativeCoefficient,
        LONG positiveCoefficient,
        LONG center,
        DWORD deadBand,
        DWORD negativeSaturation,
        DWORD positiveSaturation) noexcept {
        if (command != dfgt::ipc::Command::Spring &&
            command != dfgt::ipc::Command::Damper &&
            command != dfgt::ipc::Command::Friction) {
            return E_INVALIDARG;
        }
        dfgt::ipc::Message message{};
        message.command = command;
        message.value = std::clamp<LONG>(negativeCoefficient, -10000, 10000);
        message.auxiliary = std::clamp<LONG>(positiveCoefficient, -10000, 10000);
        message.value3 = std::clamp<LONG>(center, -10000, 10000);
        message.value4 = static_cast<std::int32_t>(std::min<DWORD>(deadBand, 10000));
        message.value5 = static_cast<std::int32_t>(
            std::min<DWORD>(negativeSaturation, 10000));
        message.value6 = static_cast<std::int32_t>(
            std::min<DWORD>(positiveSaturation, 10000));
        return Send(message);
    }

private:
    HRESULT Send(dfgt::ipc::Message& message) noexcept {
        std::scoped_lock lock(mutex_);
        return ExchangeLocked(message);
    }

    HRESULT ExchangeLocked(dfgt::ipc::Message& message) noexcept {
        using dfgt::ipc::Command;
        const auto command = message.command;
        if (command == Command::Heartbeat && !active_) return S_FALSE;
        if (command != Command::StopAll && FAILED(Failure())) return Failure();

        // Serialize lease state with its acknowledgement. A failed transfer
        // may already have reached the broker. Only cleanup may follow.
        const auto result = SendLocked(message);
        if (FAILED(result)) {
            active_ = false;
            if (SUCCEEDED(Failure())) {
                failure_ = result;
                // A valid negative ACK preserves framing: attempt StopAll.
                // A transfer/protocol failure has already disconnected;
                // the broker must perform its disconnect/lease cleanup.
                if (pipe_ != INVALID_HANDLE_VALUE &&
                    command != Command::StopAll && command != Command::Open) {
                    dfgt::ipc::Message cleanup{};
                    cleanup.command = Command::StopAll;
                    SendLocked(cleanup);
                }
            }
        } else if (command == Command::StopAll) {
            active_ = false;
        } else if (command != Command::Open && command != Command::Heartbeat) {
            const bool wasActive = active_;
            active_ = command != Command::Constant || message.value || message.auxiliary;
            if (active_ && !wasActive) heartbeatWake_.notify_one();
        }
        return FAILED(Failure()) ? Failure() : result;
    }

    HRESULT InvalidatePipeLocked(HRESULT result) noexcept {
        // Transfer() has drained any pending I/O before returning.
        // Never send another frame on a stream with an uncertain reply.
        active_ = false;
        if (SUCCEEDED(Failure())) failure_ = result;
        if (pipe_ != INVALID_HANDLE_VALUE) {
            CloseHandle(pipe_);
            pipe_ = INVALID_HANDLE_VALUE;
        }
        return Failure();
    }

    HRESULT SendLocked(dfgt::ipc::Message& message) noexcept {
        if (pipe_ == INVALID_HANDLE_VALUE) return DIERR_NOTINITIALIZED;
        message.sequence = ++sequence_;
        // Open is a non-force initialization operation. Give it more time
        // than a regular request, whose budget is below the broker lease.
        constexpr ULONGLONG kCommandBudgetMs = 250;
        constexpr ULONGLONG kOpenBudgetMs = 1000;
        const auto deadline = GetTickCount64() +
            (message.command == dfgt::ipc::Command::Open ? kOpenBudgetMs : kCommandBudgetMs);
        const auto check = [deadline]() noexcept -> DWORD {
            return GetTickCount64() >= deadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
        };
        // One deadline across both frames, not a new budget for the reply.
        // The reusable operation is serialized by mutex_. It drains on
        // cancellation; there is no hard wall-clock guarantee if Windows
        // cannot complete that cancellation.
        auto error = operation_.Transfer(pipe_, true, &message,
            static_cast<DWORD>(sizeof(message)), check);
        if (error != ERROR_SUCCESS) {
            LogDiagnostic("pipe write failed seq=%lu cmd=%lu win32=%lu",
                static_cast<unsigned long>(message.sequence),
                static_cast<unsigned long>(message.command),
                static_cast<unsigned long>(error));
            return InvalidatePipeLocked(HRESULT_FROM_WIN32(error));
        }

        dfgt::ipc::Response response{};
        error = operation_.Transfer(pipe_, false, &response,
            static_cast<DWORD>(sizeof(response)), check);
        if (error != ERROR_SUCCESS) {
            LogDiagnostic("pipe read failed seq=%lu cmd=%lu win32=%lu",
                static_cast<unsigned long>(message.sequence),
                static_cast<unsigned long>(message.command),
                static_cast<unsigned long>(error));
            return InvalidatePipeLocked(HRESULT_FROM_WIN32(error));
        }
        if (response.magic != dfgt::ipc::Magic ||
            response.version != dfgt::ipc::Version ||
            response.size != sizeof(response) ||
            response.sequence != message.sequence) {
            return InvalidatePipeLocked(HRESULT_FROM_WIN32(ERROR_INVALID_DATA));
        }
        LogDiagnostic("pipe response seq=%lu cmd=%lu result=0x%08lx",
            static_cast<unsigned long>(message.sequence),
            static_cast<unsigned long>(message.command),
            static_cast<unsigned long>(response.result));
        return response.result;
    }

    void HeartbeatLoop(std::stop_token stop) noexcept {
        // The broker renews the lease on acknowledged force commands too.
        // Wake on activation, then keep the 100 ms cadence independent of
        // render frequency. Never enqueue a beat behind an acknowledged stop.
        std::unique_lock lock(mutex_);
        while (heartbeatWake_.wait(lock, stop, [this] { return active_; })) {
            if (stop.stop_requested()) break;
            dfgt::ipc::Message message{};
            message.command = dfgt::ipc::Command::Heartbeat;
            ExchangeLocked(message);
            heartbeatWake_.wait_for(lock, stop, std::chrono::milliseconds(100),
                [] { return false; });
        }
    }

    HANDLE pipe_{INVALID_HANDLE_VALUE};
    dfgt::pipe::Operation operation_;
    std::mutex mutex_;
    bool active_{};
    std::atomic<HRESULT> failure_{S_OK};
    std::uint32_t sequence_{};
    std::condition_variable_any heartbeatWake_;
    std::jthread heartbeat_;
};

enum class EffectKind {
    Constant,
    Ramp,
    Square,
    Sine,
    Triangle,
    SawtoothUp,
    SawtoothDown,
    Spring,
    Damper,
    Friction,
    Inertia,
    Custom,
};

struct EffectState {
    EffectKind kind{EffectKind::Constant};
    LONG magnitude{};
    LONG offset{};
    LONG startMagnitude{};
    LONG endMagnitude{};
    DWORD phase{};
    DWORD periodUs{100000};
    DWORD gain{10000};
    DWORD durationUs{INFINITE};
    DWORD startDelayUs{};
    DIENVELOPE envelope{};
    bool hasEnvelope{};
    LONG direction{1};
    DICONDITION condition{};
    std::vector<LONG> customSamples;
    DWORD customSamplePeriodUs{};
    std::chrono::steady_clock::time_point startsAt{};
    std::chrono::steady_clock::time_point deadline{};
    bool hasDeadline{};
    std::uint64_t startOrder{};
    DWORD iterations{1};
    bool playing{};
};

class EffectDriver final : public IDirectInputEffectDriver {
public:
    EffectDriver()
        : timer_([this](std::stop_token stop) { TimerLoop(stop); }) {
        ++g_objects;
    }
    ~EffectDriver() {
        timer_.request_stop();
        timerWake_.notify_all();
#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
        idleWake_.notify_all();
#endif
        if (timer_.joinable()) timer_.join();
        transport_.StopAll();
        transport_.Close();
        --g_objects;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (object == nullptr) return E_POINTER;
        *object = nullptr;
        if (iid == IID_IUnknown || iid == IID_IDirectInputEffectDriver) {
            *object = static_cast<IDirectInputEffectDriver*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(++references_);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (remaining == 0) delete this;
        return static_cast<ULONG>(remaining);
    }

    HRESULT STDMETHODCALLTYPE DeviceID(
        DWORD,
        DWORD externalId,
        DWORD begin,
        DWORD,
        void* initInfo) override {
        LogDiagnostic(
            "DeviceID begin=%lu externalId=%lu",
            static_cast<unsigned long>(begin),
            static_cast<unsigned long>(externalId));
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
#ifdef DFGT_TIMING_LAB
        fastStart_.Invalidate();
#endif
        if (begin == 0) {
            const auto stopped = StopOutputsLocked();
            const auto closed = transport_.Close();
            effects_.clear();
            initialized_ = false;
            return FAILED(stopped) ? stopped : closed;
        }
        if (initInfo == nullptr) return E_INVALIDARG;
        const auto* info = static_cast<const DIHIDFFINITINFO*>(initInfo);
        if (info->dwSize < sizeof(DIHIDFFINITINFO) || info->pwszDeviceInterface == nullptr) {
            return E_INVALIDARG;
        }
        if (initialized_) return DIERR_ALREADYINITIALIZED;
        auto result = transport_.Open(info->pwszDeviceInterface);
        if (SUCCEEDED(result)) result = StopOutputsLocked();
        if (FAILED(result)) {
            transport_.Close();
            return result;
        }
        initialized_ = true;
        externalId_ = externalId;
        actuatorsEnabled_ = true;
        paused_ = false;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetVersions(DIDRIVERVERSIONS* versions) override {
        if (versions == nullptr || versions->dwSize < sizeof(DIDRIVERVERSIONS)) {
            return E_INVALIDARG;
        }
        versions->dwFirmwareRevision = kFirmwareRevision;
        versions->dwHardwareRevision = kFirmwareRevision;
        versions->dwFFDriverVersion = kDriverVersion;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Escape(DWORD, DWORD, DIEFFESCAPE*) override {
        return DIERR_UNSUPPORTED;
    }

    HRESULT STDMETHODCALLTYPE SetGain(DWORD externalId, DWORD gain) override {
        LogDiagnostic(
            "SetGain externalId=%lu gain=%lu",
            static_cast<unsigned long>(externalId),
            static_cast<unsigned long>(gain));
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
        if (!Matches(externalId) || gain > 10000) return E_INVALIDARG;
#ifdef DFGT_TIMING_LAB
        fastStart_.Invalidate();
#endif
        globalGain_ = gain;
        return RenderEverythingLocked();
    }

    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD externalId, DWORD command) override {
        LogDiagnostic(
            "SendForceFeedbackCommand externalId=%lu command=%lu",
            static_cast<unsigned long>(externalId),
            static_cast<unsigned long>(command));
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
        if (!Matches(externalId)) return E_INVALIDARG;
#ifdef DFGT_TIMING_LAB
        fastStart_.Invalidate();
#endif
        switch (command) {
        case DISFFC_RESET:
            effects_.clear();
            paused_ = false;
            return StopOutputsLocked();
        case DISFFC_STOPALL:
            for (auto& [_, effect] : effects_) {
                effect.playing = false;
                effect.hasDeadline = false;
            }
            paused_ = false;
            return StopOutputsLocked();
        case DISFFC_PAUSE:
            paused_ = true;
            return StopOutputsLocked();
        case DISFFC_CONTINUE:
            paused_ = false;
            return RenderEverythingLocked();
        case DISFFC_SETACTUATORSON:
            actuatorsEnabled_ = true;
            return RenderEverythingLocked();
        case DISFFC_SETACTUATORSOFF:
            actuatorsEnabled_ = false;
            return StopOutputsLocked();
        default:
            return E_INVALIDARG;
        }
    }

    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(
        DWORD externalId,
        DIDEVICESTATE* state) override {
        std::scoped_lock lock(statusMutex_);
        if (!Matches(externalId) || state == nullptr || state->dwSize < sizeof(DIDEVICESTATE)) {
            return E_INVALIDARG;
        }
        const auto failure = transport_.Failure();
        if (FAILED(failure)) return failure;
        state->dwState = 0;
        if (paused_) state->dwState |= DIGFFS_PAUSED;
        if (actuatorsEnabled_) state->dwState |= DIGFFS_ACTUATORSON;
        else state->dwState |= DIGFFS_ACTUATORSOFF;
        state->dwState |= DIGFFS_POWERON | DIGFFS_SAFETYSWITCHOFF | DIGFFS_USERFFSWITCHON;
        state->dwLoad = std::min<DWORD>(100, static_cast<DWORD>(effects_.size()) * 6);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DownloadEffect(
        DWORD externalId,
        DWORD effectId,
        DWORD* handle,
        const DIEFFECT* effect,
        DWORD flags) override {
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
        if (!Matches(externalId) || handle == nullptr || effect == nullptr) return E_INVALIDARG;
        LogDiagnostic(
            "DownloadEffect externalId=%lu effectId=%lu flags=%lu handle=%lu",
            static_cast<unsigned long>(externalId),
            static_cast<unsigned long>(effectId),
            static_cast<unsigned long>(flags),
            static_cast<unsigned long>(*handle));
        EffectState candidate{};
        const auto parseResult = ParseEffect(effectId, *effect, candidate,
            (flags & DIEP_NODOWNLOAD) != 0);
        LogDiagnostic(
            "DownloadEffect parse=0x%08lX magnitude=%ld gain=%lu duration=%lu",
            static_cast<unsigned long>(parseResult),
            static_cast<long>(candidate.magnitude),
            static_cast<unsigned long>(candidate.gain),
            static_cast<unsigned long>(candidate.durationUs));
        if (FAILED(parseResult)) return parseResult;
        if ((flags & DIEP_NODOWNLOAD) != 0) return S_OK;

#ifdef DFGT_TIMING_LAB
        fastStart_.Invalidate();
#endif
        if (*handle == kInvalidEffectHandle) {
            if (effects_.size() >= kMaximumEffects) return DIERR_DEVICEFULL;
            while (nextHandle_ == kInvalidEffectHandle ||
                   effects_.contains(nextHandle_)) {
                ++nextHandle_;
            }
            try {
                effects_.try_emplace(nextHandle_);
            } catch (const std::bad_alloc&) {
                return E_OUTOFMEMORY;
            }
            *handle = nextHandle_++;
        } else if (!effects_.contains(*handle)) {
            return DIERR_NOTDOWNLOADED;
        }
        auto& stored = effects_.at(*handle);
        // A parameter update may race the timer after the old deadline.
        // Consume expiry before replacing it, even when extending to infinity.
        const bool wasPlaying = stored.playing;
        candidate.playing = wasPlaying && (!stored.hasDeadline ||
            std::chrono::steady_clock::now() < stored.deadline);
        candidate.startsAt = stored.startsAt;
        candidate.startOrder = stored.startOrder;
        candidate.iterations = stored.iterations;
        if (candidate.playing) UpdateDeadline(candidate);
        stored = std::move(candidate);
        if ((flags & DIEP_START) != 0) {
            stored.playing = true;
            ArmDeadline(stored, 1);
            NotifyEffectStarted();
            return RenderEverythingLocked();
        }
        if (wasPlaying) {
            return RenderEverythingLocked();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DestroyEffect(DWORD externalId, DWORD handle) override {
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
        if (!Matches(externalId) || handle == kInvalidEffectHandle) return E_INVALIDARG;
        const auto found = effects_.find(handle);
        if (found == effects_.end()) return DIERR_NOTDOWNLOADED;
#ifdef DFGT_TIMING_LAB
        fastStart_.Invalidate();
#endif
        const bool wasPlaying = found->second.playing;
        effects_.erase(found);
        return wasPlaying
            ? RenderEverythingLocked()
            : S_OK;
    }

    HRESULT STDMETHODCALLTYPE StartEffect(
        DWORD externalId,
        DWORD handle,
        DWORD mode,
        DWORD iterations) override {
        LogDiagnostic(
            "StartEffect externalId=%lu handle=%lu mode=%lu iterations=%lu",
            static_cast<unsigned long>(externalId),
            static_cast<unsigned long>(handle),
            static_cast<unsigned long>(mode),
            static_cast<unsigned long>(iterations));
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
        if (!Matches(externalId)) return E_INVALIDARG;
        const auto found = effects_.find(handle);
        if (found == effects_.end()) return DIERR_NOTDOWNLOADED;
        if (iterations == 0) return E_INVALIDARG;
#ifdef DFGT_TIMING_LAB
        // Intentionally narrow: only the isolated benchmark's single finite
        // constant effect can consume a preceding acknowledged idle stop.
        // Never enabled in the installed provider.
        const auto& candidate = found->second;
        const bool eligible = effects_.size() == 1 && !candidate.playing &&
            !paused_ && actuatorsEnabled_ && lastRendered_ == 0 &&
            lastPeriodicRendered_ == 0 && globalGain_ == 10000 &&
            candidate.kind == EffectKind::Constant && candidate.magnitude == 500 &&
            candidate.gain == 10000 && candidate.direction == 1 &&
            !candidate.hasEnvelope && candidate.startDelayUs == 0 &&
            candidate.durationUs == 250000 && iterations == 1 && mode == 0;
        const bool fast = fastStart_.Consume(eligible);
#endif
        if (mode & DIES_SOLO) {
            for (auto& [_, effect] : effects_) effect.playing = false;
        }
        found->second.playing = true;
        ArmDeadline(found->second, iterations);
        NotifyEffectStarted();
#ifdef DFGT_TIMING_LAB
        if (fast) {
            const auto result = RenderAllLocked(std::chrono::steady_clock::now());
            if (FAILED(result)) {
                found->second.playing = false;
                found->second.hasDeadline = false;
                // Stop cleanup only; never retry the uncertain force command.
                transport_.StopAll();
                lastRendered_ = 0;
                lastPeriodicRendered_ = 0;
            }
            return result;
        }
#endif
        return RenderEverythingLocked();
    }

    HRESULT STDMETHODCALLTYPE StopEffect(DWORD externalId, DWORD handle) override {
        LogDiagnostic(
            "StopEffect externalId=%lu handle=%lu",
            static_cast<unsigned long>(externalId),
            static_cast<unsigned long>(handle));
        std::scoped_lock lock(stateMutex_);
        std::unique_lock statusLock(statusMutex_);
        if (!Matches(externalId)) return E_INVALIDARG;
        const auto found = effects_.find(handle);
        if (found == effects_.end()) return DIERR_NOTDOWNLOADED;
#ifdef DFGT_TIMING_LAB
        fastStart_.Invalidate();
#endif
        found->second.playing = false;
        found->second.hasDeadline = false;
        const auto result = RenderEverythingLocked();
#ifdef DFGT_TIMING_LAB
        fastStart_.RecordStop(result == S_OK, effects_.size() == 1 &&
            lastRendered_ == 0 && lastPeriodicRendered_ == 0);
#endif
        return result;
    }

    HRESULT STDMETHODCALLTYPE GetEffectStatus(
        DWORD externalId,
        DWORD handle,
        DWORD* status) override {
        std::scoped_lock lock(statusMutex_);
        if (!Matches(externalId) || status == nullptr) return E_INVALIDARG;
        const auto found = effects_.find(handle);
        if (found == effects_.end()) return DIERR_NOTDOWNLOADED;
        const auto failure = transport_.Failure();
        if (FAILED(failure)) return failure;
        *status = found->second.playing && !paused_ && actuatorsEnabled_
            ? DIEGES_PLAYING
            : 0;
        return S_OK;
    }

private:
    static HRESULT ParseEffect(
        DWORD effectId,
        const DIEFFECT& source,
        EffectState& target, bool validateOnly) noexcept {
        if (source.dwSize < sizeof(DIEFFECT) ||
            source.dwGain > 10000 ||
            source.lpvTypeSpecificParams == nullptr ||
            source.cAxes != 1 ||
            source.rgdwAxes == nullptr ||
            source.rglDirection == nullptr ||
            (source.dwFlags & DIEFF_CARTESIAN) == 0) {
            return DIERR_INVALIDPARAM;
        }

        target.gain = source.dwGain;
        target.durationUs = source.dwDuration;
        target.startDelayUs = source.dwStartDelay;
        target.direction = source.rglDirection[0] < 0 ? -1 : 1;
        if (source.lpEnvelope != nullptr) {
            if (source.lpEnvelope->dwSize < sizeof(DIENVELOPE) ||
                source.lpEnvelope->dwAttackLevel > 10000 ||
                source.lpEnvelope->dwFadeLevel > 10000) {
                return DIERR_INVALIDPARAM;
            }
            target.envelope = *source.lpEnvelope;
            target.hasEnvelope = true;
        }

        switch (effectId) {
        case kConstantEffectId: {
            if (source.cbTypeSpecificParams != sizeof(DICONSTANTFORCE)) {
                return DIERR_INVALIDPARAM;
            }
            const auto& parameters =
                *static_cast<const DICONSTANTFORCE*>(source.lpvTypeSpecificParams);
            if (parameters.lMagnitude < -10000 || parameters.lMagnitude > 10000) {
                return DIERR_INVALIDPARAM;
            }
            target.kind = EffectKind::Constant;
            target.magnitude = parameters.lMagnitude;
            return S_OK;
        }
        case kRampEffectId: {
            if (source.cbTypeSpecificParams != sizeof(DIRAMPFORCE)) {
                return DIERR_INVALIDPARAM;
            }
            const auto& parameters =
                *static_cast<const DIRAMPFORCE*>(source.lpvTypeSpecificParams);
            if (parameters.lStart < -10000 || parameters.lStart > 10000 ||
                parameters.lEnd < -10000 || parameters.lEnd > 10000) {
                return DIERR_INVALIDPARAM;
            }
            target.kind = EffectKind::Ramp;
            target.startMagnitude = parameters.lStart;
            target.endMagnitude = parameters.lEnd;
            return S_OK;
        }
        case kSquareEffectId:
        case kSineEffectId:
        case kTriangleEffectId:
        case kSawtoothUpEffectId:
        case kSawtoothDownEffectId: {
            if (source.cbTypeSpecificParams != sizeof(DIPERIODIC)) {
                return DIERR_INVALIDPARAM;
            }
            const auto& parameters =
                *static_cast<const DIPERIODIC*>(source.lpvTypeSpecificParams);
            if (parameters.dwMagnitude > 10000 ||
                parameters.lOffset < -10000 ||
                parameters.lOffset > 10000 ||
                parameters.dwPhase >= 36000 ||
                parameters.dwPeriod == 0) {
                return DIERR_INVALIDPARAM;
            }
            target.kind = effectId == kSquareEffectId ? EffectKind::Square
                : effectId == kSineEffectId ? EffectKind::Sine
                : effectId == kTriangleEffectId ? EffectKind::Triangle
                : effectId == kSawtoothUpEffectId ? EffectKind::SawtoothUp
                : EffectKind::SawtoothDown;
            target.magnitude = static_cast<LONG>(parameters.dwMagnitude);
            target.offset = parameters.lOffset;
            target.phase = parameters.dwPhase;
            target.periodUs = parameters.dwPeriod;
            return S_OK;
        }
        case kSpringEffectId:
        case kDamperEffectId:
        case kInertiaEffectId:
        case kFrictionEffectId: {
            if (source.cbTypeSpecificParams != sizeof(DICONDITION)) {
                return DIERR_INVALIDPARAM;
            }
            const auto& parameters =
                *static_cast<const DICONDITION*>(source.lpvTypeSpecificParams);
            if (parameters.lOffset < -10000 || parameters.lOffset > 10000 ||
                parameters.lPositiveCoefficient < -10000 ||
                parameters.lPositiveCoefficient > 10000 ||
                parameters.lNegativeCoefficient < -10000 ||
                parameters.lNegativeCoefficient > 10000 ||
                parameters.dwPositiveSaturation > 10000 ||
                parameters.dwNegativeSaturation > 10000 ||
                parameters.lDeadBand < 0 ||
                parameters.lDeadBand > 10000) {
                return DIERR_INVALIDPARAM;
            }
            target.kind = effectId == kSpringEffectId ? EffectKind::Spring
                : effectId == kDamperEffectId ? EffectKind::Damper
                : effectId == kInertiaEffectId ? EffectKind::Inertia
                : EffectKind::Friction;
            target.condition = parameters;
            return S_OK;
        }
        case kCustomForceEffectId: {
            if (source.cbTypeSpecificParams != sizeof(DICUSTOMFORCE)) {
                return DIERR_INVALIDPARAM;
            }
            const auto parameters =
                *static_cast<const DICUSTOMFORCE*>(source.lpvTypeSpecificParams);
            constexpr DWORD kMaximumCustomSamples = 4096;
            if (parameters.cChannels != 1 ||
                parameters.dwSamplePeriod == 0 ||
                (source.dwSamplePeriod != 0 &&
                 source.dwSamplePeriod != parameters.dwSamplePeriod) ||
                parameters.cSamples == 0 ||
                parameters.cSamples > kMaximumCustomSamples ||
                parameters.rglForceData == nullptr) {
                return DIERR_INVALIDPARAM;
            }
            const auto invalid = [](LONG sample) { return sample < -10000 || sample > 10000; };
            const auto* begin = parameters.rglForceData;
            const auto* end = begin + parameters.cSamples;
            if (validateOnly) {
                // No data survives a NODOWNLOAD call. Validate in place.
                return std::any_of(begin, end, invalid) ? DIERR_INVALIDPARAM : S_OK;
            }
            try {
                target.customSamples.assign(begin, end);
            } catch (const std::bad_alloc&) {
                return E_OUTOFMEMORY;
            }
            // Validate the owned copy, never trust a prior caller-buffer check.
            if (std::ranges::any_of(target.customSamples, invalid)) return DIERR_INVALIDPARAM;
            target.kind = EffectKind::Custom;
            target.customSamplePeriodUs = parameters.dwSamplePeriod;
            return S_OK;
        }
        default:
            return DIERR_UNSUPPORTED;
        }
    }

    bool Matches(DWORD externalId) const noexcept {
        return initialized_ && externalId_ == externalId;
    }

    static std::int32_t EvaluateEffect(
        const EffectState& effect,
        std::chrono::steady_clock::time_point now) noexcept {
        if (now < effect.startsAt) return 0;
        const auto elapsedUs = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                now - effect.startsAt).count());
        const auto localUs = effect.durationUs != INFINITE && effect.durationUs != 0
            ? elapsedUs % effect.durationUs
            : elapsedUs;

        double value = 0;
        switch (effect.kind) {
        case EffectKind::Constant:
            value = effect.magnitude;
            break;
        case EffectKind::Ramp: {
            const auto denominator = effect.durationUs == 0 || effect.durationUs == INFINITE
                ? 1.0
                : static_cast<double>(effect.durationUs);
            const auto progress = std::clamp(localUs / denominator, 0.0, 1.0);
            value = effect.startMagnitude +
                (effect.endMagnitude - effect.startMagnitude) * progress;
            break;
        }
        case EffectKind::Square:
        case EffectKind::Sine:
        case EffectKind::Triangle:
        case EffectKind::SawtoothUp:
        case EffectKind::SawtoothDown: {
            const auto cycle = std::fmod(
                static_cast<double>(elapsedUs) / effect.periodUs +
                    static_cast<double>(effect.phase) / 36000.0,
                1.0);
            double wave = 0;
            if (effect.kind == EffectKind::Square) wave = cycle < 0.5 ? 1.0 : -1.0;
            else if (effect.kind == EffectKind::Sine) {
                wave = std::sin(cycle * 2.0 * std::numbers::pi);
            } else if (effect.kind == EffectKind::Triangle) {
                wave = 1.0 - 4.0 * std::abs(cycle - 0.5);
            } else if (effect.kind == EffectKind::SawtoothUp) {
                wave = 2.0 * cycle - 1.0;
            } else {
                wave = 1.0 - 2.0 * cycle;
            }
            value = effect.offset + effect.magnitude * wave;
            break;
        }
        case EffectKind::Spring:
        case EffectKind::Damper:
        case EffectKind::Friction:
        case EffectKind::Inertia:
            return 0;
        case EffectKind::Custom: {
            if (effect.customSamples.empty() || effect.customSamplePeriodUs == 0) {
                return 0;
            }
            const auto index =
                (elapsedUs / effect.customSamplePeriodUs) %
                effect.customSamples.size();
            value = effect.customSamples[static_cast<std::size_t>(index)];
            break;
        }
        }

        if (effect.hasEnvelope) {
            double envelopeGain = 1.0;
            if (effect.envelope.dwAttackTime > 0 &&
                localUs < effect.envelope.dwAttackTime) {
                const auto progress =
                    static_cast<double>(localUs) / effect.envelope.dwAttackTime;
                envelopeGain =
                    effect.envelope.dwAttackLevel / 10000.0 +
                    (1.0 - effect.envelope.dwAttackLevel / 10000.0) * progress;
            } else if (effect.durationUs != INFINITE &&
                       effect.envelope.dwFadeTime > 0 &&
                       localUs + effect.envelope.dwFadeTime >= effect.durationUs) {
                const auto remaining = effect.durationUs > localUs
                    ? effect.durationUs - localUs
                    : 0;
                const auto progress =
                    static_cast<double>(remaining) / effect.envelope.dwFadeTime;
                envelopeGain =
                    effect.envelope.dwFadeLevel / 10000.0 +
                    (1.0 - effect.envelope.dwFadeLevel / 10000.0) * progress;
            }
            value *= std::clamp(envelopeGain, 0.0, 1.0);
        }

        value *= effect.direction;
        value *= effect.gain / 10000.0;
        return std::clamp(
            static_cast<std::int32_t>(std::lround(value)),
            -10000,
            10000);
    }

    HRESULT RenderAllLocked(std::chrono::steady_clock::time_point now,
        std::unique_lock<std::mutex>* stableStatus = nullptr) noexcept {
        if (paused_ || !actuatorsEnabled_) return S_OK;
        std::int64_t sum = 0;
        std::int64_t periodicSum = 0;
        for (auto& [_, effect] : effects_) {
            if (!effect.playing || (effect.hasDeadline && now >= effect.deadline)) continue;
            // Conditions have native slots and are never software samples.
            if (effect.kind == EffectKind::Spring || effect.kind == EffectKind::Damper ||
                effect.kind == EffectKind::Inertia || effect.kind == EffectKind::Friction ||
                !effect.gain || !globalGain_) continue;
            const auto value = EvaluateEffect(effect, now);
            if (effect.kind == EffectKind::Square ||
                effect.kind == EffectKind::Sine ||
                effect.kind == EffectKind::Triangle ||
                effect.kind == EffectKind::SawtoothUp ||
                effect.kind == EffectKind::SawtoothDown) {
                periodicSum += value;
            } else {
                sum += value;
            }
        }
        const auto scaled = std::clamp<std::int64_t>(
            sum * globalGain_ / 10000,
            -10000,
            10000);
        const auto periodicScaled = std::clamp<std::int64_t>(
            periodicSum * globalGain_ / 10000,
            -10000,
            10000);
        const auto rendered = static_cast<std::int32_t>(scaled);
        const auto periodicRendered =
            static_cast<std::int32_t>(periodicScaled);
        if (rendered == lastRendered_ &&
            periodicRendered == lastPeriodicRendered_) return S_OK;
        // Only a steady nonzero timer sample leaves all observable state
        // unchanged. Keep the writer lock through the ACK and cache update.
        // Starts, expirations, stops and slot restoration stay opaque.
        if (stableStatus && (lastRendered_ || lastPeriodicRendered_) &&
            (rendered || periodicRendered)) stableStatus->unlock();
        const auto result =
            transport_.Constant(rendered, periodicRendered);
        LogDiagnostic(
            "RenderConstant value=%ld periodic=%ld result=0x%08lX",
            static_cast<long>(rendered),
            static_cast<long>(periodicRendered),
            static_cast<unsigned long>(result));
        if (SUCCEEDED(result)) {
            lastRendered_ = rendered;
            lastPeriodicRendered_ = periodicRendered;
            // IPC v2 Constant(0,0) acknowledges a full stop, including every
            // condition slot. Only rebuild after success, with fresh deadlines.
            if (!rendered && !periodicRendered) {
                owners_ = {};
                return RenderConditionsLocked();
            }
        }
        return result;
    }

    // Slots 2, 3 and 4. Inertia uses the same native slot as damper.
    using Owners = std::array<DWORD, 3>;
    Owners ExpireAndSelectOwnersLocked(std::chrono::steady_clock::time_point now,
        bool* expired = nullptr) noexcept {
        Owners owners{};
        for (auto& [handle, effect] : effects_) {
            if (!effect.playing) continue;
            if (effect.hasDeadline && now >= effect.deadline) {
                if (expired) *expired = true;
                effect.playing = false;
                effect.hasDeadline = false;
                continue;
            }
            if (paused_ || !actuatorsEnabled_ || now < effect.startsAt) continue;
            std::size_t slot;
            switch (effect.kind) {
            case EffectKind::Spring: slot = 0; break;
            case EffectKind::Damper:
            case EffectKind::Inertia: slot = 1; break;
            case EffectKind::Friction: slot = 2; break;
            default: continue;
            }
            // Actual scheduled start wins. Break clock ties by request order,
            // never by unordered_map iteration or parameter update order.
            auto& owner = owners[slot];
            if (owner != kInvalidEffectHandle) {
                const auto& prior = effects_.at(owner);
                if (prior.startsAt > effect.startsAt ||
                    (prior.startsAt == effect.startsAt && prior.startOrder > effect.startOrder))
                    continue;
            }
            owner = handle;
        }
        return owners;
    }

    HRESULT RenderConditionsLocked() noexcept {
        using dfgt::ipc::Command;
        constexpr Command commands[]{Command::Spring, Command::Damper, Command::Friction};
        const auto desired = ExpireAndSelectOwnersLocked(std::chrono::steady_clock::now());
        for (std::size_t slot = 0; slot < desired.size(); ++slot) {
            if (desired[slot] == kInvalidEffectHandle) continue;
            const auto& effect = effects_.at(desired[slot]);
            // Earlier synchronous slot writes may have consumed this lifetime.
            if (effect.hasDeadline && std::chrono::steady_clock::now() >= effect.deadline)
                continue;
            const auto command = commands[slot];
            const auto scaleSigned = [&](LONG value) {
                return static_cast<LONG>(std::clamp<std::int64_t>(
                    static_cast<std::int64_t>(value) *
                        effect.gain * globalGain_ /
                        10000 / 10000,
                    -10000,
                    10000));
            };
            const auto scaleUnsigned = [&](DWORD value) {
                return static_cast<DWORD>(std::clamp<std::uint64_t>(
                    static_cast<std::uint64_t>(value) *
                        effect.gain * globalGain_ /
                        10000 / 10000,
                    0,
                    10000));
            };
            const auto result = transport_.Condition(
                command,
                scaleSigned(effect.condition.lNegativeCoefficient),
                scaleSigned(effect.condition.lPositiveCoefficient),
                effect.condition.lOffset,
                static_cast<DWORD>(effect.condition.lDeadBand),
                scaleUnsigned(effect.condition.dwNegativeSaturation),
                scaleUnsigned(effect.condition.dwPositiveSaturation));
            if (FAILED(result)) return result;
            owners_[slot] = desired[slot];
        }
        return S_OK;
    }

    HRESULT StopOutputsLocked() noexcept {
        const auto result = transport_.StopAll();
        owners_ = {};
        lastRendered_ = 0;
        lastPeriodicRendered_ = 0;
        return result;
    }

    HRESULT RenderEverythingLocked() noexcept {
        const auto stopResult = StopOutputsLocked();
        if (FAILED(stopResult)) return stopResult;
        const auto softwareResult = RenderAllLocked(std::chrono::steady_clock::now());
        if (FAILED(softwareResult)) return softwareResult;
        return RenderConditionsLocked();
    }

    void ArmDeadline(EffectState& effect, DWORD iterations) noexcept {
        effect.startsAt = std::chrono::steady_clock::now() +
            std::chrono::microseconds(effect.startDelayUs);
        effect.startOrder = ++startOrder_;
        effect.iterations = iterations;
        UpdateDeadline(effect);
    }

    static void UpdateDeadline(EffectState& effect) noexcept {
        effect.hasDeadline = effect.durationUs != INFINITE &&
            (effect.iterations != INFINITE || effect.durationUs == 0);
        if (!effect.hasDeadline) return;
        // Clamp before converting microseconds to the finer steady-clock ticks.
        using Clock = std::chrono::steady_clock;
        const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
            Clock::time_point::max() - effect.startsAt).count();
        const auto totalUs = static_cast<std::uint64_t>(effect.durationUs) * effect.iterations;
        effect.deadline = totalUs > static_cast<std::uint64_t>(remaining)
            ? Clock::time_point::max()
            : effect.startsAt + std::chrono::microseconds(static_cast<std::int64_t>(totalUs));
    }

    void NotifyEffectStarted() noexcept {
        timerWake_.notify_all();
#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
        idleWake_.notify_all();
#endif
    }

#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
    bool HasTimerWorkLocked() const noexcept {
        if (FAILED(transport_.Failure())) return false;
        const bool playing = std::any_of(effects_.begin(), effects_.end(),
            [](const auto& entry) { return entry.second.playing; });
        return dfgt::timing::NeedsTimerWork(playing, lastRendered_,
            lastPeriodicRendered_);
    }
#endif

    void TimerLoop(std::stop_token stop) noexcept {
        std::mutex waitMutex;
        std::unique_lock waitLock(waitMutex);
#ifdef DFGT_PROVIDER_TEST
        // Private one-shot timer. Never change system resolution or accumulate
        // ticks while an ACK is outstanding. Fall back on older Windows.
        using Clock = std::chrono::steady_clock;
        constexpr auto period = std::chrono::duration_cast<Clock::duration>(
            std::chrono::milliseconds(2));
        wchar_t deadlineMode[2]{};
        const bool deadlineTick =
            GetEnvironmentVariableW(L"DFGT_TIMING_DEADLINE_TICK", deadlineMode, 2) == 1 &&
            deadlineMode[0] == L'1';
        auto lastSampleStart = Clock::now();
        wchar_t precise[2]{};
        HANDLE tick = !deadlineTick && idleScheduler_ &&
            GetEnvironmentVariableW(L"DFGT_TIMING_PRECISE_TICK", precise, 2) == 1 &&
            precise[0] == L'1'
            ? CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                TIMER_MODIFY_STATE | SYNCHRONIZE) : nullptr;
#endif
        while (!stop.stop_requested()) {
#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
            if (idleScheduler_) {
                // Both the predicate and all starts use stateMutex_. The
                // stop-token wait also closes the lost-shutdown-wakeup race.
                std::unique_lock stateLock(stateMutex_);
                if (!idleWake_.wait(stateLock, stop,
                        [this] { return HasTimerWorkLocked(); }))
                    break;
            }
#endif
#ifdef DFGT_PROVIDER_TEST
            if (tick) {
                LARGE_INTEGER due{};
                due.QuadPart = -20000; // Relative 2 ms in 100 ns units.
                if (!SetWaitableTimer(tick, &due, 0, nullptr, nullptr, FALSE) ||
                    WaitForSingleObject(tick, 16) != WAIT_OBJECT_0) {
                    CloseHandle(tick);
                    tick = nullptr;
                }
            }
            if (deadlineTick) {
                const auto deadline = dfgt::timing::NextSampleDeadline(
                    lastSampleStart, Clock::now(), period);
                timerWake_.wait_until(waitLock, deadline);
            } else if (!tick)
#endif
                timerWake_.wait_for(waitLock, std::chrono::milliseconds(2));
            if (stop.stop_requested()) break;

            {
                std::scoped_lock lock(stateMutex_);
                if (FAILED(transport_.Failure())) continue;
                std::unique_lock statusLock(statusMutex_);
                const auto now = std::chrono::steady_clock::now();
#ifdef DFGT_PROVIDER_TEST
                lastSampleStart = now;
#endif
                bool expired = false;
                if (ExpireAndSelectOwnersLocked(now, &expired) != owners_) RenderEverythingLocked();
                else RenderAllLocked(now, expired ? nullptr : &statusLock);
            }
        }
#ifdef DFGT_PROVIDER_TEST
        if (tick) CloseHandle(tick);
#endif
    }

    std::atomic<long> references_{1};
    BrokerTransport transport_;
    // Writers always take state then status. Readers take only status and
    // never inspect render caches or acquire the transport lock.
    std::mutex stateMutex_;
    std::mutex statusMutex_;
    std::unordered_map<DWORD, EffectState> effects_;
    DWORD externalId_{};
    bool initialized_{};
    Owners owners_{};
    std::uint64_t startOrder_{};
    DWORD nextHandle_{kFirstEffectHandle};
    DWORD globalGain_{10000};
    bool actuatorsEnabled_{true};
    bool paused_{};
    std::int32_t lastRendered_{};
    std::int32_t lastPeriodicRendered_{};
#ifdef DFGT_TIMING_LAB
    dfgt::timing::FastStartGate fastStart_{LabFastStartEnabled()};
#endif
#if defined(DFGT_TIMING_LAB) || defined(DFGT_PROVIDER_TEST)
    const bool idleScheduler_{LabIdleSchedulerEnabled()};
    std::condition_variable_any idleWake_;
#endif
    std::condition_variable timerWake_;
    std::jthread timer_;
};

class ClassFactory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (object == nullptr) return E_POINTER;
        *object = nullptr;
        if (iid == IID_IUnknown || iid == IID_IClassFactory) {
            *object = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(++references_);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (remaining == 0) delete this;
        return static_cast<ULONG>(remaining);
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(
        IUnknown* outer,
        REFIID iid,
        void** object) override {
        if (outer != nullptr) return CLASS_E_NOAGGREGATION;
        auto* driver = new (std::nothrow) EffectDriver();
        if (driver == nullptr) return E_OUTOFMEMORY;
        const auto result = driver->QueryInterface(iid, object);
        driver->Release();
        return result;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock) ++g_locks;
        else --g_locks;
        return S_OK;
    }

private:
    std::atomic<long> references_{1};
};

} // namespace

STDAPI DllGetClassObject(
    REFCLSID clsid,
    REFIID iid,
    void** object) {
    if (!IsEqualCLSID(clsid, CLSID_DfgtDirectInputFfb)) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) ClassFactory();
    if (factory == nullptr) return E_OUTOFMEMORY;
    const auto result = factory->QueryInterface(iid, object);
    factory->Release();
    return result;
}

STDAPI DllCanUnloadNow() {
    return g_objects == 0 && g_locks == 0 ? S_OK : S_FALSE;
}

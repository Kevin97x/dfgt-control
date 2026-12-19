#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <sddl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "../shared/BrokerProtocol.h"
#include "../shared/DfgtReports.h"
#include "../shared/SteeringRange.h"
#include "../shared/StopSequence.h"
#include "../shared/HidIoSafety.h"
#include "../shared/OverlappedHidOutput.h"
#include "../shared/OverlappedPipe.h"
#include "../shared/TimingSamples.h"
#include "../shared/ConstantReportCache.h"
#include "../shared/NativeModeTransition.h"

namespace {

constexpr DWORD kReadTimeoutMs = 350;
// Experimental no-force transport only; cancellation drain can take longer.
constexpr DWORD kLabOutputTimeoutMs = 100;
constexpr std::int32_t kRangeLockMagnitude = 3000;

bool ValidProfile(const dfgt::ipc::control::Profile& profile) noexcept {
    const auto gain = [](int v) { return v >= 0 && v <= 10000; };
    return profile.id[dfgt::ipc::control::ProfileIdCharacters - 1] == L'\0' &&
        dfgt::reports::SteeringRange::ValidDegrees(profile.rangeDegrees) &&
        profile.boundaryForce >= 0 && profile.boundaryForce <= 5000 &&
        gain(profile.overallGain) && gain(profile.springGain) &&
        gain(profile.damperGain) && gain(profile.frictionGain) && gain(profile.periodicGain);
}

class HidDevice final {
public:
    ~HidDevice() { Close(); }

    void EnableConstantDedup(bool enabled) noexcept {
        deduplicateConstant_ = enabled;
        constantCache_.Invalidate();
    }

    // Set before the IPC endpoints are started; immutable while serving.
    void EnableNoForceOutput(bool enabled) noexcept {
        noForceOutput_ = enabled;
        constantCache_.Invalidate();
    }

    void EnableLabOverlappedOutput(bool enabled) noexcept {
        labOverlappedOutput_ = enabled;
        if (enabled) EnableNoForceOutput(true);
    }

    bool NativeSwitchAllowed() const noexcept { return noForceOutput_; }

    // Only called under the broker device mutex, with no established game
    // session or open HID handle. Native transition output is a separate,
    // strict reference sequence, not a bypass for arbitrary effect reports.
    HRESULT InitializeNative(const wchar_t* path) {
        using namespace dfgt::native_mode;
        if (!NativeSwitchAllowed() || IsOpen()) return E_ACCESSDENIED;
        std::vector<Candidate> candidates;
        if (!Scan(candidates) || candidates.size() != 1 ||
            candidates[0].path != path || candidates[0].pid != 0xC294 ||
            candidates[0].location.empty())
            return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        const auto switched = SwitchReference(candidates[0].path, candidates[0].location);
        if (switched.state != TransitionState::Verified)
            return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
        // Reconfirm the exact verified native path before acquiring it.
        std::vector<Candidate> fresh;
        ReferenceProfile profile{};
        if (!Scan(fresh) || fresh.size() != 1 || fresh[0].pid != 0xC29A ||
            fresh[0].path != switched.nativePath ||
            !SameLocation(fresh[0].location, candidates[0].location) ||
            !ReadProfile(fresh[0], profile) || !IsReferenceNative(profile))
            return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        return Open(switched.nativePath.c_str());
    }

    HRESULT Open(const wchar_t* path) noexcept {
        Close();
        if (path == nullptr || path[0] == L'\0') return E_INVALIDARG;
        handle_ = CreateFileW(
            path,
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            labOverlappedOutput_ ? FILE_FLAG_OVERLAPPED : 0,
            nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());

        HIDD_ATTRIBUTES attributes{};
        attributes.Size = sizeof(attributes);
        if (!HidD_GetAttributes(handle_, &attributes)) {
            const auto result = HRESULT_FROM_WIN32(GetLastError());
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
            return result;
        }
        if (attributes.VendorID != 0x046D || attributes.ProductID != 0xC29A) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
            return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        }
        readEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (readEvent_ == nullptr) {
            const auto result = HRESULT_FROM_WIN32(GetLastError());
            Close();
            return result;
        }
        readHandle_ = CreateFileW(
            path,
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr);
        if (readHandle_ == INVALID_HANDLE_VALUE) {
            const auto result = HRESULT_FROM_WIN32(GetLastError());
            Close();
            return result;
        }
        if (!HidD_GetPreparsedData(readHandle_, &preparsedData_)) {
            const auto result = HRESULT_FROM_WIN32(GetLastError());
            Close();
            return result;
        }
        HIDP_CAPS capabilities{};
        if (HidP_GetCaps(preparsedData_, &capabilities) !=
                HIDP_STATUS_SUCCESS ||
            capabilities.InputReportByteLength == 0 ||
            capabilities.InputReportByteLength > readBuffer_.size() ||
            (labOverlappedOutput_ &&
             capabilities.OutputReportByteLength != dfgt::reports::OutputReport{}.size())) {
            Close();
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        }
        inputReportBytes_ = capabilities.InputReportByteLength;
        const auto readResult = BeginRead();
        if (FAILED(readResult)) {
            Close();
            return readResult;
        }
        return StopAll();
    }

    HRESULT Constant(
        std::int32_t magnitude,
        std::int32_t periodicMagnitude = 0) noexcept {
        const auto bounded = std::clamp(magnitude, -10000, 10000);
        const auto boundedPeriodic =
            std::clamp(periodicMagnitude, -10000, 10000);
        const auto mixed = static_cast<std::int32_t>(
            static_cast<std::int64_t>(bounded) * overallGain_ / 10000 +
            static_cast<std::int64_t>(boundedPeriodic) *
                periodicGain_ * overallGain_ / 10000 / 10000);
        const auto report = steering_.SetBase(mixed);
        if (!report) return S_OK;
        return mixed == 0 ? Send(*report) : SendConstant(*report);
    }

    HRESULT SetRange(std::int32_t degrees) noexcept {
        if (!dfgt::reports::SteeringRange::ValidDegrees(degrees)) return E_INVALIDARG;
        const auto result = Send(dfgt::reports::Range(degrees));
        if (FAILED(result)) return result;
        const auto restore = steering_.SetDegrees(degrees);
        return restore ? Send(*restore) : S_OK;
    }

    HRESULT PollRangeLock(ULONGLONG leaseDeadline) noexcept {
        if (!IsOpen()) return S_OK;
        if (readHandle_ == INVALID_HANDLE_VALUE || !readPending_)
            return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        DWORD bytesRead = 0;
        if (!GetOverlappedResult(
                readHandle_,
                &readOverlapped_,
                &bytesRead,
                FALSE)) {
            const auto error = GetLastError();
            if (error == ERROR_IO_INCOMPLETE) return S_OK;
            readPending_ = false;
            return HRESULT_FROM_WIN32(error);
        }
        readPending_ = false;

        auto result = S_OK;
        if (inputReportBytes_ == 0 ||
            bytesRead == 0 ||
            bytesRead % inputReportBytes_ != 0) {
            result = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        } else {
            for (DWORD offset = 0;
                 offset < bytesRead && SUCCEEDED(result);
                 offset += inputReportBytes_) {
                std::uint32_t x = 0;
                const auto status = HidP_GetUsageValue(
                    HidP_Input,
                    0x01,
                    0,
                    0x30,
                    reinterpret_cast<PULONG>(&x),
                    preparsedData_,
                    reinterpret_cast<PCHAR>(
                        readBuffer_.data() + offset),
                    inputReportBytes_);
                if (status != HIDP_STATUS_SUCCESS) {
                    result = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                    break;
                }
                if (!dfgt::reports::SteeringRange::ValidPosition(x)) {
                    result = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                    break;
                }
                // A previous report in this batch may have blocked in HID.
                // The caller checks expiry again after polling and disconnects.
                if (!leaseDeadline || noForceOutput_ || steering_.Degrees() == 900 ||
                    GetTickCount64() >= leaseDeadline) continue;
                if (const auto report = steering_.Update(x, boundaryForce_))
                    result = Send(*report);
            }
        }
        const auto nextRead = BeginRead();
        return FAILED(result) ? result : nextRead;
    }

    HRESULT StopAll() noexcept {
        if (handle_ == INVALID_HANDLE_VALUE) return S_OK;
        const auto firstFailure = dfgt::safety::SendStopSequence(
            [this](const dfgt::reports::OutputReport& report) noexcept {
                return Send(report);
            });
        steering_.ClearOutput();
        return firstFailure;
    }

    HRESULT Spring(
        std::int32_t negativeCoefficient,
        std::int32_t positiveCoefficient,
        std::int32_t center,
        std::int32_t deadBand,
        std::int32_t negativeSaturation,
        std::int32_t positiveSaturation) noexcept {
        return Send(dfgt::reports::Spring(
            ScaleGain(negativeCoefficient, springGain_),
            ScaleGain(positiveCoefficient, springGain_),
            center,
            deadBand,
            negativeSaturation,
            positiveSaturation));
    }

    HRESULT Damper(
        std::int32_t negativeCoefficient,
        std::int32_t positiveCoefficient,
        std::int32_t negativeSaturation,
        std::int32_t positiveSaturation) noexcept {
        return Send(dfgt::reports::Damper(
            ScaleGain(negativeCoefficient, damperGain_),
            ScaleGain(positiveCoefficient, damperGain_),
            negativeSaturation,
            positiveSaturation));
    }

    HRESULT Friction(
        std::int32_t negativeCoefficient,
        std::int32_t positiveCoefficient,
        std::int32_t negativeSaturation,
        std::int32_t positiveSaturation) noexcept {
        return Send(dfgt::reports::Friction(
            ScaleGain(negativeCoefficient, frictionGain_),
            ScaleGain(positiveCoefficient, frictionGain_),
            negativeSaturation,
            positiveSaturation));
    }

    HRESULT Close() noexcept {
        constantCache_.Invalidate();
        HRESULT result = S_OK;
        if (handle_ != INVALID_HANDLE_VALUE) {
            result = StopAll();
            const auto rangeResult = Send(dfgt::reports::Range(900));
            if (SUCCEEDED(result) && FAILED(rangeResult)) result = rangeResult;
        }
        if (readHandle_ != INVALID_HANDLE_VALUE) {
            // Cancellation is only a request. Keep the event, OVERLAPPED
            // and read buffer alive until the operation has completed.
            if (readPending_) {
                CancelIoEx(readHandle_, &readOverlapped_);
                DWORD transferred = 0;
                if (!GetOverlappedResult(readHandle_, &readOverlapped_,
                                         &transferred, TRUE)) {
                    const auto error = GetLastError();
                    if (error != ERROR_OPERATION_ABORTED && SUCCEEDED(result))
                        result = HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
                }
            }
            CloseHandle(readHandle_);
            readHandle_ = INVALID_HANDLE_VALUE;
        }
        readPending_ = false;
        if (preparsedData_ != nullptr) {
            HidD_FreePreparsedData(preparsedData_);
            preparsedData_ = nullptr;
        }
        if (readEvent_ != nullptr) {
            CloseHandle(readEvent_);
            readEvent_ = nullptr;
        }
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
        steering_ = {};
        return result;
    }

    HRESULT ApplyProfile(
        const dfgt::ipc::control::Profile& profile) noexcept {
        if (handle_ == INVALID_HANDLE_VALUE) {
            return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        }
        const auto rangeResult = SetRange(profile.rangeDegrees);
        if (FAILED(rangeResult)) return rangeResult;
        overallGain_ = profile.overallGain;
        boundaryForce_ = profile.boundaryForce;
        springGain_ = profile.springGain;
        damperGain_ = profile.damperGain;
        frictionGain_ = profile.frictionGain;
        periodicGain_ = profile.periodicGain;
        wcsncpy_s(
            activeProfileId_,
            profile.id,
            _TRUNCATE);
        return S_OK;
    }

    bool RangeForceActive() const noexcept { return steering_.Active(); }

    [[nodiscard]] bool IsOpen() const noexcept {
        return handle_ != INVALID_HANDLE_VALUE;
    }

    [[nodiscard]] dfgt::ipc::control::Status Status() const noexcept {
        dfgt::ipc::control::Status status{};
        status.connected = IsOpen() ? 1u : 0u;
        status.rangeDegrees = steering_.Degrees();
        status.overallGain = overallGain_;
        status.boundaryForce = boundaryForce_;
        wcsncpy_s(
            status.activeProfileId,
            activeProfileId_,
            _TRUNCATE);
        return status;
    }

private:
    static std::int32_t ScaleGain(
        std::int32_t value,
        std::int32_t gain) noexcept {
        const auto bounded = std::clamp(value, -10000, 10000);
        return static_cast<std::int32_t>(
            static_cast<std::int64_t>(bounded) * gain / 10000);
    }
    HRESULT BeginRead() noexcept {
        if (readHandle_ == INVALID_HANDLE_VALUE || readEvent_ == nullptr) {
            return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        }
        ResetEvent(readEvent_);
        readOverlapped_ = {};
        readOverlapped_.hEvent = readEvent_;
        DWORD bytesRead = 0;
        if (ReadFile(
                readHandle_,
                readBuffer_.data(),
                static_cast<DWORD>(readBuffer_.size()),
                &bytesRead,
                &readOverlapped_)) {
            readPending_ = true;
            SetEvent(readEvent_);
            return S_OK;
        }
        const auto error = GetLastError();
        if (error != ERROR_IO_PENDING) return HRESULT_FROM_WIN32(error);
        readPending_ = true;
        return S_OK;
    }

    HRESULT SendConstant(const dfgt::reports::OutputReport& report) noexcept {
        if (deduplicateConstant_ && handle_ != INVALID_HANDLE_VALUE &&
            constantCache_.CanSkip(report, GetTickCount64())) {
            return S_OK;
        }
        const auto result = Send(report);
        if (deduplicateConstant_ && SUCCEEDED(result))
            constantCache_.RecordSuccess(report, GetTickCount64());
        return result;
    }

    HRESULT Send(const std::array<std::uint8_t, 8>& report) noexcept {
        // All actual output attempts invalidate the cached state, including
        // stops, range-lock transitions, conditions and failed transfers.
        constantCache_.Invalidate();
        if (handle_ == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        if (noForceOutput_ && !dfgt::safety::AllowedWithoutForce(report))
            return HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
        // No fallback or automatic retry of an uncertain experimental write.
        if (labOverlappedOutput_)
            return labOutput_.Send(handle_, report, kLabOutputTimeoutMs);
        SetLastError(ERROR_SUCCESS);
        if (HidD_SetOutputReport(
                handle_,
                const_cast<std::uint8_t*>(report.data()),
                static_cast<ULONG>(report.size()))) {
            return S_OK;
        }
        return dfgt::safety::AfterReportFailure(GetLastError(), [&]() noexcept {
            DWORD written = 0;
            const BOOL success = WriteFile(
                handle_, report.data(), static_cast<DWORD>(report.size()),
                &written, nullptr);
            const DWORD error = success ? ERROR_SUCCESS : GetLastError();
            return dfgt::safety::ExactWriteResult(
                success, written, static_cast<DWORD>(report.size()), error);
        });
    }

    dfgt::reports::ConstantReportCache constantCache_;
    bool deduplicateConstant_{false};
    bool noForceOutput_{false};
    bool labOverlappedOutput_{false};
    dfgt::hid::OverlappedOutput labOutput_;
    HANDLE handle_{INVALID_HANDLE_VALUE};
    HANDLE readHandle_{INVALID_HANDLE_VALUE};
    HANDLE readEvent_{nullptr};
    PHIDP_PREPARSED_DATA preparsedData_{nullptr};
    OVERLAPPED readOverlapped_{};
    std::array<std::uint8_t, 64> readBuffer_{};
    DWORD inputReportBytes_{0};
    bool readPending_{false};
    dfgt::reports::SteeringRange steering_;
    std::int32_t overallGain_{10000};
    std::int32_t boundaryForce_{kRangeLockMagnitude};
    std::int32_t springGain_{10000};
    std::int32_t damperGain_{10000};
    std::int32_t frictionGain_{10000};
    std::int32_t periodicGain_{10000};
    wchar_t activeProfileId_[
        dfgt::ipc::control::ProfileIdCharacters]{L'd', L'e', L's', L'k',
                                                  L't', L'o', L'p', L'\0'};
};

using ProcessHandle = std::unique_ptr<void, decltype(&CloseHandle)>;

// Bind only automatically launched brokers to their creator. Hold a real
// process handle so PID reuse after startup cannot extend the lifetime.
ProcessHandle OpenAgentParent() {
    ProcessHandle none(nullptr, CloseHandle);
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return none;
    ProcessHandle entries(snapshot, CloseHandle);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL found = Process32FirstW(snapshot, &entry); found;
         found = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID != GetCurrentProcessId()) continue;
        ProcessHandle parent(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE, entry.th32ParentProcessID), CloseHandle);
        FILETIME created{}, started{}, exitTime{}, kernel{}, user{};
        wchar_t image[MAX_PATH]{}, self[MAX_PATH]{};
        DWORD length = MAX_PATH;
        const DWORD size = GetModuleFileNameW(nullptr, self, MAX_PATH);
        if (!parent || !size || size >= MAX_PATH ||
            !GetProcessTimes(parent.get(), &created, &exitTime, &kernel, &user) ||
            !GetProcessTimes(GetCurrentProcess(), &started, &exitTime, &kernel, &user) ||
            CompareFileTime(&created, &started) > 0 ||
            !QueryFullProcessImageNameW(parent.get(), 0, image, &length)) return none;
        std::wstring sibling(self);
        sibling.erase(sibling.find_last_of(L'\\') + 1);
        sibling += L"DfgtAgent.exe";
        if (_wcsicmp(image, sibling.c_str()) != 0) return none;
        return parent;
    }
    return none;
}

bool OwnerGone(HANDLE owner) noexcept {
    return owner && WaitForSingleObject(owner, 0) != WAIT_TIMEOUT;
}

struct BrokerState final {
    HANDLE owner{}; // Borrowed, immutable while the control thread runs.
    std::mutex mutex;
    HidDevice device;
    bool ffbClientConnected{false};
    // Only the FFB session writes forceActive, under mutex. The control
    // thread reads it under the same lock before changing device gains.
    bool forceActive{};
    bool sessionRevoked{};
    bool controlClientConnected{false};
    bool parked{false};
    bool nativeSwitchAttempted{false};
    std::uint32_t failSafeCount{0};
    HRESULT lastResult{S_OK};
    // Sticky for this broker process, protected by mutex.
    HRESULT faultLatch{S_OK};
};

template<class State>
void LatchFailureLocked(State& state, HRESULT result) noexcept {
    if (FAILED(result) && SUCCEEDED(state.faultLatch))
        state.faultLatch = result;
}

template<class State>
struct CleanupResults {
    HRESULT stop{S_OK};
    HRESULT range{S_OK};
};

template<class State>
CleanupResults<State> CleanupSessionLocked(State& state, HRESULT original = S_OK) noexcept {
    CleanupResults<State> cleanup;
    cleanup.stop = state.device.StopAll();
    state.ffbClientConnected = false;
    state.forceActive = false;
    state.sessionRevoked = false;
    ++state.failSafeCount;
    if (!state.controlClientConnected && state.device.IsOpen())
        cleanup.range = state.device.SetRange(900);
    LatchFailureLocked(state, cleanup.stop);
    LatchFailureLocked(state, cleanup.range);
    state.lastResult = FAILED(cleanup.stop) ? cleanup.stop :
        (FAILED(cleanup.range) ? cleanup.range : original);
    return cleanup;
}

// Maintenance is independent of message arrival. Expired force leases
// disconnect rather than replaying a message that raced with cancellation.
template<class State>
DWORD CheckClientSafety(State& state, bool forceActive,
                        ULONGLONG leaseDeadline) noexcept {
    {
        std::scoped_lock lock(state.mutex);
        if (OwnerGone(state.owner)) return ERROR_OPERATION_ABORTED;
        // Check the lease after obtaining the device lock, before maintenance
        // can issue a range-lock force report.
        if (FAILED(state.faultLatch))
            return forceActive ? ERROR_OPERATION_ABORTED : ERROR_SUCCESS;
        if (state.sessionRevoked) return ERROR_OPERATION_ABORTED;
        if (forceActive && GetTickCount64() >= leaseDeadline)
            return ERROR_TIMEOUT;
        // A connected pipe alone is not an open game session. In particular
        // a Close response must never re-engage boundary force after StopAll.
        // StopAll and Constant(0,0) disarm the lease even while a game
        // remains connected. Continue reading, but never regenerate force.
        const auto result = state.device.PollRangeLock(
            state.ffbClientConnected && forceActive ? leaseDeadline : 0);
        if (FAILED(result)) {
            state.lastResult = result;
            LatchFailureLocked(state, result);
            return ERROR_DEVICE_NOT_CONNECTED;
        }
    }
    if (forceActive && GetTickCount64() >= leaseDeadline)
        return ERROR_TIMEOUT;
    return ERROR_SUCCESS;
}

template<class State>
DWORD ReadMessageWithTimeout(
    dfgt::pipe::Operation& operation, HANDLE pipe,
    dfgt::ipc::Message& message,
    bool forceActive,
    ULONGLONG leaseDeadline,
    State& state) {
    return operation.Transfer(pipe, false, &message,
        static_cast<DWORD>(sizeof(message)),
        [&]() noexcept { return CheckClientSafety(state, forceActive, leaseDeadline); });
}

// A logical condition command can occupy a hardware slot even at zero
// gain. Treat every condition as an activation, matching forceActive.
bool StartsForceLease(const dfgt::ipc::Message& message) noexcept {
    using dfgt::ipc::Command;
    return (message.command == Command::Constant &&
            (message.value != 0 || message.auxiliary != 0)) ||
        message.command == Command::Spring ||
        message.command == Command::Damper ||
        message.command == Command::Friction;
}

template<class State>
HRESULT ProcessMessage(
    const dfgt::ipc::Message& message,
    State& state,
    bool& opened,
    bool suppressForceWrites,
    ULONGLONG leaseDeadline) {
    using dfgt::ipc::Command;
    if (message.magic != dfgt::ipc::Magic ||
        message.version != dfgt::ipc::Version ||
        message.size != sizeof(message)) {
        return E_INVALIDARG;
    }

    // The guard and every device operation share the same lock, including
    // the control endpoint; a concurrent emergency stop cannot be bypassed.
    std::scoped_lock lock(state.mutex);
    if (FAILED(state.faultLatch) &&
        message.command != Command::StopAll && message.command != Command::Close)
        return state.faultLatch;
    if ((OwnerGone(state.owner) || state.sessionRevoked) && message.command != Command::StopAll &&
        message.command != Command::Close) return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
    // The control thread can hold the device lock past the read check.
    // Reject late output before dispatch. Cleanup remains unconditional.
    auto& forceActive = state.forceActive;
    if ((forceActive || StartsForceLease(message)) &&
        message.command != Command::StopAll && message.command != Command::Close &&
        GetTickCount64() >= leaseDeadline) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    switch (message.command) {
    case Command::Open: {
        // A second Open must not clear an already active force lease.
        if (opened) return E_INVALIDARG;
        if (state.parked) return HRESULT_FROM_WIN32(ERROR_NOT_READY);
        if (message.devicePath[dfgt::ipc::DevicePathCharacters - 1] != L'\0') {
            return E_INVALIDARG;
        }
        auto result = S_OK;
        if (!state.device.IsOpen()) {
            result = state.device.Open(message.devicePath);
            // Open can fail during its initial stop, leaving a valid handle.
            if (state.device.IsOpen()) LatchFailureLocked(state, result);
        }
        opened = SUCCEEDED(result);
        state.ffbClientConnected = opened;
        state.lastResult = result;
        forceActive = FAILED(result) && state.device.IsOpen();
        return result;
    }
    case Command::Constant:
        if (!opened) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        forceActive =
            message.value != 0 || message.auxiliary != 0;
        if (suppressForceWrites) return S_OK;
        {
            const auto result = forceActive
                ? state.device.Constant(
                    message.value,
                    message.auxiliary)
                : state.device.StopAll();
            if (FAILED(result)) forceActive = true;
            LatchFailureLocked(state, result);
            state.lastResult = result;
            return result;
        }
    case Command::StopAll:
        {
            const auto result = state.device.StopAll();
            // A failed stop leaves the physical force state uncertain.
            // Keep the lease armed so the watchdog can retry cleanup.
            forceActive = FAILED(result);
            LatchFailureLocked(state, result);
            state.lastResult = result;
            return result;
        }
    case Command::SetRange:
        if (!opened) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        {
            if (!dfgt::reports::SteeringRange::ValidDegrees(message.value)) return E_INVALIDARG;
            const auto result = state.device.SetRange(message.value);
            if (FAILED(result)) {
                LatchFailureLocked(state, result);
                forceActive = true; // output state is uncertain; force cleanup
            }
            state.lastResult = result;
            return result;
        }
    case Command::Spring:
        if (!opened) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        forceActive = true;
        if (suppressForceWrites) return S_OK;
        {
            const auto result = state.device.Spring(
            message.value,
            message.auxiliary,
            message.value3,
            message.value4,
            message.value5,
            message.value6);
            LatchFailureLocked(state, result);
            state.lastResult = result;
            return result;
        }
    case Command::Damper:
        if (!opened) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        forceActive = true;
        if (suppressForceWrites) return S_OK;
        {
            const auto result = state.device.Damper(
            message.value,
            message.auxiliary,
            message.value5,
            message.value6);
            LatchFailureLocked(state, result);
            state.lastResult = result;
            return result;
        }
    case Command::Friction:
        if (!opened) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
        forceActive = true;
        if (suppressForceWrites) return S_OK;
        {
            const auto result = state.device.Friction(
            message.value,
            message.auxiliary,
            message.value5,
            message.value6);
            LatchFailureLocked(state, result);
            state.lastResult = result;
            return result;
        }
    case Command::Heartbeat:
        return opened ? S_OK : HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
    case Command::Close:
        forceActive = false;
        opened = false;
        {
            state.ffbClientConnected = false;
            state.sessionRevoked = false;
            auto result = state.device.StopAll();
            if (!state.controlClientConnected && state.device.IsOpen()) {
                const auto rangeResult = state.device.SetRange(900);
                if (SUCCEEDED(result) && FAILED(rangeResult)) result = rangeResult;
            }
            LatchFailureLocked(state, result);
            state.lastResult = result;
            forceActive = FAILED(result);
            return result;
        }
    default:
        return E_INVALIDARG;
    }
}

template<class State>
DWORD WriteResponse(dfgt::pipe::Operation& operation, HANDLE pipe,
                    std::uint32_t sequence, HRESULT result,
                    State& state, bool forceActive, ULONGLONG leaseDeadline) {
    dfgt::ipc::Response response{};
    response.sequence = sequence;
    response.result = result;
    const auto responseDeadline = GetTickCount64() + kReadTimeoutMs;
    return operation.Transfer(pipe, true, &response,
        static_cast<DWORD>(sizeof(response)), [&]() noexcept -> DWORD {
            const auto safety = CheckClientSafety(state, forceActive, leaseDeadline);
            if (safety != ERROR_SUCCESS) return safety;
            return GetTickCount64() >= responseDeadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
        });
}

SECURITY_ATTRIBUTES MakePipeSecurity(PSECURITY_DESCRIPTOR& descriptor) {
    // Limit ordinary access to the account that launched the broker. Using the
    // broad Interactive Users SID would let another local login inject force.
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        descriptor = nullptr;
        return {};
    }
    DWORD bytes = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
    if (bytes == 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        CloseHandle(token);
        descriptor = nullptr;
        return {};
    }
    std::vector<std::uint8_t> tokenBuffer(bytes);
    if (!GetTokenInformation(
            token,
            TokenUser,
            tokenBuffer.data(),
            bytes,
            &bytes)) {
        CloseHandle(token);
        descriptor = nullptr;
        return {};
    }
    CloseHandle(token);

    const auto* tokenUser =
        reinterpret_cast<const TOKEN_USER*>(tokenBuffer.data());
    LPWSTR userSid = nullptr;
    if (!ConvertSidToStringSidW(tokenUser->User.Sid, &userSid)) {
        descriptor = nullptr;
        return {};
    }
    const std::wstring sddl =
        L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;" +
        std::wstring(userSid) +
        L")";
    LocalFree(userSid);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(),
            SDDL_REVISION_1,
            &descriptor,
            nullptr)) {
        descriptor = nullptr;
        return {};
    }
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.lpSecurityDescriptor = descriptor;
    attributes.bInheritHandle = FALSE;
    return attributes;
}

// Optional bounded timing for the FFB server only. No timing output while
// processing commands. Report on session exit, after normal stop handling.
class SessionTiming final {
public:
    explicit SessionTiming(bool noForce, bool overlapped = false) noexcept
        : noForce_(noForce), overlapped_(overlapped) {
        LARGE_INTEGER frequency{};
        if (QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0)
            frequency_ = frequency.QuadPart;
    }
    bool Valid() const noexcept { return frequency_ > 0; }
    static std::int64_t Now() noexcept {
        LARGE_INTEGER counter{};
        return QueryPerformanceCounter(&counter) ? counter.QuadPart : -1;
    }
    static bool IsMeasuredCommand(dfgt::ipc::Command command) noexcept {
        using dfgt::ipc::Command;
        return command == Command::Constant || command == Command::Spring ||
            command == Command::Damper || command == Command::Friction ||
            command == Command::StopAll;
    }
    void Record(dfgt::ipc::Command command, std::int64_t start,
                std::int64_t processed, std::int64_t acknowledged) noexcept {
        const bool stop = command == dfgt::ipc::Command::StopAll;
        auto& processing = stop ? stopProcessing_ : processing_;
        auto& total = stop ? stopTotal_ : total_;
        // Keep each pair of distributions aligned, even on a clock failure.
        if (start < 0 || processed < start || acknowledged < processed) {
            processing.Add(-1, -1);
            total.Add(-1, -1);
            return;
        }
        processing.Add(start, processed);
        total.Add(start, acknowledged);
    }
    ~SessionTiming() {
        if (!Valid()) return;
        std::wcout << L"{\"event\":\"broker-timing-summary\","
                      L"\"frequencyHz\":" << frequency_
                   << L",\"sampleLimit\":4096"
                   << L",\"forceWritesSuppressed\":" << (noForce_ ? L"true" : L"false");
        std::wcout << L",\"outputTransport\":\""
            << (overlapped_ ? L"overlapped-writefile" : L"synchronous") << L"\"";
        Print(L"processingTicks", processing_.Finish());
        Print(L"throughAckTicks", total_.Finish());
        Print(L"stopProcessingTicks", stopProcessing_.Finish());
        Print(L"stopThroughAckTicks", stopTotal_.Finish());
        std::wcout << L"}\n" << std::flush;
    }
private:
    static void Print(const wchar_t* name, const dfgt::timing::Summary& stats) {
        std::wcout << L",\"" << name << L"\":{\"count\":" << stats.count
                   << L",\"dropped\":" << stats.dropped
                   << L",\"mean\":" << stats.mean
                   << L",\"p50\":" << stats.p50
                   << L",\"p95\":" << stats.p95
                   << L",\"p99\":" << stats.p99
                   << L",\"max\":" << stats.maximum << L"}";
    }
    std::int64_t frequency_{};
    bool noForce_{};
    bool overlapped_{};
    dfgt::timing::Samples<4096> processing_;
    dfgt::timing::Samples<4096> total_;
    dfgt::timing::Samples<4096> stopProcessing_;
    dfgt::timing::Samples<4096> stopTotal_;
};

template<class State>
int RunClient(
    HANDLE pipe,
    State& state,
    bool diagnostics,
    bool suppressForceWrites,
    bool measureTiming,
    bool watchdogTest,
    bool overlappedOutput = false) {
    std::unique_ptr<SessionTiming> timing;
    if (measureTiming) {
        timing.reset(new (std::nothrow) SessionTiming(suppressForceWrites, overlappedOutput));
        if (!timing || !timing->Valid()) {
            timing.reset();
            std::wcerr << L"Timing capture unavailable.\n";
        }
    }
    // The session has one sequential, fully drained transfer at a time.
    dfgt::pipe::Operation operation;
    bool opened = false;
    const auto& forceActive = state.forceActive;
    std::uint64_t messageCount = 0;
    std::uint64_t constantCount = 0;
    std::uint64_t nonzeroConstantCount = 0;
    std::int32_t maximumAbsoluteConstant = 0;
    std::uint64_t stopAllCount = 0;
    std::uint64_t heartbeatCount = 0;
    ULONGLONG leaseDeadline = GetTickCount64() + kReadTimeoutMs;
    for (;;) {
        dfgt::ipc::Message message{};
        const auto readStatus = ReadMessageWithTimeout(
            operation, pipe, message, forceActive, leaseDeadline, state);
        if (readStatus != ERROR_SUCCESS) {
            const auto cleanupStart = GetTickCount64();
            const bool wasActive = forceActive;
            HRESULT result = S_OK;
            HRESULT rangeResult = S_OK;
            {
                std::scoped_lock lock(state.mutex);
                const auto cleanup = CleanupSessionLocked(state);
                result = cleanup.stop;
                rangeResult = cleanup.range;
            }
            std::wcout
                << L"{\"event\":\"client-disconnect-stop-all\",\"reason\":"
                << readStatus << L",\"tickMs\":" << GetTickCount64()
                << L",\"cleanupStartTickMs\":" << cleanupStart
                << L",\"forceWasActive\":" << (wasActive ? L"true" : L"false")
                << L",\"result\":" << result
                << L",\"rangeResult\":" << rangeResult << L"}\n"
                << std::flush;
            return 0;
        }
        const bool capture = timing && SessionTiming::IsMeasuredCommand(message.command);
        const auto started = capture ? SessionTiming::Now() : -1;
        const bool previouslyActive = forceActive;
        const bool activates = StartsForceLease(message);
        // Idle sessions may legitimately wait for hours. Start a fresh
        // activation budget when an actual force request has been read,
        // before waiting for the device lock or entering HID dispatch.
        // An already active session must retain its existing deadline.
        const auto receivedTick = GetTickCount64();
        const auto dispatchDeadline = !previouslyActive && activates
            ? receivedTick + kReadTimeoutMs : leaseDeadline;
        const auto commandStartTick = diagnostics ? receivedTick : 0;
        // The isolated lab pipe cannot accept range changes or condition
        // effects. Its constant requests update lease state, never motor force.
        using dfgt::ipc::Command;
        const bool allowed = !watchdogTest ||
            message.command == Command::Open ||
            message.command == Command::StopAll ||
            message.command == Command::Heartbeat ||
            message.command == Command::Close ||
            (message.command == Command::Constant &&
             message.auxiliary == 0 &&
             (message.value == 0 || message.value == 500));
        const auto result = allowed
            ? ProcessMessage(message, state, opened, suppressForceWrites, dispatchDeadline)
            : E_INVALIDARG;
        const auto commandEndTick = diagnostics ? GetTickCount64() : 0;
        const auto processed = capture ? SessionTiming::Now() : -1;
        // A failed motor/stop operation may have partially reached the device.
        // Do not allow this session to renew the lease or send another effect.
        if (FAILED(result) && (forceActive || message.command == Command::Close ||
                (activates && result == HRESULT_FROM_WIN32(ERROR_TIMEOUT)))) {
            HRESULT stopResult = S_OK;
            HRESULT rangeResult = S_OK;
            {
                std::scoped_lock lock(state.mutex);
                const auto cleanup = CleanupSessionLocked(state, result);
                stopResult = cleanup.stop;
                rangeResult = cleanup.range;
            }
            std::wcout << L"{\"event\":\"command-failure-cleanup\",\"sequence\":"
                << message.sequence << L",\"commandResult\":" << result
                << L",\"stopResult\":" << stopResult
                << L",\"rangeResult\":" << rangeResult << L"}\n" << std::flush;
            // Deliver the original failure if possible, with a bounded pipe
            // write and no further HID maintenance before disconnecting.
            dfgt::ipc::Response response{};
            response.sequence = message.sequence;
            response.result = result;
            const auto deadline = GetTickCount64() + kReadTimeoutMs;
            const auto writeStatus = operation.Transfer(pipe, true, &response,
                static_cast<DWORD>(sizeof(response)), [&]() noexcept -> DWORD {
                    return GetTickCount64() >= deadline ? ERROR_TIMEOUT : ERROR_SUCCESS;
                });
            if (diagnostics)
                std::wcout << L"{\"event\":\"failure-response-status\",\"win32\":"
                    << writeStatus << L"}\n" << std::flush;
            return 0;
        }
        // A slow HID operation must not silently renew an expired lease
        // or grant a late first activation a full new lease. This cannot
        // interrupt a synchronous HID call; cleanup starts on its return.
        if ((previouslyActive || (activates && forceActive)) &&
                GetTickCount64() >= dispatchDeadline) {
            std::scoped_lock lock(state.mutex);
            CleanupSessionLocked(state, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            std::wcout << L"{\"event\":\"dispatch-deadline-expired\",\"sequence\":"
                << message.sequence << L",\"firstActivation\":"
                << (!previouslyActive && activates ? L"true" : L"false")
                << L"}\n" << std::flush;
            return 0;
        }
        if (diagnostics &&
            message.command != dfgt::ipc::Command::Heartbeat) {
            std::wcout
                << L"{\"event\":\"command\",\"sequence\":"
                << message.sequence
                << L",\"command\":"
                << static_cast<std::uint32_t>(message.command)
                << L",\"value\":" << message.value
                << L",\"auxiliary\":" << message.auxiliary
                << L",\"result\":" << result
                << L",\"startTickMs\":" << commandStartTick
                << L",\"endTickMs\":" << commandEndTick
                << L"}\n"
                << std::flush;
        }
        ++messageCount;
        if (message.command == dfgt::ipc::Command::Constant) {
            ++constantCount;
            if (message.value != 0) ++nonzeroConstantCount;
            maximumAbsoluteConstant = std::max(
                maximumAbsoluteConstant,
                static_cast<std::int32_t>(std::abs(
                    static_cast<std::int64_t>(message.value))));
        } else if (message.command == dfgt::ipc::Command::StopAll) {
            ++stopAllCount;
        } else if (message.command == dfgt::ipc::Command::Heartbeat) {
            ++heartbeatCount;
        }
        if (SUCCEEDED(result) && forceActive &&
            (message.command == dfgt::ipc::Command::Constant ||
             message.command == dfgt::ipc::Command::Spring ||
             message.command == dfgt::ipc::Command::Damper ||
             message.command == dfgt::ipc::Command::Friction ||
             message.command == dfgt::ipc::Command::Heartbeat)) {
            leaseDeadline = GetTickCount64() + kReadTimeoutMs;
        } else if (!forceActive) {
            leaseDeadline = GetTickCount64() + kReadTimeoutMs;
        }
        const auto writeStatus = WriteResponse(
            operation, pipe, message.sequence, result, state, forceActive, leaseDeadline);
        if (diagnostics) {
            std::wcout << L"{\"event\":\"response-status\",\"sequence\":"
                << message.sequence << L",\"win32\":" << writeStatus
                << L",\"tickMs\":" << GetTickCount64()
                << L"}\n" << std::flush;
        }
        if (writeStatus != ERROR_SUCCESS) {
            std::scoped_lock lock(state.mutex);
            std::wcout << L"{\"event\":\"response-failure\",\"sequence\":"
                << message.sequence << L",\"win32\":" << writeStatus
                << L",\"lastDeviceResult\":" << state.lastResult
                << L"}\n" << std::flush;
            CleanupSessionLocked(state);
            if (diagnostics) {
                std::wcout << L"{\"event\":\"response-failure-cleanup\",\"stopResult\":"
                    << state.lastResult << L"}\n" << std::flush;
            }
            return 0;
        }
        if (capture && SUCCEEDED(result))
            timing->Record(message.command, started, processed, SessionTiming::Now());
        if (message.command == dfgt::ipc::Command::Close) {
            if (diagnostics || measureTiming) {
                std::wcout
                    << L"{\"event\":\"client-summary\",\"messages\":"
                    << messageCount
                    << L",\"constants\":" << constantCount
                    << L",\"nonzeroConstants\":" << nonzeroConstantCount
                    << L",\"maximumAbsoluteConstant\":"
                    << maximumAbsoluteConstant
                    << L",\"stopAll\":" << stopAllCount
                    << L",\"heartbeats\":" << heartbeatCount
                    << L"}\n"
                    << std::flush;
            }
            return 0;
        }
    }
}

template<class State>
dfgt::ipc::control::Status SnapshotStatus(State& state) {
    std::scoped_lock lock(state.mutex);
    auto status = state.device.Status();
    status.ffbClientConnected =
        state.ffbClientConnected ? 1u : 0u;
    status.controlClientConnected =
        state.controlClientConnected ? 1u : 0u;
    status.failSafeCount = state.failSafeCount;
    status.lastResult = FAILED(state.faultLatch) ? state.faultLatch : state.lastResult;
    if (FAILED(status.lastResult)) {
        status.state = dfgt::ipc::control::DeviceState::Faulted;
    } else if (!status.connected) {
        status.state = dfgt::ipc::control::DeviceState::Disconnected;
    } else if (state.ffbClientConnected) {
        status.state = dfgt::ipc::control::DeviceState::GameActive;
    } else if (status.activeProfileId[0] != L'\0') {
        status.state = dfgt::ipc::control::DeviceState::ProfileActive;
    } else {
        status.state = dfgt::ipc::control::DeviceState::Ready;
    }
    return status;
}

template<class State>
HRESULT ProcessControlRequest(
    const dfgt::ipc::control::Request& request,
    State& state) {
    using dfgt::ipc::control::Command;
    if (request.magic != dfgt::ipc::control::Magic ||
        request.version != dfgt::ipc::control::Version ||
        request.size != sizeof(request)) {
        return E_INVALIDARG;
    }

    std::scoped_lock lock(state.mutex);
    HRESULT result = S_OK;
    if (OwnerGone(state.owner) && request.command != Command::EmergencyStop)
        return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
    if (FAILED(state.faultLatch) &&
        request.command != Command::Ping && request.command != Command::GetStatus &&
        request.command != Command::EmergencyStop)
        return state.faultLatch;
    switch (request.command) {
    case Command::Ping:
        break;
    case Command::GetStatus:
        // An open HANDLE can outlive USB removal. While no game owns the
        // device, drain/check input on the existing control poll, without
        // generating range-lock force. The FFB loop owns active maintenance.
        if (SUCCEEDED(state.faultLatch) && state.device.IsOpen() &&
            !state.ffbClientConnected) {
            const auto health = state.device.PollRangeLock(0);
            if (FAILED(health)) {
                LatchFailureLocked(state, health);
                LatchFailureLocked(state, state.device.StopAll());
                ++state.failSafeCount;
                // The status query itself succeeded; SnapshotStatus exposes
                // the sticky fault. Never re-open a stale handle automatically.
            }
        }
        break;
    case Command::AttachDevice:
        if (request.devicePath[
                dfgt::ipc::DevicePathCharacters - 1] != L'\0' ||
                request.devicePath[0] == L'\0') {
            result = E_INVALIDARG;
        } else if (!state.device.IsOpen()) {
            result = state.device.Open(request.devicePath);
            if (FAILED(result) && state.device.IsOpen()) {
                LatchFailureLocked(state, result);
                LatchFailureLocked(state, state.device.StopAll());
            }
            if (SUCCEEDED(result)) state.parked = false;
        }
        break;
    case Command::InitializeNative:
        if (!state.device.NativeSwitchAllowed())
            return E_ACCESSDENIED;
        if (state.ffbClientConnected || state.device.IsOpen())
            return HRESULT_FROM_WIN32(ERROR_BUSY);
        if (state.nativeSwitchAttempted)
            return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
        if (request.devicePath[0] == L'\0' ||
            request.devicePath[dfgt::ipc::DevicePathCharacters - 1] != L'\0')
            return E_INVALIDARG;
        state.nativeSwitchAttempted = true;
        result = state.device.InitializeNative(request.devicePath);
        if (FAILED(result)) {
            LatchFailureLocked(state, result);
            if (state.device.IsOpen()) LatchFailureLocked(state, state.device.StopAll());
        } else {
            state.parked = false;
        }
        break;
    case Command::ParkWheel:
        // Refuse rather than interfere with a game. On success no game may
        // re-open the wheel until an explicit control attachment succeeds.
        if (state.ffbClientConnected)
            return HRESULT_FROM_WIN32(ERROR_BUSY);
        state.parked = true;
        result = state.device.Close();
        LatchFailureLocked(state, result);
        break;
    case Command::ApplyProfile:
        if (state.parked) return HRESULT_FROM_WIN32(ERROR_NOT_READY);
        if (!ValidProfile(request.profile)) return E_INVALIDARG;
        // Never acknowledge new gains while earlier reports remain in use.
        // Busy is a pre-write refusal. Do not retry an uncertain HID failure.
        if (state.forceActive || state.sessionRevoked || state.device.RangeForceActive())
            return HRESULT_FROM_WIN32(ERROR_BUSY);
        result = state.device.ApplyProfile(request.profile);
        // Even ERROR_INVALID_PARAMETER is an output failure after validation.
        if (FAILED(result) && state.device.IsOpen()) {
            LatchFailureLocked(state, result);
            LatchFailureLocked(state, state.device.StopAll());
        }
        break;
    case Command::EmergencyStop:
        result = state.device.StopAll();
        LatchFailureLocked(state, FAILED(result) ? result :
            HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED));
        ++state.failSafeCount;
        break;
    case Command::DetachDevice:
        // A successful stop invalidates the client's cached slot ownership.
        // Require a fresh session before accepting further force commands.
        if (state.ffbClientConnected) state.sessionRevoked = true;
        result = state.device.StopAll();
        LatchFailureLocked(state, result);
        if (SUCCEEDED(result) && state.device.IsOpen()) {
            result = state.device.SetRange(900);
            LatchFailureLocked(state, result);
        }
        if (SUCCEEDED(result) && !state.ffbClientConnected) {
            result = state.device.Close();
            LatchFailureLocked(state, result);
        }
        break;
    default:
        result = E_INVALIDARG;
        break;
    }
    state.lastResult = result;
    return result;
}

template<class State>
void RunControlServer(
    State& state,
    SECURITY_ATTRIBUTES security,
    bool diagnostics,
    std::stop_token stop,
    const wchar_t* name = dfgt::ipc::ControlPipeName) {
    const auto shutdown = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!shutdown) {
        std::wcerr << L"Control shutdown event failed: " << GetLastError() << L"\n";
        return;
    }
    const auto stopping = [&]() noexcept -> DWORD {
        return stop.stop_requested() ? ERROR_OPERATION_ABORTED : ERROR_SUCCESS;
    };
    // Destroy the callback before its event, even during concurrent stop.
    const std::unique_ptr<void, decltype(&CloseHandle)> event(shutdown, CloseHandle);
    std::stop_callback wake(stop, [shutdown]() noexcept { SetEvent(shutdown); });
    while (!stop.stop_requested()) {
        const auto pipe = CreateNamedPipeW(
            name,
            PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT |
                PIPE_REJECT_REMOTE_CLIENTS,
            1,
            4096,
            4096,
            0,
            &security);
        if (pipe == INVALID_HANDLE_VALUE) {
            std::wcerr
                << L"CreateNamedPipeW(control) failed: "
                << GetLastError() << L"\n";
            return;
        }

        dfgt::pipe::Operation operation;
        const auto error = operation.Connect(pipe, shutdown);
        if (error != ERROR_SUCCESS || stop.stop_requested()) {
            CloseHandle(pipe);
            if (stop.stop_requested()) return;
            if (error == ERROR_NO_DATA || error == ERROR_BROKEN_PIPE) continue;
            std::wcerr << L"Control connection failed: " << error << L"\n";
            return;
        }
        {
            std::scoped_lock lock(state.mutex);
            state.controlClientConnected = true;
        }

        for (;;) {
            dfgt::ipc::control::Request request{};
            if (operation.Transfer(pipe, false, &request, sizeof(request),
                    stopping, INFINITE, shutdown) != ERROR_SUCCESS) {
                break;
            }
            const auto result = ProcessControlRequest(request, state);
            dfgt::ipc::control::Response response{};
            response.sequence = request.sequence;
            response.result = result;
            response.status = SnapshotStatus(state);
            if (operation.Transfer(pipe, true, &response, sizeof(response),
                    stopping, 1000, shutdown) != ERROR_SUCCESS) {
                break;
            }
            if (diagnostics) {
                std::wcout
                    << L"{\"event\":\"control-command\","
                       L"\"sequence\":" << request.sequence
                    << L",\"command\":"
                    << static_cast<std::uint32_t>(request.command)
                    << L",\"result\":" << result
                    << L",\"deviceState\":" << static_cast<std::uint32_t>(response.status.state)
                    << L",\"lastResult\":" << response.status.lastResult
                    << L",\"connected\":" << response.status.connected
                    << L"}\n" << std::flush;
            }
        }

        {
            std::scoped_lock lock(state.mutex);
            state.controlClientConnected = false;
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool agentOwned = argc == 2 && wcscmp(argv[1], L"--agent-owned") == 0;
    const bool timingOverlapped =
        argc == 2 && wcscmp(argv[1], L"--timing-no-force-overlapped") == 0;
    const bool watchdogOverlapped =
        argc == 2 && wcscmp(argv[1], L"--diagnostics-watchdog-overlapped") == 0;
    const bool labOverlappedOutput = watchdogOverlapped || timingOverlapped;
    const bool watchdogTest = watchdogOverlapped ||
        (argc == 2 && wcscmp(argv[1], L"--diagnostics-watchdog-test") == 0);
    const bool diagnostics = watchdogTest ||
        (argc == 2 &&
        (wcscmp(argv[1], L"--diagnostics") == 0 ||
         wcscmp(argv[1], L"--diagnostics-no-force") == 0));
    const bool timingLab = timingOverlapped ||
        (argc == 2 && wcscmp(argv[1], L"--timing-no-force") == 0);
    const bool suppressForceWrites = watchdogTest || timingLab ||
        (argc == 2 && wcscmp(argv[1], L"--diagnostics-no-force") == 0);
    const bool measureTiming = timingLab ||
        (argc == 2 && wcscmp(argv[1], L"--timing") == 0);
    const bool deduplicateConstant =
        argc == 2 && wcscmp(argv[1], L"--experimental-constant-dedup") == 0;
    if (argc > 2 || (argc == 2 && !agentOwned && !diagnostics && !measureTiming && !deduplicateConstant)) {
        std::wcerr
            << L"usage: DfgtFfbBroker "
               L"[--agent-owned|--diagnostics|--diagnostics-no-force|--timing|--timing-no-force|"
               L"--timing-no-force-overlapped|"
               L"--experimental-constant-dedup|--diagnostics-watchdog-test|"
               L"--diagnostics-watchdog-overlapped]\n";
        return 2;
    }
    auto owner = agentOwned ? OpenAgentParent() : ProcessHandle(nullptr, CloseHandle);
    if (agentOwned && (!owner || OwnerGone(owner.get()))) return 12;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    auto security = MakePipeSecurity(descriptor);
    if (descriptor == nullptr) {
        std::wcerr << L"Could not create the broker pipe security descriptor: "
                   << GetLastError() << L"\n";
        return 10;
    }

    BrokerState state;
    state.owner = owner.get();
    state.device.EnableConstantDedup(deduplicateConstant);
    state.device.EnableNoForceOutput(suppressForceWrites);
    state.device.EnableLabOverlappedOutput(labOverlappedOutput);
    if (labOverlappedOutput)
        std::wcout << L"{\"event\":\"lab-output-transport\",\"transport\":"
                      L"\"overlapped-writefile\",\"cancelAfterMs\":"
                   << kLabOutputTimeoutMs << L",\"noForce\":true}\n" << std::flush;
    std::jthread controlThread;
    if (!watchdogTest && !timingLab) {
        controlThread = std::jthread(
            [&state, security, diagnostics](std::stop_token stop) {
                RunControlServer(state, security, diagnostics, stop);
            });
    }
    int result = 0;
    while (!OwnerGone(state.owner)) {
        const auto pipe = CreateNamedPipeW(
            timingLab ? dfgt::ipc::TimingTestPipeName :
                (watchdogTest ? dfgt::ipc::WatchdogTestPipeName : dfgt::ipc::PipeName),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1,
            4096,
            4096,
            0,
            &security);
        if (pipe == INVALID_HANDLE_VALUE) {
            std::wcerr << L"CreateNamedPipeW failed: " << GetLastError() << L"\n";
            result = 11;
            break;
        }

        if (timingLab)
            std::wcout << L"{\"event\":\"timing-lab-ready\",\"forceWritesSuppressed\":true,"
                          L"\"controlEndpoint\":false}\n" << std::flush;
        dfgt::pipe::Operation connection;
        const auto connectResult = connection.Connect(pipe, state.owner);
        if (diagnostics) {
            std::wcout << L"{\"event\":\"session-connect\",\"win32\":"
                << connectResult << L"}\n" << std::flush;
        }
        if (connectResult == ERROR_SUCCESS && !OwnerGone(state.owner)) {
            RunClient(
                pipe,
                state,
                diagnostics,
                suppressForceWrites,
                measureTiming,
                watchdogTest || timingLab,
                labOverlappedOutput);
        }
        const BOOL disconnected = DisconnectNamedPipe(pipe);
        const DWORD disconnectError = disconnected ? ERROR_SUCCESS : GetLastError();
        CloseHandle(pipe);
        if (diagnostics) {
            std::wcout << L"{\"event\":\"session-disconnect\",\"win32\":"
                << disconnectError << L"}\n" << std::flush;
        }
    }
    if (controlThread.joinable()) {
        controlThread.request_stop();
        controlThread.join();
    }
    LocalFree(descriptor);
    if (FAILED(state.device.Close()) || FAILED(state.faultLatch)) return 13;
    return result;
}

#pragma once

#include <windows.h>
#include "HidIoSafety.h"

namespace dfgt::hid {

// Optional per-attempt evidence for the isolated transport tests.
struct OutputAttempt final {
    bool cancellationRequested{};
    DWORD completionError{ERROR_SUCCESS};
};

// Lab transport only. One reusable event, one outstanding write and no
// fallback/replay. The deadline bounds the wait before cancellation is
// requested, NOT the driver's completion or physical motor response.
class OverlappedOutput final {
public:
    OverlappedOutput() noexcept = default;
    ~OverlappedOutput() { if (event_) CloseHandle(event_); }
    OverlappedOutput(const OverlappedOutput&) = delete;
    OverlappedOutput& operator=(const OverlappedOutput&) = delete;

    HRESULT Send(HANDLE device, const dfgt::reports::OutputReport& report,
                 DWORD timeoutMs, OutputAttempt* attempt = nullptr) noexcept {
        if (attempt) *attempt = {};
        if (device == INVALID_HANDLE_VALUE || !device || !timeoutMs ||
            timeoutMs == INFINITE) return E_INVALIDARG;
        if (!event_) {
            event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!event_) return Failure(GetLastError());
        }
        if (!ResetEvent(event_)) return Failure(GetLastError());

        OVERLAPPED operation{};
        operation.hEvent = event_;
        auto buffer = report;
        DWORD bytes = 0;
        const auto start = GetTickCount64();
        const BOOL immediate = WriteFile(device, buffer.data(),
            static_cast<DWORD>(buffer.size()), &bytes, &operation);
        if (immediate) {
            if (GetTickCount64() - start >= timeoutMs)
                return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            return dfgt::safety::ExactWriteResult(TRUE, bytes,
                static_cast<DWORD>(buffer.size()), ERROR_SUCCESS);
        }
        const DWORD submitted = GetLastError();
        if (submitted != ERROR_IO_PENDING) return Failure(submitted);

        const auto elapsed = GetTickCount64() - start;
        const DWORD remaining = elapsed >= timeoutMs ? 0u :
            timeoutMs - static_cast<DWORD>(elapsed);
        const DWORD wait = WaitForSingleObject(event_, remaining);
        if (wait == WAIT_OBJECT_0) {
            if (!GetOverlappedResult(device, &operation, &bytes, FALSE))
                return Failure(GetLastError());
            if (GetTickCount64() - start >= timeoutMs)
                return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            return dfgt::safety::ExactWriteResult(TRUE, bytes,
                static_cast<DWORD>(buffer.size()), ERROR_SUCCESS);
        }

        const DWORD reason = wait == WAIT_TIMEOUT ? ERROR_TIMEOUT :
            (wait == WAIT_FAILED ? GetLastError() : ERROR_GEN_FAILURE);
        // Even when cancellation loses a race, retain the original failure.
        // Do not release the stack buffer/OVERLAPPED until completion drains.
        if (attempt) attempt->cancellationRequested = true;
        CancelIoEx(device, &operation);
        const BOOL completed = GetOverlappedResult(device, &operation, &bytes, TRUE);
        const DWORD completionError = completed ? ERROR_SUCCESS : GetLastError();
        if (attempt) attempt->completionError = completionError;
        return Failure(reason);
    }

private:
    static HRESULT Failure(DWORD error) noexcept {
        return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
    }

    HANDLE event_{};
};

} // namespace dfgt::hid

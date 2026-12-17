#pragma once
#include <windows.h>
#include <cstdint>

namespace dfgt::pipe {

// All operations own their event and OVERLAPPED until completion, including
// cancellation. One operation per object, used by a single server thread.
class Operation final {
public:
    Operation() noexcept : event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        if (!event_) error_ = GetLastError();
        operation_.hEvent = event_;
    }
    ~Operation() {
        if (event_) CloseHandle(event_);
    }
    Operation(const Operation&) = delete;
    Operation& operator=(const Operation&) = delete;

    DWORD Connect(HANDLE pipe) noexcept {
        if (!event_) return error_;
        if (ConnectNamedPipe(pipe, &operation_)) return ERROR_SUCCESS;
        const DWORD error = GetLastError();
        if (error == ERROR_PIPE_CONNECTED) return ERROR_SUCCESS;
        if (error != ERROR_IO_PENDING) return error;
        DWORD bytes = 0;
        return GetOverlappedResult(pipe, &operation_, &bytes, TRUE)
            ? ERROR_SUCCESS : GetLastError();
    }

    // check() returns ERROR_SUCCESS to continue or a Win32 error to abort.
    // Called before submission, periodically while pending, and after success.
    // An abort can race with completion: caller MUST disconnect, not retry a
    // possibly consumed message. No buffer is released before cancellation drains.
    template<class Check>
    DWORD Transfer(HANDLE pipe, bool write, void* buffer, DWORD size,
                   Check check, DWORD checkIntervalMs = 5) noexcept {
        if (!event_) return error_;
        if (checkIntervalMs == 0 || checkIntervalMs == INFINITE)
            return ERROR_INVALID_PARAMETER;
        // Sequential transfers may share this event. Completion or the
        // cancellation drain below always precedes reuse. Never reuse the
        // session after a transfer error.
        if (!ResetEvent(event_)) return GetLastError();
        operation_ = {};
        operation_.hEvent = event_;
        DWORD status = check();
        if (status != ERROR_SUCCESS) return status;
        DWORD bytes = 0;
        const BOOL immediate = write
            ? WriteFile(pipe, buffer, size, &bytes, &operation_)
            : ReadFile(pipe, buffer, size, &bytes, &operation_);
        if (!immediate) {
            const DWORD error = GetLastError();
            if (error != ERROR_IO_PENDING) return error;
            for (;;) {
                const DWORD wait = WaitForSingleObject(event_, checkIntervalMs);
                if (wait == WAIT_OBJECT_0) {
                    if (!GetOverlappedResult(pipe, &operation_, &bytes, FALSE))
                        return GetLastError();
                    break;
                }
                status = wait == WAIT_TIMEOUT ? check()
                    : (wait == WAIT_FAILED ? GetLastError() : ERROR_GEN_FAILURE);
                if (status != ERROR_SUCCESS) {
                    CancelIoEx(pipe, &operation_);
                    GetOverlappedResult(pipe, &operation_, &bytes, TRUE);
                    return status;
                }
            }
        }
        if (bytes != size) return ERROR_INVALID_DATA;
        return check();
    }

private:
    HANDLE event_{};
    OVERLAPPED operation_{};
    DWORD error_{ERROR_NOT_ENOUGH_MEMORY};
};

} // namespace dfgt::pipe

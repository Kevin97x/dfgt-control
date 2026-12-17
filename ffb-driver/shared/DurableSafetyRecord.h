#pragma once

#include <windows.h>
#include <array>
#include <cstddef>

namespace dfgt::safety {

// Prototype only. The caller must supply a trusted, explicitly provisioned
// path. No production broker or installer currently uses this class.
// A clean marker may be consumed exactly once; there is deliberately no reset.
class DurableSafetyRecord final {
public:
    using Record = std::array<unsigned char, 8>;
    inline static constexpr Record Clean{{'D','F','G','T',1,0x43,0,0}};
    inline static constexpr Record Armed{{'D','F','G','T',1,0x41,0,0}};

    DurableSafetyRecord() noexcept = default;
    ~DurableSafetyRecord() {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    }
    DurableSafetyRecord(const DurableSafetyRecord&) = delete;
    DurableSafetyRecord& operator=(const DurableSafetyRecord&) = delete;

    // Success means the exclusive handle remains owned and the armed marker
    // has been written and flushed. Failure must never permit motor output.
    HRESULT AcquireAndArm(const wchar_t* path) noexcept {
        if (handle_ != INVALID_HANDLE_VALUE)
            return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        if (!path || !*path) return E_INVALIDARG;
        const HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH,
            nullptr);
        if (file == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());

        const HRESULT result = CheckAndArm(file);
        if (FAILED(result)) {
            CloseHandle(file);
            return result;
        }
        handle_ = file;
        return S_OK;
    }

private:
    static HRESULT CheckAndArm(HANDLE file) noexcept {
        if (GetFileType(file) != FILE_TYPE_DISK)
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file, &info))
            return HRESULT_FROM_WIN32(GetLastError());
        if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            info.nNumberOfLinks != 1 || info.nFileSizeHigh != 0 ||
            info.nFileSizeLow != static_cast<DWORD>(Clean.size()))
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

        Record current{};
        DWORD bytes = 0;
        if (!ReadFile(file, current.data(), static_cast<DWORD>(current.size()),
                      &bytes, nullptr))
            return HRESULT_FROM_WIN32(GetLastError());
        if (bytes != current.size())
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        if (current == Armed)
            return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
        if (current != Clean)
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

        LARGE_INTEGER zero{};
        if (!SetFilePointerEx(file, zero, nullptr, FILE_BEGIN))
            return HRESULT_FROM_WIN32(GetLastError());
        if (!WriteFile(file, Armed.data(), static_cast<DWORD>(Armed.size()),
                       &bytes, nullptr))
            return HRESULT_FROM_WIN32(GetLastError());
        if (bytes != Armed.size()) return HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
        if (!FlushFileBuffers(file)) return HRESULT_FROM_WIN32(GetLastError());
        return S_OK;
    }

    HANDLE handle_{INVALID_HANDLE_VALUE};
};

} // namespace dfgt::safety

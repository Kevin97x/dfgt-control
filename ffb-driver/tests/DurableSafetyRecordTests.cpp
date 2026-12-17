#include <windows.h>
#include <cwchar>
#include <iostream>
#include <string>
#include "../shared/DurableSafetyRecord.h"

namespace {
using dfgt::safety::DurableSafetyRecord;

class Fixture final {
public:
    Fixture() {
        wchar_t dir[MAX_PATH]{};
        const auto length = GetTempPathW(MAX_PATH, dir);
        if (length && length < MAX_PATH &&
            GetTempFileNameW(dir, L"dsg", 0, path_))
            valid_ = true;
    }
    ~Fixture() {
        if (valid_) {
            SetFileAttributesW(path_, FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(path_);
        }
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    bool Valid() const noexcept { return valid_; }
    const wchar_t* Path() const noexcept { return path_; }

    bool Write(const void* data, DWORD size) const noexcept {
        const auto file = CreateFileW(path_, GENERIC_WRITE, 0, nullptr,
            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD bytes = 0;
        const bool ok = WriteFile(file, data, size, &bytes, nullptr)
            && bytes == size && FlushFileBuffers(file);
        CloseHandle(file);
        return ok;
    }

    bool Clean() const noexcept {
        return Write(DurableSafetyRecord::Clean.data(),
            static_cast<DWORD>(DurableSafetyRecord::Clean.size()));
    }

private:
    wchar_t path_[MAX_PATH]{};
    bool valid_{};
};

bool ChildExitLeavesArmed(const wchar_t* path) {
    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, 32768);
    if (!length || length >= 32768) return false;
    std::wstring command = L"\"" + std::wstring(executable) +
        L"\" --test-arm-and-exit \"" + path + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return false;
    CloseHandle(process.hThread);
    const auto wait = WaitForSingleObject(process.hProcess, 5000);
    DWORD code = 1;
    const bool success = wait == WAIT_OBJECT_0 &&
        GetExitCodeProcess(process.hProcess, &code) && code == 0;
    if (wait != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 1000);
    }
    CloseHandle(process.hProcess);
    return success;
}

int RunTests() {
    Fixture fixture;
    if (!fixture.Valid()) return 1;
    const auto path = fixture.Path();

    // Missing storage is not silently provisioned.
    if (!DeleteFileW(path)) return 2;
    {
        DurableSafetyRecord guard;
        if (SUCCEEDED(guard.AcquireAndArm(path)) ||
            GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return 3;
    }

    // Empty, truncated, oversized and invalid-version records all fail closed.
    auto invalid = DurableSafetyRecord::Clean;
    invalid[4] = 2;
    const std::array<unsigned char, 9> oversized{{'D','F','G','T',1,0x43,0,0,0}};
    for (const DWORD size : {0u, 3u, 8u, 9u}) {
        if (!fixture.Write(size == 9 ? oversized.data() : invalid.data(), size))
            return 4;
        DurableSafetyRecord guard;
        if (guard.AcquireAndArm(path) != HRESULT_FROM_WIN32(ERROR_INVALID_DATA))
            return 5;
    }

    // An exclusive owner prevents a second owner and external replacement
    // while it holds the file. Releasing it must not clear the armed marker.
    if (!fixture.Clean()) return 6;
    {
        DurableSafetyRecord owner;
        DurableSafetyRecord contender;
        if (owner.AcquireAndArm(path) != S_OK ||
            SUCCEEDED(owner.AcquireAndArm(path)) ||
            SUCCEEDED(contender.AcquireAndArm(path)) ||
            DeleteFileW(path)) return 7;
    }
    {
        DurableSafetyRecord next;
        if (next.AcquireAndArm(path) != HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED))
            return 8;
    }

    // Read-only backing storage must not grant an armed owner.
    if (!fixture.Clean() || !SetFileAttributesW(path, FILE_ATTRIBUTE_READONLY)) return 9;
    {
        DurableSafetyRecord guard;
        if (SUCCEEDED(guard.AcquireAndArm(path))) return 10;
    }
    if (!SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL)) return 11;

    // Real process exit without invoking the record destructor. This tests
    // process-lifetime persistence, not power-loss durability.
    if (!fixture.Clean() || !ChildExitLeavesArmed(path)) return 12;
    {
        DurableSafetyRecord next;
        if (next.AcquireAndArm(path) != HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED))
            return 13;
    }
    return 0;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 3 && std::wcscmp(argv[1], L"--test-arm-and-exit") == 0) {
        DurableSafetyRecord guard;
        ExitProcess(SUCCEEDED(guard.AcquireAndArm(argv[2])) ? 0u : 1u);
    }
    if (argc != 1) return 100;
    const int result = RunTests();
    if (result != 0) {
        std::cerr << "Durable safety record test failed at check " << result << '\n';
        return result;
    }
    std::cout << "Durable record: missing, malformed, exclusive, read-only and process-exit checks passed\n";
    return 0;
}

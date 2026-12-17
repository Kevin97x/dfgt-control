#include <windows.h>
#include "../shared/NativeDeviceDiscovery.h"
#include <iostream>
#include <string_view>

namespace {
using dfgt::native_mode::Candidate;
using dfgt::native_mode::ReferenceProfile;
using dfgt::native_mode::Scan;
using dfgt::native_mode::ReadProfile;
using dfgt::native_mode::SameLocation;
struct DeviceHandle {
    HANDLE value;
    ~DeviceHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
bool SendOnce(HANDLE h, const dfgt::reports::OutputReport& report) {
    DeviceHandle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!event.value) { event.value = INVALID_HANDLE_VALUE; return false; }
    OVERLAPPED operation{};
    operation.hEvent = event.value;
    DWORD transferred = 0;
    if (!WriteFile(h, report.data(), static_cast<DWORD>(report.size()), nullptr, &operation)) {
        const DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING) {
            std::cerr << "WriteFile error: " << error << '\n';
            return false;
        }
        if (WaitForSingleObject(event.value, 2000) != WAIT_OBJECT_0) {
            std::cerr << "Write wait failed or timed out; cancelling and draining; no retry.\n";
            CancelIoEx(h, &operation);
            GetOverlappedResult(h, &operation, &transferred, TRUE);
            return false;
        }
    }
    if (!GetOverlappedResult(h, &operation, &transferred, FALSE)) {
        std::cerr << "Write completion error: " << GetLastError() << '\n';
        return false;
    }
    return transferred == static_cast<DWORD>(report.size());
}
int Fail(const char* stage) {
    std::cerr << "Native-mode probe stopped: " << stage << '\n';
    return 1;
}
bool VerifyNative(const Candidate& original) {
    const auto deadline = GetTickCount64() + 5000;
    do {
        std::vector<Candidate> current;
        if (Scan(current) && current.size() == 1 &&
            current[0].pid == 0xC29A &&
            SameLocation(original.location, current[0].location)) {
            ReferenceProfile p{};
            if (ReadProfile(current[0], p) && dfgt::native_mode::IsReferenceNative(p)) {
                std::cout << "Native identity verified: 046D:C29A REV_1322 at original USB location.\n";
                return true;
            }
        }
        Sleep(100);
    } while (GetTickCount64() < deadline);
    std::cerr << "Native identity not verified within enumeration window; no retry or attach.\n";
    return false;
}
}

int wmain(int argc, wchar_t** argv) {
    const auto option = argc == 2 ? std::wstring_view(argv[1]) : std::wstring_view{};
    const bool expectNoWheel = option == L"--expect-no-wheel";
    const bool apply = option == L"--switch-1322";
    const bool discover = option == L"--discover";
    if (argc != 1 && !expectNoWheel && !apply && !discover)
        return Fail("unsupported arguments");
    std::vector<Candidate> candidates;
    if (!Scan(candidates)) return Fail("HID enumeration incomplete");
    std::cout << "Matching wheel HID collections: " << candidates.size() << '\n';
    if (expectNoWheel) {
        if (!candidates.empty()) return Fail("wheel present on hosted no-wheel test");
        std::cout << "HID output reports attempted: 0\n";
        return 0;
    }
    if (discover) {
        for (const auto& candidate : candidates) {
            ReferenceProfile p{};
            if (!ReadProfile(candidate, p)) return Fail("metadata unavailable");
            std::wcout << std::hex << L"VID=" << p.vendor << L" PID=" << p.product
                << L" REV=" << p.revision << std::dec
                << L" referenceSwitch=" << (dfgt::native_mode::CanSwitchReference(p) ? L"yes" : L"no")
                << L" referenceNative=" << (dfgt::native_mode::IsReferenceNative(p) ? L"yes" : L"no")
                << L" USBLocation=" << (candidate.location.empty() ? L"unavailable" : candidate.location)
                << L'\n';
        }
        std::cout << "Discovery only; HID output reports attempted: 0\n";
        return 0;
    }
    if (candidates.size() != 1) return Fail("requires exactly one matching collection");
    const auto& candidate = candidates[0];
    ReferenceProfile profile{};
    if (!ReadProfile(candidate, profile)) return Fail("metadata unavailable");
    if (candidate.pid == 0xC29A && dfgt::native_mode::IsReferenceNative(profile)) {
        std::cout << "Already native; HID output reports attempted: 0\n";
        return 0;
    }
    if (candidate.pid != 0xC294 || !dfgt::native_mode::CanSwitchReference(profile))
        return Fail("reference HID profile or report ID mismatch");
    std::cout << "Eligible: 046D:C294 REV_1322, joystick, eight-byte output, report ID zero.\n";
    if (!apply) {
        std::cout << "Preview only; HID output reports attempted: 0\n";
        return 0;
    }
    if (candidate.location.empty()) return Fail("physical USB location unavailable");
    // Explicit isolated lab operation only. No agent/installer path.
    // Motor power disconnected, steering area clear, other wheels disconnected.
    bool secondConfirmed = false;
    {
        DeviceHandle target{CreateFileW(candidate.path.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED, nullptr)};
        if (target.value == INVALID_HANDLE_VALUE) return Fail("write handle");
        if (!ReadProfile(target.value, candidate.plain, profile) ||
            !dfgt::native_mode::CanSwitchReference(profile))
            return Fail("opened target no longer matches reference profile");
        std::vector<Candidate> recheck;
        if (!Scan(recheck) || recheck.size() != 1 ||
            recheck[0].path != candidate.path ||
            !SameLocation(recheck[0].location, candidate.location))
            return Fail("device set changed before switch");
        const auto reports = dfgt::native_mode::BuildNativeModeReports(
            profile.vendor, profile.product, profile.revision);
        if (!reports) return Fail("no report sequence");
        std::cout << "Attempting report 1 of 2 (reset-mode policy)." << std::endl;
        if (!SendOnce(target.value, (*reports)[0]))
            return Fail("first report not confirmed; second not attempted");
        std::cout << "Report 1 completed. Attempting report 2 of 2 (native detach)." << std::endl;
        secondConfirmed = SendOnce(target.value, (*reports)[1]);
    } // Release old HID handle before scanning for the new interface.
    if (!secondConfirmed)
        std::cerr << "Second report completion uncertain; verification only, no retry.\n";
    const bool native = VerifyNative(candidate);
    if (!secondConfirmed) return 2; // preserve uncertainty even if identity is seen
    return native ? 0 : 3;
}

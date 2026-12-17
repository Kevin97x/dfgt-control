#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include "../shared/DfgtNativeMode.h"
#include <array>
#include <cstddef>
#include <string>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
using dfgt::native_mode::ReferenceProfile;
bool StartsWith(std::wstring_view value, std::wstring_view prefix) {
    return value.size() >= prefix.size() &&
        CompareStringOrdinal(value.data(), static_cast<int>(prefix.size()),
            prefix.data(), static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
}
bool SameLocation(const std::wstring& left, const std::wstring& right) {
    return !left.empty() && !right.empty() &&
        CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
}
struct DeviceList {
    HDEVINFO value;
    ~DeviceList() { if (value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(value); }
};
struct DeviceHandle {
    HANDLE value;
    ~DeviceHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
struct Preparsed {
    PHIDP_PREPARSED_DATA value{};
    ~Preparsed() { if (value) HidD_FreePreparsedData(value); }
};
struct Candidate {
    std::wstring path;
    std::wstring location;
    unsigned short pid{};
    bool plain{};
};
std::wstring UsbLocation(DEVINST node, unsigned short pid) {
    const std::wstring_view prefix = pid == 0xC294 ? L"USB\\VID_046D&PID_C294\\" :
        pid == 0xC298 ? L"USB\\VID_046D&PID_C298\\" : L"USB\\VID_046D&PID_C29A\\";
    // Walk to the actual USB device, not a HID collection or USB interface.
    for (unsigned depth = 0; depth < 16; ++depth) {
        wchar_t instance[MAX_DEVICE_ID_LEN]{};
        if (CM_Get_Device_IDW(node, instance, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS)
            return {};
        if (StartsWith(instance, prefix)) {
            std::array<wchar_t, 2048> paths{};
            ULONG bytes = static_cast<ULONG>(sizeof(paths));
            DEVPROPTYPE type = 0;
            if (CM_Get_DevNode_PropertyW(node, &DEVPKEY_Device_LocationPaths,
                    &type, reinterpret_cast<PBYTE>(paths.data()), &bytes, 0) != CR_SUCCESS ||
                type != DEVPROP_TYPE_STRING_LIST || bytes < 2 * sizeof(wchar_t) ||
                bytes > sizeof(paths) || bytes % sizeof(wchar_t) != 0)
                return {};
            const auto count = bytes / sizeof(wchar_t);
            if (paths[count - 1] != L'\0' || paths[count - 2] != L'\0' ||
                paths[0] == L'\0') return {};
            // Compare the first reported physical location on re-enumeration.
            // Failure to obtain it is a refusal, not permission to guess.
            return std::wstring(paths.data());
        }
        DEVINST parent{};
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) return {};
        node = parent;
    }
    return {};
}

bool Scan(std::vector<Candidate>& candidates) {
    candidates.clear();
    GUID guid{};
    HidD_GetHidGuid(&guid);
    DeviceList devices{SetupDiGetClassDevsW(&guid, nullptr, nullptr,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (devices.value == INVALID_HANDLE_VALUE) return false;
    for (DWORD i = 0;; ++i) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize = sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(devices.value, nullptr, &guid, i, &iface)) {
            return GetLastError() == ERROR_NO_MORE_ITEMS;
        }
        DWORD bytes = 0;
        if (SetupDiGetDeviceInterfaceDetailW(devices.value, &iface, nullptr, 0,
            &bytes, nullptr) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
            bytes < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || bytes > 65536)
            return false;
        std::vector<std::byte> storage(bytes);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
        detail->cbSize = sizeof(*detail);
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiGetDeviceInterfaceDetailW(devices.value, &iface, detail, bytes,
            nullptr, &info)) return false;
        wchar_t instance[512]{};
        if (!SetupDiGetDeviceInstanceIdW(devices.value, &info, instance,
            static_cast<DWORD>(sizeof(instance) / sizeof(instance[0])), nullptr))
            return false;
        unsigned short pid = 0;
        bool plain = false;
        if (StartsWith(instance, L"HID\\VID_046D&PID_C294")) {
            pid = 0xC294;
            plain = StartsWith(instance, L"HID\\VID_046D&PID_C294\\");
        } else if (StartsWith(instance, L"HID\\VID_046D&PID_C298")) {
            pid = 0xC298;
            plain = StartsWith(instance, L"HID\\VID_046D&PID_C298\\");
        } else if (StartsWith(instance, L"HID\\VID_046D&PID_C29A")) {
            pid = 0xC29A;
            plain = StartsWith(instance, L"HID\\VID_046D&PID_C29A\\");
        } else continue;
        candidates.push_back({detail->DevicePath, UsbLocation(info.DevInst, pid), pid, plain});
    }
}
bool ReadProfile(HANDLE h, bool plain, ReferenceProfile& profile) {
    HIDD_ATTRIBUTES a{};
    a.Size = sizeof(a);
    HIDP_CAPS c{};
    Preparsed data{};
    if (!HidD_GetAttributes(h, &a) || !HidD_GetPreparsedData(h, &data.value) ||
        HidP_GetCaps(data.value, &c) != HIDP_STATUS_SUCCESS) return false;
    HIDP_VALUE_CAPS output{};
    USHORT count = 1;
    const bool reportZero = c.NumberOutputValueCaps == 1 &&
        HidP_GetValueCaps(HidP_Output, &output, &count, data.value) ==
            HIDP_STATUS_SUCCESS && count == 1 && output.ReportID == 0;
    profile = {a.VendorID, a.ProductID, a.VersionNumber, c.UsagePage, c.Usage,
        c.InputReportByteLength, c.OutputReportByteLength, c.FeatureReportByteLength,
        c.NumberOutputButtonCaps, c.NumberOutputValueCaps, plain, reportZero};
    return true;
}
bool ReadProfile(const Candidate& candidate, ReferenceProfile& profile) {
    DeviceHandle meta{CreateFileW(candidate.path.c_str(), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr)};
    return meta.value != INVALID_HANDLE_VALUE &&
        ReadProfile(meta.value, candidate.plain, profile);
}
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

#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include "../shared/DfgtNativeMode.h"
#include <cstddef>
#include <string>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
bool StartsWith(std::wstring_view value, std::wstring_view prefix) {
    return value.size() >= prefix.size() &&
        CompareStringOrdinal(value.data(), static_cast<int>(prefix.size()),
            prefix.data(), static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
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
    unsigned short pid{};
    bool exact{};
};
bool Eligible(const HIDD_ATTRIBUTES& a, const HIDP_CAPS& c) {
    return a.VendorID == 0x046D && a.ProductID == 0xC294 &&
        a.VersionNumber == 0x1322 && c.UsagePage == 1 && c.Usage == 4 &&
        c.InputReportByteLength == 8 && c.OutputReportByteLength == 8 &&
        c.FeatureReportByteLength == 0 && c.NumberOutputButtonCaps == 0 &&
        c.NumberOutputValueCaps == 1;
}
bool ReadCaps(HANDLE h, HIDD_ATTRIBUTES& a, HIDP_CAPS& c, bool requireReportIdZero) {
    a.Size = sizeof(a);
    Preparsed data{};
    if (!HidD_GetAttributes(h, &a) || !HidD_GetPreparsedData(h, &data.value) ||
        HidP_GetCaps(data.value, &c) != HIDP_STATUS_SUCCESS) return false;
    if (!requireReportIdZero) return true;
    if (!Eligible(a, c)) return false;
    HIDP_VALUE_CAPS output{};
    USHORT count = 1;
    return HidP_GetValueCaps(HidP_Output, &output, &count, data.value) ==
        HIDP_STATUS_SUCCESS && count == 1 && output.ReportID == 0;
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
            // Keep the report and OVERLAPPED alive until cancellation completes.
            // A broken kernel driver can delay the drain; timeout is not a hard bound.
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
}

int wmain(int argc, wchar_t** argv) {
    const auto option = argc == 2 ? std::wstring_view(argv[1]) : std::wstring_view{};
    const bool expectNoWheel = option == L"--expect-no-wheel";
    const bool apply = option == L"--switch-1322";
    if (argc != 1 && !expectNoWheel && !apply) return Fail("unsupported arguments");
    GUID guid{};
    HidD_GetHidGuid(&guid);
    DeviceList devices{SetupDiGetClassDevsW(&guid, nullptr, nullptr,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (devices.value == INVALID_HANDLE_VALUE) return Fail("SetupDiGetClassDevs");
    std::vector<Candidate> candidates;
    for (DWORD i = 0;; ++i) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize = sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(devices.value, nullptr, &guid, i, &iface)) {
            if (GetLastError() == ERROR_NO_MORE_ITEMS) break;
            return Fail("SetupDiEnumDeviceInterfaces");
        }
        DWORD bytes = 0;
        if (SetupDiGetDeviceInterfaceDetailW(devices.value, &iface, nullptr, 0,
            &bytes, nullptr) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
            bytes < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || bytes > 65536)
            return Fail("interface detail size");
        std::vector<std::byte> storage(bytes);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
        detail->cbSize = sizeof(*detail);
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiGetDeviceInterfaceDetailW(devices.value, &iface, detail, bytes,
            nullptr, &info)) return Fail("interface detail");
        wchar_t instance[512]{};
        if (!SetupDiGetDeviceInstanceIdW(devices.value, &info, instance,
            static_cast<DWORD>(sizeof(instance) / sizeof(instance[0])), nullptr))
            return Fail("instance identity");
        unsigned short expected = 0;
        if (StartsWith(instance, L"HID\\VID_046D&PID_C294")) expected = 0xC294;
        else if (StartsWith(instance, L"HID\\VID_046D&PID_C298")) expected = 0xC298;
        else if (StartsWith(instance, L"HID\\VID_046D&PID_C29A")) expected = 0xC29A;
        else continue;
        candidates.push_back({detail->DevicePath, expected,
            StartsWith(instance, L"HID\\VID_046D&PID_C294\\")});
    }
    std::cout << "Matching wheel HID collections: " << candidates.size() << '\n';
    if (expectNoWheel) {
        if (!candidates.empty()) return Fail("wheel present on hosted no-wheel test");
        std::cout << "HID output reports attempted: 0\n";
        return 0;
    }
    if (candidates.size() != 1 || candidates[0].pid != 0xC294 || !candidates[0].exact)
        return Fail("requires exactly one plain C294 HID collection and no C29A/C298");
    const auto& candidate = candidates[0];
    {
        DeviceHandle meta{CreateFileW(candidate.path.c_str(), 0,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr)};
        if (meta.value == INVALID_HANDLE_VALUE) return Fail("metadata handle");
        HIDD_ATTRIBUTES attributes{};
        HIDP_CAPS caps{};
        if (!ReadCaps(meta.value, attributes, caps, true)) return Fail("reference HID profile or report ID mismatch");
    }
    std::cout << "Eligible: 046D:C294 REV_1322, joystick, eight-byte output, report ID zero.\n";
    if (!apply) {
        std::cout << "Preview only; HID output reports attempted: 0\n";
        return 0;
    }
    // Explicit, one-shot lab operation. No automatic agent/installer path.
    // Operator must clear the steering area and disconnect other wheels.
    DeviceHandle target{CreateFileW(candidate.path.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED, nullptr)};
    if (target.value == INVALID_HANDLE_VALUE) return Fail("write handle");
    HIDD_ATTRIBUTES attributes{};
    HIDP_CAPS caps{};
    if (!ReadCaps(target.value, attributes, caps, true))
        return Fail("opened target no longer matches reference profile");
    const auto reports = dfgt::native_mode::BuildNativeModeReports(
        attributes.VendorID, attributes.ProductID, attributes.VersionNumber);
    if (!reports) return Fail("no report sequence");
    std::cout << "Attempting report 1 of 2 (reset-mode policy)." << std::endl;
    if (!SendOnce(target.value, (*reports)[0]))
        return Fail("first report not confirmed; second not attempted");
    std::cout << "Report 1 completed. Attempting report 2 of 2 (native detach)." << std::endl;
    if (!SendOnce(target.value, (*reports)[1])) {
        std::cerr << "Second report completion uncertain; detach may have occurred. Inspect PnP before any further action. No retry.\n";
        return 2;
    }
    std::cout << "Both writes completed; native identity not yet verified. Inspect PnP. No force or range reports sent.\n";
    return 0;
}

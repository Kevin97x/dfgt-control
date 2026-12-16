#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <cstddef>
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
int Fail(const char* stage) {
    std::cerr << "Inspection failed: " << stage << '\n';
    return 1;
}
}

int wmain(int argc, wchar_t** argv) {
    const bool expectNoWheel = argc == 2 && std::wstring_view(argv[1]) == L"--expect-no-wheel";
    if (argc != 1 && !expectNoWheel) return Fail("unsupported arguments");
    GUID guid{};
    HidD_GetHidGuid(&guid);
    DeviceList devices{SetupDiGetClassDevsW(&guid, nullptr, nullptr,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (devices.value == INVALID_HANDLE_VALUE) return Fail("SetupDiGetClassDevs");
    unsigned matches = 0;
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
        if (StartsWith(instance, L"HID\\VID_046D&PID_C294\\")) expected = 0xC294;
        else if (StartsWith(instance, L"HID\\VID_046D&PID_C298\\")) expected = 0xC298;
        else if (StartsWith(instance, L"HID\\VID_046D&PID_C29A\\")) expected = 0xC29A;
        else continue;
        ++matches;
        if (expectNoWheel) return Fail("wheel present on hosted no-wheel test");
        // Metadata-only access. No read/write access, reports or device changes.
        DeviceHandle handle{CreateFileW(detail->DevicePath, 0,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr)};
        if (handle.value == INVALID_HANDLE_VALUE) return Fail("metadata handle");
        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        if (!HidD_GetAttributes(handle.value, &attr) || attr.VendorID != 0x046D ||
            attr.ProductID != expected) return Fail("attribute identity mismatch");
        Preparsed data{};
        if (!HidD_GetPreparsedData(handle.value, &data.value)) return Fail("preparsed data");
        HIDP_CAPS caps{};
        if (HidP_GetCaps(data.value, &caps) != HIDP_STATUS_SUCCESS) return Fail("HidP_GetCaps");
        std::cout << std::hex << "VID=" << attr.VendorID << " PID=" << attr.ProductID
            << " REV=" << attr.VersionNumber << " UsagePage=" << caps.UsagePage
            << " Usage=" << caps.Usage << std::dec
            << " InputReportBytes=" << caps.InputReportByteLength
            << " OutputReportBytes=" << caps.OutputReportByteLength
            << " FeatureReportBytes=" << caps.FeatureReportByteLength
            << " InputButtonCaps=" << caps.NumberInputButtonCaps
            << " InputValueCaps=" << caps.NumberInputValueCaps
            << " OutputButtonCaps=" << caps.NumberOutputButtonCaps
            << " OutputValueCaps=" << caps.NumberOutputValueCaps << '\n';
    }
    std::cout << "Matching HID collections: " << matches
        << "\nHID output reports sent: 0\n";
    return 0;
}

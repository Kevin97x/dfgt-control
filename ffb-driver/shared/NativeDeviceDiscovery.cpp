#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include "NativeDeviceDiscovery.h"
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace dfgt::native_mode {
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

} // namespace

bool SameLocation(const std::wstring& left, const std::wstring& right) {
    return !left.empty() && !right.empty() &&
        CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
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
} // namespace dfgt::native_mode

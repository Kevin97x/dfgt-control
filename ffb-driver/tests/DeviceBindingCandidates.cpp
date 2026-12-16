// Diagnostic only. Enumerates local compatible driver nodes without
// selecting or installing a driver, opening HID, or writing to the device.
#include <windows.h>
#include <setupapi.h>
#include <initguid.h>
#include <devpkey.h>
#include <array>
#include <cstddef>
#include <cwchar>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace {
bool StartsWith(std::wstring_view text, std::wstring_view prefix) noexcept {
    return text.size() >= prefix.size() &&
        _wcsnicmp(text.data(), prefix.data(), prefix.size()) == 0;
}
const wchar_t* WheelInterface(std::wstring_view id) noexcept {
    if (StartsWith(id, L"USB\\VID_046D&PID_C29A\\")) return L"USB";
    if (StartsWith(id, L"HID\\VID_046D&PID_C29A\\")) return L"HID";
    return nullptr;
}
int Error(const wchar_t* operation, DWORD error) {
    std::wcerr << operation << L" failed: " << error << L"\n";
    return 1;
}
struct DeviceSet {
    HDEVINFO handle;
    ~DeviceSet() { if (handle != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(handle); }
};
struct DriverList {
    HDEVINFO set;
    SP_DEVINFO_DATA* device;
    ~DriverList() { SetupDiDestroyDriverInfoList(set, device, SPDIT_COMPATDRIVER); }
};
bool PrintProperty(HDEVINFO set, SP_DEVINFO_DATA& device,
                   const DEVPROPKEY& key, const wchar_t* label) {
    std::array<wchar_t, 4096> value{};
    DEVPROPTYPE type = 0;
    DWORD needed = 0;
    if (!SetupDiGetDevicePropertyW(set, &device, &key, &type,
        reinterpret_cast<PBYTE>(value.data()), static_cast<DWORD>(sizeof(value)),
        &needed, 0)) {
        const auto error = GetLastError();
        Error(label, error);
        return false;
    }
    if (type != DEVPROP_TYPE_STRING || needed < sizeof(wchar_t) ||
        needed > sizeof(value) || needed % sizeof(wchar_t) != 0 ||
        value[needed / sizeof(wchar_t) - 1] != L'\0') {
        std::wcerr << L"Invalid property: " << label << L"\n";
        return false;
    }
    std::wcout << label << L": " << value.data() << L"\n";
    return true;
}
bool Candidates(HDEVINFO set, SP_DEVINFO_DATA& device) {
    SP_DEVINSTALL_PARAMS_W params{};
    params.cbSize = sizeof(params);
    if (!SetupDiGetDeviceInstallParamsW(set, &device, &params)) {
        Error(L"GetDeviceInstallParams", GetLastError());
        return false;
    }
    // Only affects this temporary information set; never call a class
    // installer. Include normally excluded PnP candidates for diagnosis.
    params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
    if (!SetupDiSetDeviceInstallParamsW(set, &device, &params)) {
        Error(L"SetDeviceInstallParams (local list)", GetLastError());
        return false;
    }
    if (!SetupDiBuildDriverInfoList(set, &device, SPDIT_COMPATDRIVER)) {
        Error(L"BuildDriverInfoList", GetLastError());
        return false;
    }
    DriverList list{set, &device};
    DWORD count = 0;
    DWORD inbox = 0;
    for (; count < 1024; ++count) {
        SP_DRVINFO_DATA_W driver{};
        driver.cbSize = sizeof(driver);
        if (!SetupDiEnumDriverInfoW(set, &device, SPDIT_COMPATDRIVER, count, &driver)) {
            const auto error = GetLastError();
            if (error == ERROR_NO_MORE_ITEMS) break;
            Error(L"EnumDriverInfo", error);
            return false;
        }
        // Fixed bounded storage, aligned for the variable-length detail
        // structure. Refuse an incomplete result, even if static fields fit.
        alignas(SP_DRVINFO_DETAIL_DATA_W) std::array<std::byte, 65536> bytes{};
        auto* detail = reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(bytes.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDriverInfoDetailW(set, &device, &driver, detail,
            static_cast<DWORD>(bytes.size()), nullptr)) {
            Error(L"GetDriverInfoDetail", GetLastError());
            return false;
        }
        SP_DRVINSTALL_PARAMS install{};
        install.cbSize = sizeof(install);
        if (!SetupDiGetDriverInstallParamsW(set, &device, &driver, &install)) {
            Error(L"GetDriverInstallParams", GetLastError());
            return false;
        }
        std::wstring_view path(detail->InfFileName);
        const auto slash = path.find_last_of(L"\\/");
        const auto name = slash == std::wstring_view::npos ? path : path.substr(slash + 1);
        // Classification is informational: provider and filename alone
        // are not a signature check or permission to install.
        const bool candidate = _wcsicmp(name.data(), L"input.inf") == 0 &&
            _wcsicmp(driver.ProviderName, L"Microsoft") == 0;
        if (candidate) ++inbox;
        std::wcout << L"  INF=" << name << L"; section=" << detail->SectionName
            << L"; provider=" << driver.ProviderName << L"; description=" << driver.Description
            << L"; rank=0x" << std::hex << install.Rank << std::dec
            << L"; inboxNameCandidate=" << (candidate ? L"yes" : L"no") << L"\n";
    }
    if (count == 1024) {
        std::wcerr << L"Candidate enumeration limit reached.\n";
        return false;
    }
    std::wcout << L"Compatible candidates: " << count
        << L"; Microsoft input.inf name/provider matches: " << inbox << L"\n";
    return count != 0;
}
}

int wmain(int argc, wchar_t** argv) {
    const bool expectNoWheel = argc == 2 && wcscmp(argv[1], L"--expect-no-wheel") == 0;
    if (argc != 1 && !expectNoWheel) return Error(L"Invalid arguments", ERROR_INVALID_PARAMETER);
    DeviceSet set{SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT)};
    if (set.handle == INVALID_HANDLE_VALUE) return Error(L"GetClassDevs", GetLastError());
    DWORD usb = 0, hid = 0, total = 0;
    for (DWORD i = 0; i < 65536; ++i) {
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof(device);
        if (!SetupDiEnumDeviceInfo(set.handle, i, &device)) {
            const auto error = GetLastError();
            if (error != ERROR_NO_MORE_ITEMS) return Error(L"EnumDeviceInfo", error);
            std::wcout << L"Present devices scanned: " << total << L"\n"
                << L"Native USB nodes: " << usb << L"; native HID nodes: " << hid << L"\n"
                << L"Driver changes performed: no\n";
            if (total == 0) return Error(L"Empty inventory", ERROR_NOT_FOUND);
            if (expectNoWheel) return usb == 0 && hid == 0 ? 0 : 1;
            return usb == 1 && hid == 1 ? 0 : 2;
        }
        ++total;
        std::array<wchar_t, 4096> id{};
        if (!SetupDiGetDeviceInstanceIdW(set.handle, &device, id.data(),
            static_cast<DWORD>(id.size()), nullptr))
            return Error(L"GetDeviceInstanceId", GetLastError());
        const auto* kind = WheelInterface(id.data());
        if (!kind) continue;
        if (wcscmp(kind, L"USB") == 0) ++usb; else ++hid;
        if (expectNoWheel) continue;
        // Intentionally omit the device instance suffix from output.
        std::wcout << L"\nNative DFGT " << kind << L" node\n";
        if (!PrintProperty(set.handle, device, DEVPKEY_Device_DriverInfPath, L"Current INF") ||
            !PrintProperty(set.handle, device, DEVPKEY_Device_DriverInfSection, L"Current INF section") ||
            !PrintProperty(set.handle, device, DEVPKEY_Device_MatchingDeviceId, L"Current matching ID") ||
            !Candidates(set.handle, device)) return 1;
    }
    return Error(L"Device enumeration limit", ERROR_INVALID_DATA);
}

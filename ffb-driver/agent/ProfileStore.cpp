#include "ProfileStore.h"

#include <windows.h>
#include <shlobj.h>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/base.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <string_view>

namespace dfgt::agent {
namespace {

using winrt::Windows::Data::Json::JsonObject;

std::wstring LocalDataDirectory() {
    PWSTR raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(
            FOLDERID_LocalAppData,
            KF_FLAG_DEFAULT,
            nullptr,
            &raw))) {
        return {};
    }
    std::wstring path(raw);
    CoTaskMemFree(raw);
    path += L"\\DfgtControl";
    return path;
}

bool ReadUtf8File(
    const std::wstring& path,
    std::wstring& output, FILETIME& modified, bool& missing) {
    const auto file = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        missing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        return false;
    }
    const winrt::handle reader(file);
    LARGE_INTEGER size{};
    if (!GetFileTime(file, nullptr, nullptr, &modified) || !GetFileSizeEx(file, &size) ||
        size.QuadPart < 0 ||
        size.QuadPart > 1024 * 1024) {
        return false;
    }
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    const auto ok = bytes.empty() ||
        (ReadFile(
             file,
             bytes.data(),
             static_cast<DWORD>(bytes.size()),
             &read,
             nullptr) &&
         read == bytes.size());
    if (!ok) return false;
    if (bytes.empty()) return false;
    const auto characters = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        bytes.data(),
        static_cast<int>(bytes.size()),
        nullptr,
        0);
    if (characters <= 0) return false;
    output.resize(characters);
    return MultiByteToWideChar(
               CP_UTF8,
               MB_ERR_INVALID_CHARS,
               bytes.data(),
               static_cast<int>(bytes.size()),
               output.data(),
               characters) == characters;
}

bool Integer(
    const JsonObject& object,
    std::wstring_view name,
    std::int32_t& output) {
    const auto value = object.GetNamedNumber(name, NAN);
    if (!std::isfinite(value) ||
        std::floor(value) != value ||
        value < INT32_MIN ||
        value > INT32_MAX) {
        return false;
    }
    output = static_cast<std::int32_t>(value);
    return true;
}

} // namespace

ProfileStore::ProfileStore() {
    const auto directory = LocalDataDirectory();
    if (directory.empty()) return;
    path_ = directory + L"\\profiles.json";
}

bool ProfileStore::Load(std::vector<ProfileModel>& profiles, FILETIME& modified, bool firstLoad) const {
    if (path_.empty()) return false;
    std::vector<ProfileModel> parsed;
    FILETIME stamp{};
    try {
        std::wstring text;
        bool missing = false;
        if (!ReadUtf8File(path_, text, stamp, missing)) {
            if (!firstLoad || !missing) return false;
            profiles = {DesktopProfile()};
            modified = {};
            return true;
        }
        const auto root = JsonObject::Parse(text);
        std::int32_t schema = 0;
        if (!Integer(root, L"schemaVersion", schema) ||
            schema != 1) {
            return false;
        }
        const auto values = root.GetNamedArray(L"profiles");
        if (values.Size() == 0 || values.Size() > 256) return false;
        for (const auto& value : values) {
            const auto object = value.GetObject();
            ProfileModel profile{};
            const auto name = object.GetNamedString(L"name");
            const auto path = object.HasKey(L"executablePath")
                ? object.GetNamedString(L"executablePath") : winrt::hstring{};
            const auto id = object.GetNamedString(L"id");
            if (name.size() != wcslen(name.c_str()) || path.size() != wcslen(path.c_str()) ||
                id.size() != wcslen(id.c_str()) || std::ranges::any_of(parsed, [&](const auto& other) {
                    return _wcsicmp(other.hardware.id, id.c_str()) == 0;
                })) return false;
            profile.name = name.c_str();
            profile.executablePath = path.c_str();
            if (wcsncpy_s(
                    profile.hardware.id,
                    id.c_str(),
                    _TRUNCATE) != 0 ||
                !Integer(
                    object,
                    L"rangeDegrees",
                    profile.hardware.rangeDegrees) ||
                !Integer(
                    object,
                    L"overallGain",
                    profile.hardware.overallGain) ||
                !Integer(
                    object,
                    L"boundaryForce",
                    profile.hardware.boundaryForce) ||
                !Integer(
                    object,
                    L"springGain",
                    profile.hardware.springGain) ||
                !Integer(
                    object,
                    L"damperGain",
                    profile.hardware.damperGain) ||
                !Integer(
                    object,
                    L"frictionGain",
                    profile.hardware.frictionGain) ||
                !Integer(
                    object,
                    L"periodicGain",
                    profile.hardware.periodicGain) ||
                !Validate(profile)) {
                return false;
            }
            // Translate only the original built-in desktop display name in memory.
            // Preserve IDs, custom names and existing profile settings.
            if (std::wstring_view(profile.hardware.id) == L"desktop" &&
                profile.name == L"Escritorio") {
                profile.name = L"Desktop";
            }
            parsed.push_back(std::move(profile));
        }
        profiles = std::move(parsed);
        modified = stamp;
        return true;
    } catch (...) {
        return false;
    }
}

const std::wstring& ProfileStore::Path() const noexcept {
    return path_;
}

ProfileModel ProfileStore::DesktopProfile() {
    ProfileModel profile{};
    wcsncpy_s(
        profile.hardware.id,
        L"desktop",
        _TRUNCATE);
    profile.name = L"Desktop";
    profile.hardware.rangeDegrees = 900;
    profile.hardware.overallGain = 10000;
    profile.hardware.boundaryForce = 3000;
    profile.hardware.springGain = 10000;
    profile.hardware.damperGain = 10000;
    profile.hardware.frictionGain = 10000;
    profile.hardware.periodicGain = 10000;
    return profile;
}

bool ProfileStore::Validate(
    const ProfileModel& profile) {
    const std::wstring_view id(profile.hardware.id);
    if (id.empty() ||
        id.size() >=
            dfgt::ipc::control::ProfileIdCharacters ||
        profile.name.empty() ||
        profile.name.size() > 128) {
        return false;
    }
    for (const auto character : id) {
        if (!((character >= L'a' && character <= L'z') ||
              (character >= L'A' && character <= L'Z') ||
              (character >= L'0' && character <= L'9') ||
              character == L'.' ||
              character == L'_' ||
              character == L'-')) {
            return false;
        }
    }
    if (!profile.executablePath.empty() &&
        !std::filesystem::path(
             profile.executablePath).is_absolute()) {
        return false;
    }
    const auto& data = profile.hardware;
    const auto gain = [](std::int32_t value) {
        return value >= 0 && value <= 10000;
    };
    return data.rangeDegrees >= 40 &&
        data.rangeDegrees <= 900 &&
        gain(data.overallGain) &&
        data.boundaryForce >= 0 &&
        data.boundaryForce <= 5000 &&
        gain(data.springGain) &&
        gain(data.damperGain) &&
        gain(data.frictionGain) &&
        gain(data.periodicGain);
}

} // namespace dfgt::agent

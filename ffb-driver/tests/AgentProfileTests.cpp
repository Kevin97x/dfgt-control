#include "../agent/ProfileStore.h"
#include <winrt/base.h>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
struct Fixture {
    std::filesystem::path path;
    ~Fixture() { if (!path.empty()) DeleteFileW(path.c_str()); }
    void Write(const std::string& data) const {
        std::ofstream file(path, std::ios::binary);
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file << data;
        file.close();
    }
};
}

int main() {
    winrt::init_apartment();
    wchar_t temp[MAX_PATH]{};
    const auto dir = std::filesystem::temp_directory_path();
    if (!GetTempFileNameW(dir.c_str(), L"dft", 0, temp)) return 1;
    Fixture fixture{temp};
    dfgt::agent::ProfileStore store(fixture.path.wstring());
    std::vector<dfgt::agent::ProfileModel> profiles;
    FILETIME stamp{};
    if (store.Load(profiles, stamp, true) || !DeleteFileW(temp)) return 2;
    if (!store.Load(profiles, stamp, true) || profiles.size() != 1 ||
        profiles.front().name != L"Desktop" || std::filesystem::exists(temp)) return 3;
    const std::string item = R"({"id":"game","name":"Race","rangeDegrees":540,"overallGain":1234,"boundaryForce":0,"springGain":500,"damperGain":0,"frictionGain":0,"periodicGain":0})";
    const auto document = [](const std::string& contents) {
        return R"({"schemaVersion":1,"profiles":[)" + contents + "]}";
    };
    fixture.Write(document(item));
    if (!store.Load(profiles, stamp, false) || profiles.size() != 1 ||
        profiles.front().hardware.overallGain != 1234) return 4;
    const auto saved = stamp;
    const auto refused = [&] {
        return !store.Load(profiles, stamp, true) && !store.Load(profiles, stamp, false) &&
            profiles.size() == 1 && profiles.front().name == L"Race" &&
            CompareFileTime(&stamp, &saved) == 0;
    };
    {
        winrt::handle lock(CreateFileW(temp, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!lock || !refused()) return 5;
    }
    for (const auto& data : {std::string("{"), document(item + "," + std::string(item).replace(7, 4, "GAME")),
             document(std::string(item).replace(7, 4, "game\\u0000bad")), std::string(1048577, 'x')}) {
        fixture.Write(data);
        if (!refused()) return 6;
        std::ifstream file(fixture.path, std::ios::binary);
        if (std::string(std::istreambuf_iterator<char>(file), {}) != data) return 7;
    }
    if (!DeleteFileW(temp)) return 8;
    fixture.path.clear();
    if (store.Load(profiles, stamp, false) || profiles.front().name != L"Race") return 9;
    std::cout << "Read-only profile startup and reload passed\n";
}

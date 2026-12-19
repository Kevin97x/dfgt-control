#pragma once

#include <windows.h>
#include <string>
#include <vector>

#include "../shared/BrokerProtocol.h"

namespace dfgt::agent {

struct ProfileModel {
    dfgt::ipc::control::Profile hardware;
    std::wstring name;
    std::wstring executablePath;
};

class ProfileStore final {
public:
    ProfileStore();

    explicit ProfileStore(const std::wstring& path) : path_(path) {}
    bool Load(std::vector<ProfileModel>& profiles, FILETIME& modified, bool firstLoad) const;
    [[nodiscard]] const std::wstring& Path() const noexcept;

    static ProfileModel DesktopProfile();
    static bool Validate(const ProfileModel& profile);

private:
    std::wstring path_;
};

} // namespace dfgt::agent

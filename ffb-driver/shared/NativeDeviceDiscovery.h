#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "DfgtNativeMode.h"

namespace dfgt::native_mode {
// Read-only enumeration shared by the diagnostic tool and tray agent.
// No USB output, driver installation or mode switch in this module.
struct Candidate {
    std::wstring path;
    std::wstring location;
    unsigned short pid{};
    bool plain{};
};
bool SameLocation(const std::wstring& left, const std::wstring& right);
bool Scan(std::vector<Candidate>& candidates);
bool ReadProfile(HANDLE h, bool plain, ReferenceProfile& profile);
bool ReadProfile(const Candidate& candidate, ReferenceProfile& profile);
}

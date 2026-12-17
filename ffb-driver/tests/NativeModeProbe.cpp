#include <windows.h>
#include "../shared/NativeModeTransition.h"
#include <iostream>
#include <string_view>

namespace {
using dfgt::native_mode::Candidate;
using dfgt::native_mode::ReferenceProfile;
using dfgt::native_mode::Scan;
using dfgt::native_mode::ReadProfile;
int Fail(const char* stage) {
    std::cerr << "Native-mode probe stopped: " << stage << '\n';
    return 1;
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
    using dfgt::native_mode::TransitionState;
    const auto result = dfgt::native_mode::SwitchReference(candidate.path, candidate.location);
    switch (result.state) {
    case TransitionState::Verified:
        std::cout << "Both switch reports completed. Native identity verified: "
                     "046D:C29A REV_1322 at original USB location.\n";
        return 0;
    case TransitionState::FirstUnconfirmed:
        return Fail("first report not confirmed; second not attempted");
    case TransitionState::SecondUnconfirmed:
        std::cerr << "Second report completion uncertain; verification only, no retry.\n";
        return 2;
    case TransitionState::NativeNotVerified:
        std::cerr << "Native identity not verified; no retry or attach.\n";
        return 3;
    case TransitionState::Refused:
        return Fail("reference device preconditions no longer satisfied");
    }
    return 1;
}

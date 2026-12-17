#include "NativeModeTransition.h"
#include "OverlappedHidOutput.h"
#include <utility>

namespace dfgt::native_mode {
namespace {
struct DeviceHandle {
    HANDLE value;
    ~DeviceHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

bool MatchReference(const Candidate& candidate, const std::wstring& path,
                    const std::wstring& location) {
    return candidate.pid == 0xC294 && candidate.plain &&
        candidate.path == path && SameLocation(candidate.location, location);
}

std::wstring VerifyNative(const std::wstring& location) {
    const auto deadline = GetTickCount64() + 5000;
    do {
        std::vector<Candidate> current;
        if (Scan(current) && current.size() == 1 &&
            current[0].pid == 0xC29A &&
            SameLocation(location, current[0].location)) {
            ReferenceProfile p{};
            if (ReadProfile(current[0], p) && IsReferenceNative(p))
                return current[0].path;
        }
        Sleep(100);
    } while (GetTickCount64() < deadline);
    return {};
}
}

TransitionResult SwitchReference(const std::wstring& expectedPath,
                                 const std::wstring& expectedLocation) {
    if (expectedPath.empty() || expectedLocation.empty()) return {};
    std::vector<Candidate> candidates;
    ReferenceProfile profile{};
    if (!Scan(candidates) || candidates.size() != 1 ||
        !MatchReference(candidates[0], expectedPath, expectedLocation) ||
        !ReadProfile(candidates[0], profile) || !CanSwitchReference(profile))
        return {};

    bool secondConfirmed = false;
    {
        DeviceHandle target{CreateFileW(expectedPath.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED, nullptr)};
        if (target.value == INVALID_HANDLE_VALUE) return {};
        if (!ReadProfile(target.value, candidates[0].plain, profile) ||
            !CanSwitchReference(profile)) return {};
        std::vector<Candidate> recheck;
        if (!Scan(recheck) || recheck.size() != 1 ||
            !MatchReference(recheck[0], expectedPath, expectedLocation))
            return {};
        const auto reports = BuildNativeModeReports(
            profile.vendor, profile.product, profile.revision);
        if (!reports) return {};
        // Same two validated reports; the transport drains cancellation before
        // releasing the buffer, and never retries an uncertain output.
        dfgt::hid::OverlappedOutput output;
        if (FAILED(output.Send(target.value, (*reports)[0], 2000)))
            return {TransitionState::FirstUnconfirmed, {}};
        secondConfirmed = SUCCEEDED(output.Send(target.value, (*reports)[1], 2000));
    }
    // Old handle has been released before fresh enumeration.
    auto nativePath = VerifyNative(expectedLocation);
    if (!secondConfirmed) return {TransitionState::SecondUnconfirmed, {}};
    if (nativePath.empty()) return {TransitionState::NativeNotVerified, {}};
    return {TransitionState::Verified, std::move(nativePath)};
}
}

#pragma once
#include "NativeDeviceDiscovery.h"

namespace dfgt::native_mode {
enum class TransitionState { Refused, FirstUnconfirmed, SecondUnconfirmed, NativeNotVerified, Verified };

struct TransitionResult {
    TransitionState state{TransitionState::Refused};
    std::wstring nativePath;
};

// Call only in the explicit motor-power-disconnected lab workflow.
// No retries or profile/force reports. A timeout is not a hard I/O bound.
TransitionResult SwitchReference(const std::wstring& expectedPath,
                                 const std::wstring& expectedLocation);
}

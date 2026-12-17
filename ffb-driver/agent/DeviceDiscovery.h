#pragma once
#include <string>
#include "../shared/DfgtNativeMode.h"

namespace dfgt::agent {
struct WheelDiscovery {
    dfgt::native_mode::DiscoveryDecision decision{
        dfgt::native_mode::DiscoveryDecision::Unavailable};
    std::wstring path;
    std::wstring location;
};
WheelDiscovery DiscoverWheel();
} // namespace dfgt::agent

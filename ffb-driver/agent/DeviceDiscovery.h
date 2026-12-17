#pragma once
#include <string>
#include "../shared/DfgtNativeMode.h"

namespace dfgt::agent {
struct WheelDiscovery {
    dfgt::native_mode::DiscoveryDecision decision{
        dfgt::native_mode::DiscoveryDecision::Unavailable};
    std::wstring path;
};
WheelDiscovery DiscoverWheel();
} // namespace dfgt::agent

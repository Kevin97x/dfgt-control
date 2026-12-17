#include "DeviceDiscovery.h"
#include "../shared/NativeDeviceDiscovery.h"

namespace dfgt::agent {
WheelDiscovery DiscoverWheel() {
    using namespace dfgt::native_mode;
    std::vector<Candidate> candidates;
    if (!Scan(candidates)) return {DiscoveryDecision::Unavailable, {}};
    if (candidates.size() != 1)
        return {DecideDiscovery(candidates.size(), nullptr), {}};
    ReferenceProfile profile{};
    if (!ReadProfile(candidates[0], profile) ||
        profile.product != candidates[0].pid)
        return {DiscoveryDecision::Unavailable, {}};
    const auto decision = DecideDiscovery(1, &profile);
    return {decision, decision == DiscoveryDecision::NativeReady ?
        candidates[0].path : std::wstring{}};
}
} // namespace dfgt::agent

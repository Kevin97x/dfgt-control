#pragma once
#include <cstdint>

namespace dfgt::timing {
// Do not sleep indefinitely while a logical effect is playing, including
// delayed/paused effects, or while a cached output needs reconciliation.
constexpr bool NeedsTimerWork(bool playing, std::int32_t lastConstant,
                              std::int32_t lastPeriodic) noexcept {
    return playing || lastConstant != 0 || lastPeriodic != 0;
}
}

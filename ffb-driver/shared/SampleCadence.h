#pragma once
#include <chrono>

namespace dfgt::timing {
// Experimental host-side sample scheduling. Align to the previous actual
// sample start, skip missed ticks and never replay a backlog. Period must
// be positive; callers use a constant 2 ms period.
template<class Clock, class Duration>
constexpr auto NextSampleDeadline(std::chrono::time_point<Clock, Duration> lastStart,
    std::chrono::time_point<Clock, Duration> now, Duration period) noexcept {
    if (now < lastStart) return now + period;
    return now + (period - (now - lastStart) % period);
}
}

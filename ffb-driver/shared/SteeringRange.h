#pragma once
#include "DfgtReports.h"
#include <optional>

namespace dfgt::reports {

// Slot one belongs to the mixer except while a steering boundary is active.
// The caller serializes all changes and latches failed output before reuse.
class SteeringRange final {
public:
    static constexpr bool ValidPosition(std::uint32_t x) noexcept { return x <= 16383; }
    static constexpr bool ValidDegrees(int degrees) noexcept { return degrees >= 40 && degrees <= 900; }
    int Degrees() const noexcept { return degrees_; }
    bool Active() const noexcept { return side_ != 0 || crossing_; }

    void ClearOutput() noexcept {
        base_ = 0;
        side_ = 0;
        crossing_ = false;
    }

    // Only call after a successful range report.
    std::optional<OutputReport> SetDegrees(int degrees) noexcept {
        degrees_ = degrees;
        if (degrees != 900 || !Active()) return {};
        side_ = 0;
        crossing_ = false;
        return BaseReport();
    }

    std::optional<OutputReport> SetBase(std::int32_t mixed) noexcept {
        base_ = std::clamp(mixed, -10000, 10000);
        if (Active()) return {};
        return BaseReport();
    }

    std::optional<OutputReport> Update(std::uint32_t x, std::int32_t magnitude) noexcept {
        if (!ValidPosition(x) || degrees_ == 900) return {};
        if (crossing_) {
            crossing_ = false;
            if (x > 256 && x < 16127) return BaseReport();
        }
        if (side_ != 0) {
            if ((side_ < 0 && x < 1024) || (side_ > 0 && x > 15359)) return {};
            side_ = 0;
            // Do not briefly replay the base into the opposite end stop.
            // Wait for another valid sample before engaging that side.
            crossing_ = x <= 256 || x >= 16127;
            if (crossing_) return StopSlotOne();
            return BaseReport();
        }
        if (x > 256 && x < 16127) return {};
        side_ = x <= 256 ? -1 : 1;
        return Constant(side_ * std::clamp(magnitude, 0, 5000));
    }

private:
    OutputReport BaseReport() const noexcept {
        return base_ == 0 ? StopSlotOne() : Constant(base_);
    }
    int degrees_{900};
    int side_{};
    bool crossing_{};
    std::int32_t base_{};
};

} // namespace dfgt::reports

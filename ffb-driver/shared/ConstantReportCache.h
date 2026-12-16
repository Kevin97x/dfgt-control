#pragma once
#include "DfgtReports.h"
#include <cstdint>

namespace dfgt::reports {

// Conservative, opt-in experiment for identical constant-force reports.
// The caller invalidates on every other actual output attempt. This tracks
// host-reported successful writes, NOT confirmed physical motor state.
class ConstantReportCache final {
public:
    static constexpr std::uint64_t RefreshMs = 20;
    bool CanSkip(const OutputReport& report, std::uint64_t now) const noexcept {
        return valid_ && IsConstant(report) && report == report_ &&
            now >= sentAt_ && now - sentAt_ < RefreshMs;
    }
    void RecordSuccess(const OutputReport& report, std::uint64_t now) noexcept {
        valid_ = IsConstant(report);
        report_ = report;
        sentAt_ = now;
    }
    void Invalidate() noexcept { valid_ = false; }
private:
    static bool IsConstant(const OutputReport& report) noexcept {
        // Only the known nonzero slot-one constant-force encoding; never
        // suppress a stop, range, autocenter, or condition report.
        return report[0] == 0x00 && report[1] == 0x11 &&
            report[2] == 0x08 && report[3] != 0x80 &&
            report[4] == 0x80 && report[5] == 0 &&
            report[6] == 0 && report[7] == 0;
    }
    OutputReport report_{};
    std::uint64_t sentAt_{};
    bool valid_{};
};
} // namespace dfgt::reports

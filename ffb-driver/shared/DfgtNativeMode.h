#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "DfgtReports.h"

namespace dfgt::native_mode {

// Protocol facts from the public interoperability references in
// PROTOCOL-SOURCES.md. A candidate is not an authorization to write to USB.
enum class Identity {
    Unrecognized,
    NativePid,
    CompatibilityCandidate
};

constexpr Identity Classify(
    std::uint16_t vendor,
    std::uint16_t product,
    std::uint16_t revision) noexcept {
    if (vendor != 0x046D) return Identity::Unrecognized;
    if (product == 0xC29A) return Identity::NativePid;
    if (product != 0xC294 && product != 0xC298)
        return Identity::Unrecognized;

    // The G29 revision range overlaps the DFGT's 0x13xx family.
    // Reject that known overlap rather than trying a mode switch.
    if ((revision & 0xFFF8u) == 0x1350u)
        return Identity::Unrecognized;
    if ((revision & 0xFF00u) != 0x1300u)
        return Identity::Unrecognized;
    return Identity::CompatibilityCandidate;
}

using SwitchReports = std::array<reports::OutputReport, 2>;

// Offline serialization only. No transport, device enumeration, retry loop,
// automatic switch, or force effect is implemented here.
constexpr std::optional<SwitchReports> BuildNativeModeReports(
    std::uint16_t vendor,
    std::uint16_t product,
    std::uint16_t revision) noexcept {
    if (Classify(vendor, product, revision) != Identity::CompatibilityCandidate)
        return std::nullopt;

    return SwitchReports{
        reports::OutputReport{0x00, 0xF8, 0x0A, 0, 0, 0, 0, 0},
        reports::OutputReport{0x00, 0xF8, 0x09, 0x03, 0x01, 0, 0, 0}
    };
}

} // namespace dfgt::native_mode

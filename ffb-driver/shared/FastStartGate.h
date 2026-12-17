#pragma once

namespace dfgt::timing {
// Lab-only policy. An acknowledged stop is evidence of successful host I/O,
// not physical motor state. Consume once; any intervening mutation invalidates.
class FastStartGate final {
public:
    explicit constexpr FastStartGate(bool enabled) noexcept : enabled_(enabled) {}
    constexpr void Invalidate() noexcept { acknowledged_ = false; }
    constexpr void RecordStop(bool successful, bool idle) noexcept {
        acknowledged_ = successful && idle;
    }
    constexpr bool Consume(bool eligible) noexcept {
        const bool allowed = enabled_ && acknowledged_ && eligible;
        acknowledged_ = false;
        return allowed;
    }
private:
    bool enabled_{};
    bool acknowledged_{};
};
}

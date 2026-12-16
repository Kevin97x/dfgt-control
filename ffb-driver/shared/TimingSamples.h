#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace dfgt::timing {
struct Summary {
    std::size_t count{};
    std::uint64_t dropped{};
    double mean{};
    std::int64_t p50{};
    std::int64_t p95{};
    std::int64_t p99{};
    std::int64_t maximum{};
};

// First N valid intervals, in QPC ticks. No allocations or sorting in Add.
// Summary is destructive (sorts samples) and is called only after capture.
template<std::size_t Capacity>
class Samples final {
public:
    static_assert(Capacity > 0);
    void Add(std::int64_t start, std::int64_t end) noexcept {
        if (start < 0 || end < start || count_ == Capacity) {
            ++dropped_;
            return;
        }
        values_[count_++] = end - start;
    }
    Summary Finish() noexcept {
        Summary result{};
        result.count = count_;
        result.dropped = dropped_;
        if (count_ == 0) return result;
        std::sort(values_.begin(), values_.begin() + count_);
        double sum = 0;
        for (std::size_t i = 0; i < count_; ++i)
            sum += static_cast<double>(values_[i]);
        result.mean = sum / static_cast<double>(count_);
        const auto rank = [&](std::size_t percentile) {
            return values_[(count_ * percentile + 99) / 100 - 1];
        };
        result.p50 = rank(50);
        result.p95 = rank(95);
        result.p99 = rank(99);
        result.maximum = values_[count_ - 1];
        return result;
    }
private:
    std::array<std::int64_t, Capacity> values_{};
    std::size_t count_{};
    std::uint64_t dropped_{};
};
} // namespace dfgt::timing

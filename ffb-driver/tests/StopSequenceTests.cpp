#include <array>
#include <cstddef>
#include <iostream>
#include "../shared/StopSequence.h"

int main() {
    using dfgt::reports::OutputReport;
    // Independent wire vectors: order, slot selection and autocenter disable.
    constexpr std::array<OutputReport, 6> expected{{
        {0x00, 0xF3, 0, 0, 0, 0, 0, 0},
        {0x00, 0xF5, 0, 0, 0, 0, 0, 0},
        {0x00, 0x13, 0, 0, 0, 0, 0, 0},
        {0x00, 0x23, 0, 0, 0, 0, 0, 0},
        {0x00, 0x43, 0, 0, 0, 0, 0, 0},
        {0x00, 0x83, 0, 0, 0, 0, 0, 0}
    }};
    const std::array<HRESULT, 6> errors{
        E_FAIL, E_ACCESSDENIED, E_INVALIDARG, E_HANDLE,
        HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED),
        HRESULT_FROM_WIN32(ERROR_TIMEOUT)};
    // Exhaustive success/failure masks, including multiple distinct errors.
    for (unsigned mask = 0; mask < 64; ++mask) {
        std::size_t calls = 0;
        bool orderCorrect = true;
        const auto actual = dfgt::safety::SendStopSequence(
            [&](const OutputReport& report) noexcept -> HRESULT {
                const auto index = calls++;
                if (index >= expected.size()) {
                    orderCorrect = false;
                    return E_UNEXPECTED;
                }
                if (report != expected[index]) orderCorrect = false;
                return (mask & (1u << index)) != 0 ? errors[index] : S_OK;
            });
        HRESULT first = S_OK;
        for (std::size_t index = 0; index < errors.size(); ++index) {
            if ((mask & (1u << index)) != 0) {
                first = errors[index];
                break;
            }
        }
        if (!orderCorrect || calls != expected.size() || actual != first) {
            std::cerr << "Stop sequence failed for mask " << mask << '\n';
            return 1;
        }
    }
    // A non-failing HRESULT is not the first failure.
    std::size_t calls = 0;
    const auto success = dfgt::safety::SendStopSequence(
        [&](const OutputReport&) noexcept -> HRESULT {
            ++calls;
            return S_FALSE;
        });
    if (success != S_OK || calls != expected.size()) return 2;
    std::cout << "Stop sequence: 64 fault masks and success-status case passed\n";
    return 0;
}

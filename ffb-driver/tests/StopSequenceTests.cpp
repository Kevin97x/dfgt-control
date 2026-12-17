#include <array>
#include <cstddef>
#include <iostream>
#include "../shared/StopSequence.h"
#include "../shared/HidIoSafety.h"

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
    // The production HID output boundary uses this exact no-force policy.
    using namespace dfgt::reports;
    using dfgt::safety::AllowedWithoutForce;
    for (const auto& report : expected)
        if (!AllowedWithoutForce(report)) return 3;
    if (!AllowedWithoutForce(Range(900))) return 4;
    for (const auto& report : {Constant(0), Constant(500), Constant(-500),
             Spring(1000, 1000, 0, 0, 1000, 1000),
             Damper(1000, 1000, 1000, 1000),
             Friction(1000, 1000, 1000, 1000), Range(40), Range(540),
             OutputReport{0x01, 0xF3, 0, 0, 0, 0, 0, 0}}) {
        if (AllowedWithoutForce(report)) return 5;
    }
    unsigned writes{};
    auto alternate = [&]() noexcept { ++writes; return E_HANDLE; };
    for (DWORD error : {ERROR_ACCESS_DENIED, ERROR_INVALID_PARAMETER, ERROR_TIMEOUT,
                        ERROR_OPERATION_ABORTED, ERROR_DEVICE_NOT_CONNECTED, ERROR_SUCCESS}) {
        if (dfgt::safety::AfterReportFailure(error, alternate) !=
            HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE) || writes) return 7;
    }
    for (DWORD error : {ERROR_NOT_SUPPORTED, ERROR_INVALID_FUNCTION}) {
        if (dfgt::safety::AfterReportFailure(error, alternate) != E_HANDLE) return 8;
    }
    if (writes != 2) return 9;
    using dfgt::safety::ExactWriteResult;
    if (ExactWriteResult(TRUE, 8, 8, ERROR_ACCESS_DENIED) != S_OK ||
        ExactWriteResult(TRUE, 7, 8, ERROR_SUCCESS) != HRESULT_FROM_WIN32(ERROR_WRITE_FAULT) ||
        ExactWriteResult(TRUE, 0, 8, ERROR_ACCESS_DENIED) != HRESULT_FROM_WIN32(ERROR_WRITE_FAULT) ||
        ExactWriteResult(FALSE, 0, 8, ERROR_DEVICE_NOT_CONNECTED) !=
            HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
        ExactWriteResult(FALSE, 0, 8, ERROR_SUCCESS) !=
            HRESULT_FROM_WIN32(ERROR_GEN_FAILURE)) return 6;
    std::cout << "Stop sequence, no-force report policy and exact-write checks passed\n";
    return 0;
}

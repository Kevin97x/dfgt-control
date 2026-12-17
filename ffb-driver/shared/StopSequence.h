#pragma once

#include <windows.h>
#include "DfgtReports.h"

namespace dfgt::safety {

// The sender may be the real HID transport or an inert test double.
// Never short-circuit: each stop report must be attempted.
template<class Sender>
HRESULT SendStopSequence(Sender&& send) noexcept {
    const std::array reports{
        dfgt::reports::StopAll(),
        dfgt::reports::DisableAutoCenter(),
        dfgt::reports::StopSlotOne(),
        dfgt::reports::StopSlotTwo(),
        dfgt::reports::StopSlotThree(),
        dfgt::reports::StopSlotFour()};
    HRESULT firstFailure = S_OK;
    for (const auto& report : reports) {
        const auto result = send(report);
        if (FAILED(result) && SUCCEEDED(firstFailure)) firstFailure = result;
    }
    return firstFailure;
}

} // namespace dfgt::safety

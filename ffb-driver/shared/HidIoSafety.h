#pragma once

#include <windows.h>
#include "DfgtReports.h"

namespace dfgt::safety {

// Exact allowlist for diagnostic mode. Never treat a zero-magnitude
// effect as a stop: it still programs an effect slot.
inline bool AllowedWithoutForce(const dfgt::reports::OutputReport& report) noexcept {
    using namespace dfgt::reports;
    return report == StopAll() || report == DisableAutoCenter() ||
        report == StopSlotOne() || report == StopSlotTwo() ||
        report == StopSlotThree() || report == StopSlotFour() ||
        report == Range(900);
}

// A failed control transfer may already have reached the device. Only an
// explicit unsupported-function result permits the synchronous alternate.
template<class Write>
HRESULT AfterReportFailure(DWORD error, Write&& alternate) noexcept {
    if (error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED)
        return alternate();
    return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
}

// GetLastError is meaningful only on failure. A successful short write
// is a transfer failure regardless of any stale thread error value.
inline HRESULT ExactWriteResult(BOOL success, DWORD bytes, DWORD expected,
                                DWORD error) noexcept {
    if (!success) return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
    return bytes == expected ? S_OK : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
}

} // namespace dfgt::safety

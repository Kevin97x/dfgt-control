#pragma once
#include <windows.h>
#include <dinput.h>
#include <dinputd.h>
#include <initializer_list>
#include <iterator>

namespace dfgt::tests {
struct EffectValidation {
    DWORD accepted{};
    bool rejectedInvalidPeriodic{};
    bool rejectedInvalidCustom{};
    bool Passed() const noexcept {
        return accepted == 12 && rejectedInvalidPeriodic && rejectedInvalidCustom;
    }
};

// Validate parameter parsing only. NODOWNLOAD never creates or starts an effect.
inline EffectValidation ValidateEffects(IDirectInputEffectDriver* driver) {
    EffectValidation validation{};
    DWORD axis = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(0);
    LONG direction = 1;
    DIEFFECT effect{};
    effect.dwSize = sizeof(effect);
    effect.dwFlags = DIEFF_OBJECTIDS | DIEFF_CARTESIAN;
    effect.dwDuration = 250000;
    effect.dwGain = 10000;
    effect.cAxes = 1;
    effect.rgdwAxes = &axis;
    effect.rglDirection = &direction;
    DWORD handle = 0;

    DICONSTANTFORCE constant{500};
    effect.cbTypeSpecificParams = sizeof(constant);
    effect.lpvTypeSpecificParams = &constant;
    if (SUCCEEDED(driver->DownloadEffect(1, 0, &handle, &effect, DIEP_NODOWNLOAD))) {
        ++validation.accepted;
    }

    DIRAMPFORCE ramp{-500, 500};
    effect.cbTypeSpecificParams = sizeof(ramp);
    effect.lpvTypeSpecificParams = &ramp;
    if (SUCCEEDED(driver->DownloadEffect(1, 1, &handle, &effect, DIEP_NODOWNLOAD))) {
        ++validation.accepted;
    }

    DIPERIODIC periodic{500, 0, 0, 100000};
    effect.cbTypeSpecificParams = sizeof(periodic);
    effect.lpvTypeSpecificParams = &periodic;
    for (DWORD effectId = 2; effectId <= 6; ++effectId) {
        if (SUCCEEDED(driver->DownloadEffect(
                1,
                effectId,
                &handle,
                &effect,
                DIEP_NODOWNLOAD))) {
            ++validation.accepted;
        }
    }
    periodic.dwPeriod = 0;
    validation.rejectedInvalidPeriodic = FAILED(driver->DownloadEffect(
        1,
        3,
        &handle,
        &effect,
        DIEP_NODOWNLOAD));

    DICONDITION condition{};
    condition.lPositiveCoefficient = 1000;
    condition.lNegativeCoefficient = -1000;
    condition.dwPositiveSaturation = 1000;
    condition.dwNegativeSaturation = 1000;
    effect.cbTypeSpecificParams = sizeof(condition);
    effect.lpvTypeSpecificParams = &condition;
    for (const DWORD effectId : {7UL, 8UL, 9UL, 10UL}) {
        if (SUCCEEDED(driver->DownloadEffect(
                1,
                effectId,
                &handle,
                &effect,
                DIEP_NODOWNLOAD))) {
            ++validation.accepted;
        }
    }

    LONG customSamples[]{-500, 0, 500, 0};
    DICUSTOMFORCE custom{};
    custom.cChannels = 1;
    custom.dwSamplePeriod = 10000;
    custom.cSamples = static_cast<DWORD>(std::size(customSamples));
    custom.rglForceData = customSamples;
    effect.dwSamplePeriod = custom.dwSamplePeriod;
    effect.cbTypeSpecificParams = sizeof(custom);
    effect.lpvTypeSpecificParams = &custom;
    if (SUCCEEDED(driver->DownloadEffect(
            1,
            0x100,
            &handle,
            &effect,
            DIEP_NODOWNLOAD))) {
        ++validation.accepted;
    }
    custom.cChannels = 2;
    validation.rejectedInvalidCustom = FAILED(driver->DownloadEffect(
        1,
        0x100,
        &handle,
        &effect,
        DIEP_NODOWNLOAD));

    return validation;
}
}

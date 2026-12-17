// Game-facing DirectInput inventory and explicitly requested input-only
// acquisition. No effect creation, download, start, gain or registry changes.
// The installed runtime may initialize its FFB provider even for input.
#include <windows.h>
#include <dinput.h>
#include <iostream>
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

namespace {
constexpr DWORD kNativeProduct = 0xC29A046D;
constexpr DWORD kCompatibilityProduct = 0xC294046D;
constexpr DWORD kLegacyProduct = 0xC298046D;

bool WheelProduct(DWORD product) noexcept {
    return product == kNativeProduct || product == kCompatibilityProduct ||
        product == kLegacyProduct;
}

struct Inventory {
    std::vector<DIDEVICEINSTANCEW> wheels;
    bool allocationFailed{};
};
BOOL CALLBACK CollectDevice(const DIDEVICEINSTANCEW* instance, void* context) {
    auto& inventory = *static_cast<Inventory*>(context);
    if (!WheelProduct(instance->guidProduct.Data1)) return DIENUM_CONTINUE;
    try {
        inventory.wheels.push_back(*instance);
    } catch (...) {
        inventory.allocationFailed = true;
        return DIENUM_STOP;
    }
    return DIENUM_CONTINUE;
}

struct Objects {
    DWORD axes{}, buttons{}, povs{}, actuators{};
};
BOOL CALLBACK CollectObject(const DIDEVICEOBJECTINSTANCEW* object, void* context) {
    auto& counts = *static_cast<Objects*>(context);
    const auto type = DIDFT_GETTYPE(object->dwType);
    if ((type & DIDFT_AXIS) != 0) ++counts.axes;
    if ((type & DIDFT_BUTTON) != 0) ++counts.buttons;
    if ((type & DIDFT_POV) != 0) ++counts.povs;
    if ((object->dwFlags & DIDOI_FFACTUATOR) != 0) ++counts.actuators;
    return DIENUM_CONTINUE;
}
struct Effects {
    DWORD constant{}, ramp{}, periodic{}, condition{}, custom{}, other{};
};
BOOL CALLBACK CollectEffect(const DIEFFECTINFOW* effect, void* context) {
    auto& counts = *static_cast<Effects*>(context);
    switch (DIEFT_GETTYPE(effect->dwEffType)) {
    case DIEFT_CONSTANTFORCE: ++counts.constant; break;
    case DIEFT_RAMPFORCE: ++counts.ramp; break;
    case DIEFT_PERIODIC: ++counts.periodic; break;
    case DIEFT_CONDITION: ++counts.condition; break;
    case DIEFT_CUSTOMFORCE: ++counts.custom; break;
    default: ++counts.other; break;
    }
    return DIENUM_CONTINUE;
}
template<class T> struct ComPtr {
    T* value{};
    ~ComPtr() { if (value) value->Release(); }
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
};
int Fail(const char* stage, HRESULT result = E_FAIL) {
    std::cerr << stage << " failed: 0x" << std::hex
        << static_cast<unsigned long>(result) << '\n';
    return 1;
}

struct AxisRange {
    LONG minimum{}, maximum{};
    std::int64_t Span() const noexcept {
        return static_cast<std::int64_t>(maximum) - minimum;
    }
};
using Axes = std::array<LONG, 3>;
using Ranges = std::array<AxisRange, 3>;

struct Capture {
    Axes minimum{}, maximum{};
    unsigned samples{}, invalidPov{};
    std::uint32_t buttons{}, pov{};
    void Record(const Axes& axes, std::uint32_t pressed, DWORD hat) noexcept {
        if (!samples) minimum = maximum = axes;
        for (std::size_t i = 0; i < axes.size(); ++i) {
            minimum[i] = std::min(minimum[i], axes[i]);
            maximum[i] = std::max(maximum[i], axes[i]);
        }
        ++samples;
        buttons |= pressed;
        if (LOWORD(hat) == 0xffff) pov |= 1u << 8; // neutral
        else if (hat < 36000 && hat % 4500 == 0) pov |= 1u << (hat / 4500);
        else ++invalidPov;
    }
    std::int64_t Span(std::size_t i) const noexcept {
        return static_cast<std::int64_t>(maximum[i]) - minimum[i];
    }
    bool Valid(const Ranges& ranges) const noexcept {
        if (!samples || invalidPov) return false;
        for (std::size_t i = 0; i < ranges.size(); ++i)
            if (ranges[i].Span() <= 0 || minimum[i] < ranges[i].minimum ||
                maximum[i] > ranges[i].maximum) return false;
        return true;
    }
};

bool IsolatedSweep(const Capture& capture, const Ranges& ranges,
                   std::size_t axis) noexcept {
    if (!capture.Valid(ranges) || axis >= ranges.size()) return false;
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto span = capture.Span(i);
        // Qualification tolerances, not OEM specifications.
        if (i == axis ? span * 100 < ranges[i].Span() * 80 :
            span * 100 > ranges[i].Span() * 5) return false;
    }
    return true;
}
bool Neutral(const Capture& capture, const Ranges& ranges) noexcept {
    if (!capture.Valid(ranges) || capture.buttons || capture.pov != (1u << 8))
        return false;
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto span = ranges[i].Span();
        const auto lo = static_cast<std::int64_t>(capture.minimum[i]) - ranges[i].minimum;
        const auto hi = static_cast<std::int64_t>(capture.maximum[i]) - ranges[i].minimum;
        if (i == 0 ? (lo * 100 < span * 45 || hi * 100 > span * 55) :
            lo * 100 < span * 95) return false;
    }
    return true;
}
bool Controls(const Capture& capture, const Ranges& ranges) noexcept {
    return capture.Valid(ranges) && capture.buttons == 0x1fffffu &&
        (capture.pov & 0x155u) == 0x155u; // four cardinal positions and neutral
}
int InputSelfTest() {
    const Ranges ranges{{{0, 1000}, {0, 1000}, {0, 1000}}};
    Capture neutral;
    neutral.Record({500, 1000, 1000}, 0, 0xffffffffu);
    Capture accelerator;
    accelerator.Record({500, 1000, 1000}, 0, 0xffffffffu);
    accelerator.Record({510, 0, 995}, 0, 0xffffffffu);
    auto coupled = accelerator;
    coupled.Record({500, 1000, 100}, 0, 0xffffffffu);
    Capture buttons;
    for (DWORD i = 0; i < 21; ++i)
        buttons.Record({500, 1000, 1000}, 1u << i, (i % 4) * 9000);
    buttons.Record({500, 1000, 1000}, 0, 0xffffffffu);
    auto invalid = buttons;
    invalid.Record({500, 1000, 1000}, 0, 1234);
    auto outOfRange = accelerator;
    outOfRange.Record({500, -1, 1000}, 0, 0xffffffffu);
    const bool ok = Neutral(neutral, ranges) && IsolatedSweep(accelerator, ranges, 1) &&
        !IsolatedSweep(accelerator, ranges, 2) && !IsolatedSweep(coupled, ranges, 1) &&
        Controls(buttons, ranges) && !Controls(invalid, ranges) &&
        !IsolatedSweep(outOfRange, ranges, 1) && !Capture{}.Valid(ranges);
    return ok ? 0 : Fail("input qualification self-test");
}
struct InputWindow {
    HWND value{};
    ~InputWindow() { if (value) DestroyWindow(value); }
};
struct Acquisition {
    IDirectInputDevice8W* device{};
    ~Acquisition() { if (device) device->Unacquire(); }
};
int CaptureInput(IDirectInputDevice8W* device) {
    // Requires explicit physical-test approval and external motor power off.
    // The local data format and cooperative level are not persisted.
    InputWindow window{CreateWindowExW(0, L"STATIC", L"DFGT input qualification",
        WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr,
        GetModuleHandleW(nullptr), nullptr)};
    if (!window.value) return Fail("input window", HRESULT_FROM_WIN32(GetLastError()));
    auto result = device->SetCooperativeLevel(window.value,
        DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    if (FAILED(result)) return Fail("SetCooperativeLevel", result);
    result = device->SetDataFormat(&c_dfDIJoystick2);
    if (FAILED(result)) return Fail("SetDataFormat", result);
    Ranges ranges{};
    // Windows SDK DIJOFS macros are not constant expressions under MSVC.
    const DWORD offsets[]{DIJOFS_X, DIJOFS_Y, DIJOFS_Z};
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        DIPROPRANGE range{};
        range.diph.dwSize = sizeof(range);
        range.diph.dwHeaderSize = sizeof(range.diph);
        range.diph.dwHow = DIPH_BYOFFSET;
        range.diph.dwObj = offsets[i];
        result = device->GetProperty(DIPROP_RANGE, &range.diph);
        if (FAILED(result)) return Fail("axis range", result);
        ranges[i] = {range.lMin, range.lMax};
        if (ranges[i].Span() <= 0) return Fail("invalid axis range");
    }
    result = device->Acquire();
    if (FAILED(result)) return Fail("Acquire", result);
    Acquisition acquired{device};
    struct Phase { const char* name; const char* instruction; DWORD ms; };
    constexpr Phase phases[]{
        {"neutral", "Center wheel; release pedals and buttons.", 3000},
        {"steering", "Sweep wheel gently left/right, then center. Keep pedals released.", 10000},
        {"accelerator", "Fully press/release accelerator only; keep wheel centered.", 8000},
        {"brake", "Fully press/release brake only; keep wheel centered.", 8000},
        {"buttons-pov", "Press all 21 buttons/dial directions and four D-pad directions, release.", 30000},
        {"final-neutral", "Center wheel; release all controls.", 3000}
    };
    std::array<Capture, std::size(phases)> captures{};
    for (std::size_t i = 0; i < captures.size(); ++i) {
        const auto& phase = phases[i];
        auto& capture = captures[i];
        std::cerr << phase.name << ": " << phase.instruction << " ("
            << phase.ms / 1000 << " s)\n" << std::flush;
        // Allow the owner to prepare for the next measurement.
        Sleep(1500);
        const auto deadline = GetTickCount64() + phase.ms;
        while (GetTickCount64() < deadline) {
            result = device->Poll();
            if (FAILED(result)) return Fail("Poll (no automatic reacquire)", result);
            DIJOYSTATE2 state{};
            result = device->GetDeviceState(sizeof(state), &state);
            if (FAILED(result)) return Fail("GetDeviceState", result);
            std::uint32_t pressed{};
            for (std::size_t j = 0; j < 21; ++j)
                if (state.rgbButtons[j] & 0x80) pressed |= 1u << j;
            capture.Record({state.lX, state.lY, state.lZ}, pressed, state.rgdwPOV[0]);
            Sleep(5);
        }
        if (!capture.Valid(ranges)) return Fail("invalid input capture");
    }
    result = device->Unacquire();
    if (FAILED(result)) return Fail("Unacquire", result);
    acquired.device = nullptr;
    const bool steering = IsolatedSweep(captures[1], ranges, 0);
    const bool accelerator = IsolatedSweep(captures[2], ranges, 1);
    const bool brake = IsolatedSweep(captures[3], ranges, 2);
    const bool controls = Controls(captures[4], ranges);
    const bool neutral = Neutral(captures[0], ranges) && Neutral(captures[5], ranges);
    std::cout << "{\"event\":\"directinput-input-qualification\",\"processBits\":"
        << sizeof(void*) * 8 << ",\"axisRanges\":[";
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        if (i) std::cout << ',';
        std::cout << '[' << ranges[i].minimum << ',' << ranges[i].maximum << ']';
    }
    std::cout << "],\"phases\":[";
    for (std::size_t i = 0; i < captures.size(); ++i) {
        if (i) std::cout << ',';
        const auto& capture = captures[i];
        std::cout << "{\"name\":\"" << phases[i].name << "\",\"samples\":" << capture.samples
            << ",\"axes\":[";
        for (std::size_t j = 0; j < ranges.size(); ++j) {
            if (j) std::cout << ',';
            std::cout << '[' << capture.minimum[j] << ',' << capture.maximum[j] << ']';
        }
        std::cout << "],\"observedButtonMask\":" << capture.buttons
            << ",\"observedPovMask\":" << capture.pov << '}';
    }
    const auto json = [](bool value) { return value ? "true" : "false"; };
    const bool passed = steering && accelerator && brake && controls && neutral;
    std::cout << "],\"steeringSweep\":" << json(steering)
        << ",\"independentAccelerator\":" << json(accelerator)
        << ",\"independentBrake\":" << json(brake)
        << ",\"buttonAndPovCoverage\":" << json(controls)
        << ",\"neutralAndCenter\":" << json(neutral)
        << ",\"passed\":" << json(passed)
        << ",\"acquireCalled\":true,\"effectsCreated\":false,\"effectsStarted\":false"
           ",\"physicalForceMeasured\":false}\n";
    // Incomplete manual coverage is a non-pass, not proof of a driver defect.
    return passed ? 0 : 1;
}

}

int wmain(int argc, wchar_t** argv) {
    const std::wstring_view option = argc == 2 ? argv[1] : L"";
    const bool expectNoWheel = option == L"--expect-no-wheel";
    const bool inspect = option == L"--inspect";
    const bool sample = option == L"--sample-input";
    if (option == L"--self-test") return InputSelfTest();
    if (argc != 2 || (!expectNoWheel && !inspect && !sample)) {
        std::cerr << "usage: DfgtDirectInputInventory --inspect|--expect-no-wheel|--self-test|--sample-input\n";
        return 2;
    }
    if (sample)
        std::cerr << "Input-only acquisition. External motor power must be disconnected; "
                     "no games or other wheel clients. Do not force mechanical stops.\n";
    ComPtr<IDirectInput8W> input;
    auto result = DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION,
        IID_IDirectInput8W, reinterpret_cast<void**>(&input.value), nullptr);
    if (FAILED(result) || !input.value) return Fail("DirectInput8Create", result);
    Inventory inventory;
    result = input.value->EnumDevices(DI8DEVCLASS_GAMECTRL, CollectDevice,
        &inventory, DIEDFL_ATTACHEDONLY);
    if (FAILED(result) || inventory.allocationFailed)
        return Fail("EnumDevices", FAILED(result) ? result : E_OUTOFMEMORY);
    std::cout << "{\"event\":\"directinput-inventory\",\"processBits\":"
        << sizeof(void*) * 8 << ",\"matchingDevices\":" << inventory.wheels.size()
        << "}\n";
    if (expectNoWheel) return inventory.wheels.empty() ? 0 : Fail("hosted no-wheel check");
    if (inventory.wheels.size() != 1) return Fail("requires exactly one matching device");
    const auto& instance = inventory.wheels.front();
    if (instance.guidProduct.Data1 != kNativeProduct)
        return Fail("wheel is not in native mode");

    ComPtr<IDirectInputDevice8W> device;
    result = input.value->CreateDevice(instance.guidInstance, &device.value, nullptr);
    if (FAILED(result) || !device.value) return Fail("CreateDevice", result);
    DIPROPDWORD identity{};
    identity.diph.dwSize = sizeof(identity);
    identity.diph.dwHeaderSize = sizeof(identity.diph);
    identity.diph.dwHow = DIPH_DEVICE;
    result = device.value->GetProperty(DIPROP_VIDPID, &identity.diph);
    if (FAILED(result) || identity.dwData != kNativeProduct)
        return Fail("DIPROP_VIDPID", FAILED(result) ? result : E_FAIL);
    DIDEVCAPS caps{};
    caps.dwSize = sizeof(caps);
    result = device.value->GetCapabilities(&caps);
    if (FAILED(result)) return Fail("GetCapabilities", result);
    Objects objects;
    result = device.value->EnumObjects(CollectObject, &objects, DIDFT_ALL);
    if (FAILED(result)) return Fail("EnumObjects", result);
    Effects effects;
    const bool forceFeedback = (caps.dwFlags & DIDC_FORCEFEEDBACK) != 0;
    if (forceFeedback) {
        result = device.value->EnumEffects(CollectEffect, &effects, DIEFT_ALL);
        if (FAILED(result)) return Fail("EnumEffects", result);
    }
    // Report the installed runtime's actual view, not an assumed list of
    // supported effects. Missing FFB is a useful diagnostic finding.
    std::cout << "{\"event\":\"directinput-capabilities\",\"vendorProduct\":\"046D:C29A\""
        << ",\"processBits\":" << sizeof(void*) * 8
        << ",\"deviceType\":" << caps.dwDevType
        << ",\"axes\":" << caps.dwAxes << ",\"buttons\":" << caps.dwButtons
        << ",\"povs\":" << caps.dwPOVs
        << ",\"enumeratedAxes\":" << objects.axes
        << ",\"enumeratedButtons\":" << objects.buttons
        << ",\"enumeratedPovs\":" << objects.povs
        << ",\"forceActuators\":" << objects.actuators
        << ",\"forceFeedbackAdvertised\":" << (forceFeedback ? "true" : "false")
        << ",\"effectsEnumerated\":" << (forceFeedback ? "true" : "false")
        << ",\"effects\":{\"constant\":" << effects.constant
        << ",\"ramp\":" << effects.ramp << ",\"periodic\":" << effects.periodic
        << ",\"condition\":" << effects.condition << ",\"custom\":" << effects.custom
        << ",\"other\":" << effects.other << "}"
        << ",\"acquireCalled\":false,\"effectsCreated\":false,\"effectsStarted\":false"
        << ",\"physicalForceMeasured\":false}\n";
    if (sample) {
        if (caps.dwAxes != 3 || caps.dwButtons != 21 || caps.dwPOVs != 1 ||
            objects.axes != 3 || objects.buttons != 21 || objects.povs != 1)
            return Fail("unexpected reference input layout");
        return CaptureInput(device.value);
    }
    return 0;
}

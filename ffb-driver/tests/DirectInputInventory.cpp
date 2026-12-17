// Read-only game-facing DirectInput inventory. No Acquire, effect creation,
// download, start, gain changes, registry writes or installation.
#include <windows.h>
#include <dinput.h>
#include <iostream>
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
}

int wmain(int argc, wchar_t** argv) {
    const std::wstring_view option = argc == 2 ? argv[1] : L"";
    const bool expectNoWheel = option == L"--expect-no-wheel";
    const bool inspect = option == L"--inspect";
    if (argc != 2 || (!expectNoWheel && !inspect)) {
        std::cerr << "usage: DfgtDirectInputInventory --inspect|--expect-no-wheel\n";
        return 2;
    }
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
    return 0;
}

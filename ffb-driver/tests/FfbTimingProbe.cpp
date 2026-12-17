// Explicit motor-power-disconnected lab only. Uses the unregistered sibling
// lab DLL, which is compiled to connect only to the isolated timing endpoint.
#include <windows.h>
#include <dinput.h>
#include <dinputd.h>
#include <iostream>
#include <iomanip>
#include <string>
#include <string_view>
#include "../shared/NativeDeviceDiscovery.h"
#include "../shared/TimingSamples.h"
#include "EffectValidation.h"

namespace {
constexpr GUID kProviderClass{
    0x806a045d, 0xe7e8, 0x491e, {0xa6, 0x07, 0x31, 0x49, 0x5a, 0x7b, 0xf4, 0xa3}};
using GetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
using CanUnloadNowFn = HRESULT(STDAPICALLTYPE*)();
constexpr unsigned kWarmup = 3;
constexpr unsigned kSamples = 30;
constexpr DWORD kIdleMs = 5000;

std::uint64_t FileTicks(const FILETIME& time) noexcept {
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

struct CpuSample {
    std::uint64_t cpu100ns{};
    ULONG64 cycles{};
};
bool CaptureCpu(CpuSample& out) noexcept {
    FILETIME creation{}, exit{}, kernel{}, user{};
    return GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user) &&
        QueryProcessCycleTime(GetCurrentProcess(), &out.cycles) &&
        ((out.cpu100ns = FileTicks(kernel) + FileTicks(user)), true);
}

struct Module {
    HMODULE value{};
    ~Module() { if (value) FreeLibrary(value); }
};
template<class T> struct ComPtr {
    T* value{};
    ~ComPtr() { Reset(); }
    void Reset() { if (value) { value->Release(); value = nullptr; } }
};
std::wstring SiblingDll() {
    std::wstring path(32768, L'\0');
    const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (count == 0 || count >= path.size()) return {};
    path.resize(count);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return path.substr(0, slash + 1) + L"DfgtDirectInputFfbTimingLab.dll";
}
int Fail(const char* stage, HRESULT result = E_FAIL) {
    std::cerr << stage << " failed: 0x" << std::hex
        << static_cast<unsigned long>(result) << '\n';
    return 1;
}
std::int64_t Now() {
    LARGE_INTEGER tick{};
    return QueryPerformanceCounter(&tick) ? tick.QuadPart : -1;
}
void Print(const char* name, const dfgt::timing::Summary& stats, double scale) {
    std::cout << ",\"" << name << "\":{\"count\":" << stats.count
        << ",\"dropped\":" << stats.dropped << ",\"meanMs\":" << stats.mean * scale
        << ",\"p50Ms\":" << static_cast<double>(stats.p50) * scale
        << ",\"p95Ms\":" << static_cast<double>(stats.p95) * scale
        << ",\"p99Ms\":" << static_cast<double>(stats.p99) * scale
        << ",\"maxMs\":" << static_cast<double>(stats.maximum) * scale << "}";
}
}

int wmain(int argc, wchar_t** argv) {
    const std::wstring_view option = argc == 2 ? argv[1] : L"";
    const bool fastStart = option == L"--run-fast-start";
    const bool idleScheduler = option == L"--scheduler-idle";
    const bool schedulerTest = idleScheduler || option == L"--scheduler-baseline";
    if (argc != 2 || (!fastStart && !schedulerTest && option != L"--run")) {
        std::cerr << "usage: DfgtFfbTimingProbe --run|--run-fast-start|--scheduler-baseline|--scheduler-idle (external motor power disconnected)\n";
        return 2;
    }
    // Process-local opt-in, explicitly disabled in baseline even if inherited.
    if (!SetEnvironmentVariableW(L"DFGT_TIMING_FAST_START", fastStart ? L"1" : L"0") ||
        !SetEnvironmentVariableW(L"DFGT_TIMING_IDLE_SCHEDULER", idleScheduler ? L"1" : L"0"))
        return Fail("lab mode selection", HRESULT_FROM_WIN32(GetLastError()));
    using namespace dfgt::native_mode;
    std::vector<Candidate> wheels;
    ReferenceProfile profile{};
    if (!Scan(wheels) || wheels.size() != 1 || wheels[0].pid != 0xC29A ||
        !ReadProfile(wheels[0], profile) || !IsReferenceNative(profile))
        return Fail("unique native reference wheel");

    const auto path = SiblingDll();
    if (path.empty()) return Fail("lab DLL path");
    Module dll{LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)};
    if (!dll.value) return Fail("lab DLL load", HRESULT_FROM_WIN32(GetLastError()));
    const auto getClass = reinterpret_cast<GetClassObjectFn>(GetProcAddress(dll.value, "DllGetClassObject"));
    const auto canUnload = reinterpret_cast<CanUnloadNowFn>(GetProcAddress(dll.value, "DllCanUnloadNow"));
    if (!getClass || !canUnload) return Fail("lab DLL exports");
    ComPtr<IClassFactory> factory;
    auto result = getClass(kProviderClass, IID_IClassFactory, reinterpret_cast<void**>(&factory.value));
    if (FAILED(result) || !factory.value) return Fail("class factory", result);
    ComPtr<IDirectInputEffectDriver> driver;
    result = factory.value->CreateInstance(nullptr, IID_IDirectInputEffectDriver,
        reinterpret_cast<void**>(&driver.value));
    factory.Reset();
    if (FAILED(result) || !driver.value) return Fail("provider activation", result);

    LARGE_INTEGER frequency{};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0)
        return Fail("QPC frequency");
    DIHIDFFINITINFO init{};
    init.dwSize = sizeof(init);
    init.pwszDeviceInterface = wheels[0].path.data();
    result = driver.value->DeviceID(0x0800, 1, TRUE, 0, &init);
    if (FAILED(result)) return Fail("isolated broker DeviceID", result);
    const auto validation = dfgt::tests::ValidateEffects(driver.value);
    if (!validation.Passed()) {
        std::cerr << "Effect parameter validation: accepted=" << validation.accepted
            << ", invalidPeriodicRejected=" << validation.rejectedInvalidPeriodic
            << ", invalidCustomRejected=" << validation.rejectedInvalidCustom << '\n';
        driver.value->SendForceFeedbackCommand(1, DISFFC_STOPALL);
        driver.value->DeviceID(0x0800, 1, FALSE, 0, &init);
        return Fail("effect parameter validation");
    }
    DWORD axis = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(0);
    LONG direction = 1;
    DICONSTANTFORCE constant{500};
    DIEFFECT effect{};
    effect.dwSize = sizeof(effect);
    effect.dwFlags = DIEFF_OBJECTIDS | DIEFF_CARTESIAN;
    effect.dwDuration = 250000; // finite logical effect; no physical force output
    effect.dwGain = 10000;
    effect.cAxes = 1;
    effect.rgdwAxes = &axis;
    effect.rglDirection = &direction;
    effect.cbTypeSpecificParams = sizeof(constant);
    effect.lpvTypeSpecificParams = &constant;
    DWORD handle = 0;
    result = driver.value->DownloadEffect(1, 0, &handle, &effect, 0);
    if (schedulerTest) {
        CpuSample before{}, after{};
        DWORD status = 0;
        double idleSeconds = 0;
        double expirationMs = 0;
        if (SUCCEEDED(result))
            result = driver.value->GetEffectStatus(1, handle, &status);
        if (SUCCEEDED(result) && (status != 0 || !CaptureCpu(before)))
            result = E_FAIL;
        const auto idleStart = Now();
        if (SUCCEEDED(result)) {
            Sleep(kIdleMs);
            const auto idleEnd = Now();
            if (!CaptureCpu(after) || idleStart < 0 || idleEnd <= idleStart ||
                after.cpu100ns < before.cpu100ns || after.cycles < before.cycles)
                result = E_FAIL;
            else
                idleSeconds = static_cast<double>(idleEnd - idleStart) /
                    static_cast<double>(frequency.QuadPart);
        }
        // Verify that the idle worker wakes for a finite effect and that the
        // normal timer expires it without an explicit StopEffect.
        const auto started = Now();
        if (SUCCEEDED(result)) result = driver.value->StartEffect(1, handle, 0, 1);
        if (SUCCEEDED(result)) {
            result = driver.value->GetEffectStatus(1, handle, &status);
            if (SUCCEEDED(result) && !(status & DIEGES_PLAYING)) result = E_FAIL;
        }
        const auto deadline = GetTickCount64() + 2000;
        while (SUCCEEDED(result) && (status & DIEGES_PLAYING)) {
            if (GetTickCount64() >= deadline) { result = E_FAIL; break; }
            Sleep(5);
            result = driver.value->GetEffectStatus(1, handle, &status);
        }
        const auto expired = Now();
        if (SUCCEEDED(result)) {
            if (started < 0 || expired <= started) result = E_FAIL;
            else {
                expirationMs = static_cast<double>(expired - started) * 1000.0 /
                    static_cast<double>(frequency.QuadPart);
                // Reject premature completion, allowing for measurement
                // granularity. This is not a real-time expiry bound.
                if (expirationMs < 245.0 || expirationMs > 2000.0) result = E_FAIL;
            }
        }
        const auto cleanup = [&](HRESULT hr) {
            if (SUCCEEDED(result) && FAILED(hr)) result = hr;
        };
        cleanup(driver.value->SendForceFeedbackCommand(1, DISFFC_STOPALL));
        if (handle) cleanup(driver.value->DestroyEffect(1, handle));
        cleanup(driver.value->DeviceID(0x0800, 1, FALSE, 0, &init));
        driver.Reset();
        if (FAILED(result)) return Fail("idle scheduler/expiry or cleanup", result);
        if (canUnload() != S_OK) return Fail("provider unload");
        const auto cpuMs = static_cast<double>(after.cpu100ns - before.cpu100ns) / 10000.0;
        std::cout << std::fixed << std::setprecision(6)
            << "{\"measurement\":\"isolated-provider-idle-scheduler\",\"processBits\":"
            << sizeof(void*) * 8 << ",\"idleSchedulerRequested\":"
            << (idleScheduler ? "true" : "false")
            << ",\"idleSeconds\":" << idleSeconds << ",\"idleCpuMs\":" << cpuMs
            << ",\"idleCpuPercentOfOneCore\":" << cpuMs / (idleSeconds * 10.0)
            << ",\"idleProcessCycles\":" << after.cycles - before.cycles
            << ",\"logicalEffectDurationMs\":250,\"observedExpirationMs\":" << expirationMs
            << ",\"validatedEffects\":" << validation.accepted
            << ",\"rejectedInvalidPeriodic\":true,\"rejectedInvalidCustom\":true"
            << ",\"physicalForceMeasured\":false,\"canUnload\":true}\n";
        return 0;
    }
    dfgt::timing::Samples<kSamples> starts, stops;
    for (unsigned i = 0; SUCCEEDED(result) && i < kWarmup + kSamples; ++i) {
        const auto start = Now();
        result = driver.value->StartEffect(1, handle, 0, 1);
        const auto started = Now();
        if (FAILED(result)) break;
        result = driver.value->StopEffect(1, handle);
        const auto stopped = Now();
        if (FAILED(result)) break;
        if (i >= kWarmup) {
            starts.Add(start, started);
            stops.Add(started, stopped);
        }
    }
    const auto cleanup = [&](HRESULT hr) { if (SUCCEEDED(result) && FAILED(hr)) result = hr; };
    cleanup(driver.value->SendForceFeedbackCommand(1, DISFFC_STOPALL));
    if (handle) cleanup(driver.value->DestroyEffect(1, handle));
    cleanup(driver.value->DeviceID(0x0800, 1, FALSE, 0, &init));
    driver.Reset();
    if (FAILED(result)) return Fail("timing cycle or cleanup", result);
    if (canUnload() != S_OK) return Fail("provider unload");
    const auto startStats = starts.Finish();
    const auto stopStats = stops.Finish();
    if (startStats.count != kSamples || stopStats.count != kSamples ||
        startStats.dropped || stopStats.dropped) return Fail("incomplete timing capture");
    const auto scale = 1000.0 / static_cast<double>(frequency.QuadPart);
    std::cout << std::fixed << std::setprecision(6)
        << "{\"measurement\":\"isolated-provider-broker-no-force\",\"processBits\":"
        << sizeof(void*) * 8 << ",\"warmup\":" << kWarmup
        << ",\"fastStartRequested\":" << (fastStart ? "true" : "false");
    Print("startEffectCall", startStats, scale);
    Print("stopEffectCall", stopStats, scale);
    std::cout << ",\"validatedEffects\":" << validation.accepted
        << ",\"rejectedInvalidPeriodic\":true,\"rejectedInvalidCustom\":true"
        << ",\"physicalForceMeasured\":false,\"canUnload\":true}\n";
    return 0;
}

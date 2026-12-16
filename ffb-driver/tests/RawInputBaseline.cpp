// Read-only application-visible input baseline. No HID output, DirectInput
// acquisition, device configuration, driver installation or force commands.
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <locale>
#include <numeric>
#include <string_view>
#include <vector>

namespace {
constexpr std::size_t kMaxIntervals = 200000;
constexpr DWORD kDurationMs = 20000;

double Percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    const auto rank = static_cast<std::size_t>(
        std::ceil(p * static_cast<double>(sorted.size())));
    return sorted[std::max<std::size_t>(1, rank) - 1];
}

struct Capture {
    HANDLE device{};
    LARGE_INTEGER frequency{};
    LARGE_INTEGER previous{};
    std::uint64_t messages{};
    std::uint64_t reports{};
    std::uint64_t batchedMessages{};
    std::uint64_t errors{};
    bool removed{};
    bool overflow{};
    std::vector<double> intervals;
    alignas(RAWINPUT) std::array<std::byte, 65536> buffer{};
};

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* capture = reinterpret_cast<Capture*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (capture && message == WM_INPUT_DEVICE_CHANGE &&
        wparam == GIDC_REMOVAL && reinterpret_cast<HANDLE>(lparam) == capture->device) {
        capture->removed = true;
    }
    if (capture && message == WM_INPUT) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        UINT bytes = static_cast<UINT>(capture->buffer.size());
        const UINT result = GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam),
            RID_INPUT, capture->buffer.data(), &bytes, sizeof(RAWINPUTHEADER));
        if (result == static_cast<UINT>(-1) || result < sizeof(RAWINPUTHEADER)) {
            ++capture->errors;
        } else {
            const auto* input = reinterpret_cast<const RAWINPUT*>(capture->buffer.data());
            if (input->header.hDevice == capture->device) {
                if (input->header.dwType != RIM_TYPEHID ||
                    result < offsetof(RAWINPUT, data) + offsetof(RAWHID, bRawData) ||
                    input->data.hid.dwCount == 0 || input->data.hid.dwSizeHid == 0 ||
                    static_cast<std::uint64_t>(input->data.hid.dwCount) *
                        input->data.hid.dwSizeHid >
                        result - offsetof(RAWINPUT, data) - offsetof(RAWHID, bRawData)) {
                    ++capture->errors;
                } else {
                    if (capture->messages != 0) {
                        if (capture->intervals.size() < kMaxIntervals) {
                            capture->intervals.push_back(
                                static_cast<double>(now.QuadPart - capture->previous.QuadPart) *
                                1000.0 / static_cast<double>(capture->frequency.QuadPart));
                        } else {
                            capture->overflow = true;
                        }
                    }
                    capture->previous = now;
                    ++capture->messages;
                    capture->reports += input->data.hid.dwCount;
                    if (input->data.hid.dwCount > 1) ++capture->batchedMessages;
                }
            }
        }
        // Required foreground WM_INPUT cleanup; also harmless for sink input.
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

std::uint64_t FileTimeTicks(const FILETIME& time) {
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

int Fail(const char* reason) {
    std::cerr << reason << '\n';
    return 1;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--self-test") {
        const std::vector<double> samples{1.0, 2.0, 3.0, 4.0, 5.0};
        return Percentile(samples, 0.5) == 3.0 &&
            Percentile(samples, 0.95) == 5.0 &&
            Percentile(samples, 0.99) == 5.0 &&
            Percentile({}, 0.5) == 0.0 ? 0 : 1;
    }
    if (argc != 1) return Fail("Usage: DfgtRawInputBaseline.exe");
    std::cout.imbue(std::locale::classic());
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 ||
        count == 0) return Fail("Raw Input device enumeration failed.");
    std::vector<RAWINPUTDEVICELIST> devices(count);
    const UINT found = GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (found == static_cast<UINT>(-1) || found > devices.size()) {
        return Fail("Device list changed; rerun the benchmark.");
    }
    Capture capture{};
    USHORT page = 0, usage = 0;
    unsigned matches = 0;
    for (UINT i = 0; i < found; ++i) {
        if (devices[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        if (GetRawInputDeviceInfoW(devices[i].hDevice, RIDI_DEVICEINFO, &info, &size) ==
            static_cast<UINT>(-1)) {
            return Fail("Cannot inspect a Raw Input HID identity; rerun.");
        }
        if (info.dwType == RIM_TYPEHID && info.hid.dwVendorId == 0x046D &&
            info.hid.dwProductId == 0xC29A && info.hid.usUsagePage == 1 &&
            (info.hid.usUsage == 4 || info.hid.usUsage == 5 || info.hid.usUsage == 8)) {
            ++matches;
            capture.device = devices[i].hDevice;
            page = info.hid.usUsagePage;
            usage = info.hid.usUsage;
        }
    }
    if (matches != 1) return Fail("Expected one native 046D:C29A joystick/gamepad collection. No measurement made.");
    if (!QueryPerformanceFrequency(&capture.frequency) || capture.frequency.QuadPart <= 0) {
        return Fail("High-resolution timing unavailable.");
    }
    capture.intervals.reserve(kMaxIntervals);
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = WindowProc;
    cls.lpszClassName = L"DfgtRawInputBaseline";
    if (!RegisterClassW(&cls)) return Fail("Cannot register measurement window.");
    const auto window = CreateWindowExW(0, cls.lpszClassName, L"", 0,
        0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, &capture);
    if (!window) return Fail("Cannot create measurement window.");
    RAWINPUTDEVICE registration{page, usage, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window};
    if (!RegisterRawInputDevices(&registration, 1, sizeof(registration))) {
        DestroyWindow(window);
        return Fail("Cannot subscribe to shared Raw Input.");
    }

    FILETIME creation{}, exit{}, kernelStart{}, userStart{}, kernelEnd{}, userEnd{};
    const auto process = GetCurrentProcess();
    if (!GetProcessTimes(process, &creation, &exit, &kernelStart, &userStart)) {
        DestroyWindow(window);
        return Fail("Cannot read benchmark process CPU time.");
    }
    std::cerr << "20-second read-only measurement. Move the wheel gently left/right; do not force the stops.\n";
    LARGE_INTEGER start{}, end{};
    QueryPerformanceCounter(&start);
    const ULONGLONG deadline = GetTickCount64() + kDurationMs;
    bool aborted = false;
    while (!capture.removed && !capture.overflow && !aborted) {
        const auto now = GetTickCount64();
        if (now >= deadline) break;
        const auto wait = MsgWaitForMultipleObjectsEx(0, nullptr,
            static_cast<DWORD>(deadline - now), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wait == WAIT_FAILED) { aborted = true; break; }
        MSG msg{};
        while (GetTickCount64() < deadline && !capture.removed && !capture.overflow &&
            PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { aborted = true; break; }
            DispatchMessageW(&msg);
        }
    }
    QueryPerformanceCounter(&end);
    const bool cpuOk = GetProcessTimes(process, &creation, &exit, &kernelEnd, &userEnd) != FALSE;
    DestroyWindow(window);
    if (aborted || capture.removed || capture.overflow || capture.errors != 0 || !cpuOk) {
        return Fail("Incomplete or invalid capture; do not use as a baseline.");
    }
    if (capture.intervals.empty()) return Fail("Insufficient native Raw Input messages. No baseline produced.");
    const double seconds = static_cast<double>(end.QuadPart - start.QuadPart) /
        static_cast<double>(capture.frequency.QuadPart);
    if (seconds <= 0.0) return Fail("Invalid measurement duration.");
    std::sort(capture.intervals.begin(), capture.intervals.end());
    const auto mean = std::accumulate(capture.intervals.begin(), capture.intervals.end(), 0.0) /
        static_cast<double>(capture.intervals.size());
    const auto cpuTicks = FileTimeTicks(kernelEnd) - FileTimeTicks(kernelStart) +
        FileTimeTicks(userEnd) - FileTimeTicks(userStart);
    std::cout << std::fixed << std::setprecision(3)
        << "{\n  \"schemaVersion\": 1,\n"
        << "  \"measurement\": \"application-visible-raw-input\",\n"
        << "  \"vendorProduct\": \"046D:C29A\",\n"
        << "  \"usagePage\": " << page << ",\n"
        << "  \"usage\": " << usage << ",\n"
        << "  \"seconds\": " << seconds << ",\n"
        << "  \"messages\": " << capture.messages << ",\n"
        << "  \"reports\": " << capture.reports << ",\n"
        << "  \"batchedMessages\": " << capture.batchedMessages << ",\n"
        << "  \"reportsPerSecond\": " << static_cast<double>(capture.reports) / seconds << ",\n"
        << "  \"intervalSampleCount\": " << capture.intervals.size() << ",\n"
        << "  \"messageIntervalMs\": {\"mean\": " << mean
        << ", \"p50\": " << Percentile(capture.intervals, 0.5)
        << ", \"p95\": " << Percentile(capture.intervals, 0.95)
        << ", \"p99\": " << Percentile(capture.intervals, 0.99)
        << ", \"max\": " << capture.intervals.back() << "},\n"
        << "  \"benchmarkCpuPercentOfOneCore\": "
        << static_cast<double>(cpuTicks) / 10000000.0 / seconds * 100.0 << ",\n"
        << "  \"physicalLatencyMeasured\": false,\n"
        << "  \"forceFeedbackMeasured\": false\n}\n";
    return 0;
}

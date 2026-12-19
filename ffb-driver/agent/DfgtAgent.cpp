#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <winrt/base.h>

#include "resource.h"
#include "ControlClient.h"
#include "BrokerSafetyGate.h"
#include "DeviceDiscovery.h"
#include <string_view>
#include "ProfileStore.h"

namespace {

constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kForegroundChanged = WM_APP + 2;
constexpr UINT_PTR kForegroundTimer = 1;
constexpr UINT_PTR kMaintenanceTimer = 2;
constexpr UINT kMenuOpen = 1001;
constexpr UINT kMenuEmergencyStop = 1002;
constexpr UINT kMenuExit = 1003;
constexpr UINT kMenuPark = 1004;
constexpr UINT kMenuReconnect = 1005;
constexpr wchar_t kWindowClass[] = L"DfgtControl.Agent.Window";

std::wstring ModuleDirectory() {
    std::wstring buffer(32768, L'\0');
    const auto length = GetModuleFileNameW(
        nullptr,
        buffer.data(),
        static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return {};
    buffer.resize(length);
    return std::filesystem::path(buffer).parent_path().wstring();
}

std::wstring ForegroundExecutable() {
    const auto window = GetForegroundWindow();
    if (window == nullptr) return {};
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    if (processId == 0) return {};
    const auto process = OpenProcess(
        PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        processId);
    if (process == nullptr) return {};
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const auto ok = QueryFullProcessImageNameW(
        process,
        0,
        path.data(),
        &size);
    CloseHandle(process);
    if (!ok) return {};
    path.resize(size);
    std::ranges::transform(
        path,
        path.begin(),
        [](wchar_t value) {
            return static_cast<wchar_t>(towlower(value));
        });
    return path;
}

class AgentApp final {
public:
    int Run(HINSTANCE instance) {
        instance_ = instance;
        if (!InitialiseWindow()) return 10;
        InitialiseControl();
        hook_ = SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND,
            EVENT_SYSTEM_FOREGROUND,
            nullptr,
            &AgentApp::ForegroundHook,
            0,
            0,
                WINEVENT_OUTOFCONTEXT |
                WINEVENT_SKIPOWNPROCESS);
        SetTimer(window_, kMaintenanceTimer, 2000, nullptr);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Shutdown();
        return static_cast<int>(message.wParam);
    }

private:
    bool InitialiseWindow() {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.hInstance = instance_;
        windowClass.lpfnWndProc = &AgentApp::WindowProcedure;
        windowClass.lpszClassName = kWindowClass;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassExW(&windowClass) &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        window_ = CreateWindowExW(
            0,
            kWindowClass,
            L"DFGT Control Agent",
            0,
            0,
            0,
            0,
            0,
            nullptr,
            nullptr,
            instance_,
            this);
        if (window_ == nullptr) return false;

        tray_.cbSize = sizeof(tray_);
        tray_.hWnd = window_;
        tray_.uID = 1;
        tray_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP |
            NIF_SHOWTIP;
        tray_.uCallbackMessage = kTrayMessage;
        tray_.hIcon = static_cast<HICON>(LoadImageW(
            instance_, MAKEINTRESOURCEW(IDI_DFGT_CONTROL), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
            LR_SHARED));
        if (tray_.hIcon == nullptr) {
            tray_.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_DFGT_CONTROL));
        }
        if (tray_.hIcon == nullptr) return false;
        wcscpy_s(tray_.szTip, L"DFGT Control - starting");
        if (Shell_NotifyIconW(NIM_ADD, &tray_) != TRUE) {
            return false;
        }
        tray_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &tray_);
        return true;
    }

    bool InitialiseControl() {
        if (!ReloadProfiles()) {
            store_.QuarantineInvalid();
            profiles_.push_back(
                dfgt::agent::ProfileStore::DesktopProfile());
            store_.Save(profiles_);
        }
        return ConnectDevice();
    }

    bool ReloadProfiles() {
        std::vector<dfgt::agent::ProfileModel> loaded;
        if (!store_.Load(loaded) || loaded.empty()) return false;
        profiles_ = std::move(loaded);
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (GetFileAttributesExW(
                store_.Path().c_str(),
                GetFileExInfoStandard,
                &attributes)) {
            profileWriteTime_ = attributes.ftLastWriteTime;
        }
        return true;
    }

    void BlockAutomation(const wchar_t* message) {
        safetyGate_.Block();
        activeProfile_.clear();
        UpdateTray(message);
    }

    bool ConnectDevice() {
        if (FAILED(EnsureBroker())) {
            BlockAutomation(L"DFGT Control - broker unavailable; automation blocked");
            return false;
        }
        dfgt::ipc::control::Status status{};
        if (FAILED(control_.GetStatus(status)) ||
            status.state == dfgt::ipc::control::DeviceState::Faulted ||
            status.state == dfgt::ipc::control::DeviceState::FailSafe) {
            BlockAutomation(L"DFGT Control - broker fault; automation blocked");
            return false;
        }
        if (!safetyGate_.MarkReady()) return false;
        return DiscoverAndAttach();
    }

    bool DiscoverAndAttach() {
        using dfgt::native_mode::DiscoveryDecision;
        auto discovery = dfgt::agent::DiscoverWheel();
        switch (discovery.decision) {
        case DiscoveryDecision::Missing:
            UpdateTray(L"DFGT Control - wheel disconnected");
            return true;
        case DiscoveryDecision::SwitchCandidate: {
            if (!labNativeSwitch_) {
                UpdateTray(L"DFGT Control - compatibility mode; native mode required");
                return true;
            }
            dfgt::ipc::control::Status status{};
            if (FAILED(control_.GetStatus(status)) ||
                status.state != dfgt::ipc::control::DeviceState::Disconnected ||
                status.connected || status.ffbClientConnected ||
                !safetyGate_.AllowNativeSwitch(true, true)) {
                BlockAutomation(L"DFGT Control - native switch refused; automation blocked");
                return false;
            }
            UpdateTray(L"DFGT Control - lab native switch in progress");
            // Broker serializes verification, both reports and native open
            // against its FFB endpoint. The agent no longer writes to HID.
            if (FAILED(control_.InitializeNative(discovery.path))) {
                BlockAutomation(L"DFGT Control - native initialization failed; automation blocked");
                return false;
            }
            if (FAILED(control_.GetStatus(status)) || !status.connected ||
                status.state == dfgt::ipc::control::DeviceState::Faulted ||
                status.state == dfgt::ipc::control::DeviceState::FailSafe) {
                BlockAutomation(L"DFGT Control - post-switch status failed; automation blocked");
                return false;
            }
            attached_ = true;
            ApplyForegroundProfile();
            return safetyGate_.AllowsProfiles();
        }
        case DiscoveryDecision::Ambiguous:
            UpdateTray(L"DFGT Control - multiple wheel interfaces; not attached");
            return true;
        case DiscoveryDecision::Unsupported:
            UpdateTray(L"DFGT Control - unsupported wheel profile");
            return true;
        case DiscoveryDecision::Unavailable:
            UpdateTray(L"DFGT Control - wheel discovery unavailable");
            return true;
        case DiscoveryDecision::NativeReady:
            break;
        }
        if (FAILED(control_.AttachDevice(discovery.path))) {
            BlockAutomation(L"DFGT Control - attach failed; automation blocked");
            return false;
        }
        attached_ = true;
        ApplyForegroundProfile();
        return safetyGate_.AllowsProfiles();
    }

    void MaintainConnectionAndProfiles() {
        if (!safetyGate_.AllowsProfiles()) return;
        dfgt::ipc::control::Status status{};
        if (FAILED(control_.GetStatus(status))) {
            control_.Close();
            BlockAutomation(L"DFGT Control - broker lost; automatic restart blocked");
            return;
        }
        if (status.state == dfgt::ipc::control::DeviceState::Faulted ||
            status.state == dfgt::ipc::control::DeviceState::FailSafe) {
            BlockAutomation(L"DFGT Control - broker fault; automation blocked");
            return;
        }
        // Only wait for a first attachment. Never recover an established
        // session automatically after the broker reports a disconnect.
        if (attached_ && !status.connected) {
            BlockAutomation(L"DFGT Control - wheel lost; automation blocked");
            return;
        }
        if (paused_) return;
        if (!attached_) {
            DiscoverAndAttach();
            if (!attached_ || !safetyGate_.AllowsProfiles()) return;
        }
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (GetFileAttributesExW(
                store_.Path().c_str(),
                GetFileExInfoStandard,
                &attributes) &&
            CompareFileTime(
                &attributes.ftLastWriteTime,
                &profileWriteTime_) != 0 &&
            ReloadProfiles()) {
            activeProfile_.clear();
            ApplyForegroundProfile();
        } else if (profileDeferred_) {
            ApplyForegroundProfile();
        }
    }

    HRESULT EnsureBroker() {
        if (!safetyGate_.BeginStartup())
            return HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED);
        auto result = control_.Connect();
        if (SUCCEEDED(result)) return result;
        // Lab runs require a manually started broker; do not silently launch one.
        if (labNativeSwitch_ || !safetyGate_.AllowLaunch(result)) return result;
        const auto broker =
            ModuleDirectory() + L"\\DfgtFfbBroker.exe";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        std::wstring command = L"\"" + broker + L"\" --agent-owned";
        if (!CreateProcessW(
                broker.c_str(),
                command.data(),
                nullptr,
                nullptr,
                FALSE,
                CREATE_NO_WINDOW,
                nullptr,
                nullptr,
                &startup,
                &process)) {
            return HRESULT_FROM_WIN32(GetLastError());
        }
        CloseHandle(process.hThread);
        winrt::handle launched(process.hProcess);
        const auto deadline = GetTickCount64() + 3000;
        do {
            if (WaitForSingleObject(launched.get(), 100) != WAIT_TIMEOUT)
                return HRESULT_FROM_WIN32(ERROR_PROCESS_ABORTED);
            result = control_.Connect(process.dwProcessId);
            if (SUCCEEDED(result)) return result;
        } while (GetTickCount64() < deadline);
        return result;
    }

    void ApplyProfile(
        const dfgt::agent::ProfileModel& profile) {
        if (!attached_ || !safetyGate_.AllowsProfiles()) return;
        const auto result = control_.ApplyProfile(profile.hardware);
        if (result == S_FALSE) {
            profileDeferred_ = true;
            UpdateTray(L"DFGT Control - profile change pending idle output");
            return;
        }
        if (FAILED(result)) {
            BlockAutomation(L"DFGT Control - profile failed; automation blocked");
            return;
        }
        activeProfile_ = profile.hardware.id;
        UpdateTray(
            L"DFGT Control - " + profile.name);
    }

    void ApplyForegroundProfile() {
        if (!attached_ || !safetyGate_.AllowsProfiles() || profiles_.empty()) return;
        const auto executable = ForegroundExecutable();
        const auto match = std::ranges::find_if(
            profiles_,
            [&executable](const auto& profile) {
                if (profile.executablePath.empty()) return false;
                auto configured = profile.executablePath;
                std::ranges::transform(
                    configured,
                    configured.begin(),
                    [](wchar_t value) {
                        return static_cast<wchar_t>(towlower(value));
                    });
                return configured == executable;
            });
        const auto& profile = match == profiles_.end()
            ? profiles_.front()
            : *match;
        const bool pending = profileDeferred_;
        profileDeferred_ = false;
        if (activeProfile_ != profile.hardware.id) {
            ApplyProfile(profile);
        } else if (pending) {
            UpdateTray(L"DFGT Control - " + profile.name);
        }
    }

    void ShowRecoveryInstructions() {
        MessageBoxW(window_,
            L"Automatic operation is blocked. Close all games and disconnect "
            L"external motor power before investigating. Do not reconnect or "
            L"restart the software until the cause is understood. A broker fault "
            L"or emergency stop cannot be reset from this menu.",
            L"DFGT Control - recovery required", MB_OK | MB_ICONWARNING);
    }

    void ParkWheel() {
        if (!safetyGate_.AllowsProfiles()) {
            ShowRecoveryInstructions();
            return;
        }
        const auto result = control_.ParkWheel();
        if (result == HRESULT_FROM_WIN32(ERROR_BUSY)) {
            MessageBoxW(window_, L"Close the game before disconnecting the wheel.",
                L"DFGT Control", MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (FAILED(result)) {
            BlockAutomation(L"DFGT Control - disconnect failed; automation blocked");
            return;
        }
        paused_ = true;
        attached_ = false;
        activeProfile_.clear();
        UpdateTray(L"DFGT Control - safely disconnected; reconnect from menu");
    }

    void ReconnectWheel() {
        if (!safetyGate_.AllowsProfiles()) {
            ShowRecoveryInstructions();
            return;
        }
        if (attached_) return;
        dfgt::ipc::control::Status status{};
        if (FAILED(control_.GetStatus(status)) ||
            status.state == dfgt::ipc::control::DeviceState::Faulted ||
            status.state == dfgt::ipc::control::DeviceState::FailSafe ||
            status.ffbClientConnected) {
            BlockAutomation(L"DFGT Control - reconnect refused; automation blocked");
            return;
        }
        paused_ = false;
        DiscoverAndAttach();
    }

    void OpenUserInterface() {
        const auto application =
            ModuleDirectory() + L"\\DfgtControl.exe";
        ShellExecuteW(
            window_,
            L"open",
            application.c_str(),
            nullptr,
            nullptr,
            SW_SHOWNORMAL);
    }

    void ShowMenu(POINT point) {
        const auto menu = CreatePopupMenu();
        if (menu == nullptr) return;
        AppendMenuW(menu, MF_STRING, kMenuOpen, L"Open DFGT Control");
        AppendMenuW(
            menu,
            MF_STRING,
            kMenuEmergencyStop,
            L"Emergency stop");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuPark, L"Disconnect wheel safely");
        AppendMenuW(menu, MF_STRING, kMenuReconnect, L"Reconnect wheel");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");
        SetForegroundWindow(window_);
        TrackPopupMenu(
            menu,
            TPM_RIGHTBUTTON,
            point.x,
            point.y,
            0,
            window_,
            nullptr);
        DestroyMenu(menu);
    }

    void UpdateTray(const std::wstring& text) {
        wcsncpy_s(
            tray_.szTip,
            text.c_str(),
            _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &tray_);
    }

    void Shutdown() {
        if (hook_ != nullptr) UnhookWinEvent(hook_);
        if (attached_ && safetyGate_.AllowsProfiles()) control_.DetachDevice();
        control_.Close();
        if (tray_.hWnd != nullptr) {
            Shell_NotifyIconW(NIM_DELETE, &tray_);
        }
    }

    LRESULT HandleMessage(
        UINT message,
        WPARAM wParam,
        LPARAM lParam) {
        switch (message) {
        case kTrayMessage:
            if (LOWORD(lParam) == WM_LBUTTONDBLCLK) {
                OpenUserInterface();
            } else if (
                LOWORD(lParam) == WM_RBUTTONUP ||
                LOWORD(lParam) == WM_CONTEXTMENU) {
                POINT point{};
                GetCursorPos(&point);
                ShowMenu(point);
            }
            return 0;
        case kForegroundChanged:
            KillTimer(window_, kForegroundTimer);
            SetTimer(window_, kForegroundTimer, 500, nullptr);
            return 0;
        case WM_TIMER:
            if (wParam == kForegroundTimer) {
                KillTimer(window_, kForegroundTimer);
                ApplyForegroundProfile();
            } else if (wParam == kMaintenanceTimer) {
                MaintainConnectionAndProfiles();
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
            case kMenuOpen:
                OpenUserInterface();
                break;
            case kMenuEmergencyStop: {
                const auto result = control_.EmergencyStop();
                BlockAutomation(SUCCEEDED(result)
                    ? L"DFGT Control - stop acknowledged; automation blocked"
                    : L"DFGT Control - stop failed; disconnect motor power");
                break;
            }
            case kMenuPark:
                ParkWheel();
                break;
            case kMenuReconnect:
                ReconnectWheel();
                break;
            case kMenuExit:
                PostQuitMessage(0);
                break;
            default:
                break;
            }
            return 0;
        default:
            return DefWindowProcW(
                window_,
                message,
                wParam,
                lParam);
        }
    }

    static LRESULT CALLBACK WindowProcedure(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam) {
        AgentApp* app = nullptr;
        if (message == WM_NCCREATE) {
            const auto* create =
                reinterpret_cast<CREATESTRUCTW*>(lParam);
            app = static_cast<AgentApp*>(
                create->lpCreateParams);
            app->window_ = window;
            SetWindowLongPtrW(
                window,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(app));
        } else {
            app = reinterpret_cast<AgentApp*>(
                GetWindowLongPtrW(window, GWLP_USERDATA));
        }
        return app != nullptr
            ? app->HandleMessage(message, wParam, lParam)
            : DefWindowProcW(window, message, wParam, lParam);
    }

    static void CALLBACK ForegroundHook(
        HWINEVENTHOOK,
        DWORD,
        HWND,
        LONG,
        LONG,
        DWORD,
        DWORD) {
        if (instanceApp_ != nullptr &&
            instanceApp_->window_ != nullptr) {
            PostMessageW(
                instanceApp_->window_,
                kForegroundChanged,
                0,
                0);
        }
    }

public:
    explicit AgentApp(bool labNativeSwitch) : labNativeSwitch_(labNativeSwitch) {
        instanceApp_ = this;
    }

    ~AgentApp() {
        if (instanceApp_ == this) instanceApp_ = nullptr;
    }

private:
    inline static AgentApp* instanceApp_{nullptr};
    HINSTANCE instance_{nullptr};
    HWND window_{nullptr};
    HWINEVENTHOOK hook_{nullptr};
    NOTIFYICONDATAW tray_{};
    bool labNativeSwitch_{false};
    bool attached_{false};
    bool paused_{false};
    dfgt::agent::BrokerSafetyGate safetyGate_;
    dfgt::agent::ControlClient control_;
    dfgt::agent::ProfileStore store_;
    std::vector<dfgt::agent::ProfileModel> profiles_;
    bool profileDeferred_{};
    std::wstring activeProfile_;
    FILETIME profileWriteTime_{};
};

} // namespace

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR commandLine,
    int) {
    const std::wstring_view option(commandLine ? commandLine : L"");
    const bool labNativeSwitch = option == L"--lab-native-switch";
    if (!option.empty() && !labNativeSwitch) return 2;
    const auto mutex = CreateMutexW(
        nullptr,
        TRUE,
        L"Local\\DfgtControl.Agent");
    if (mutex == nullptr ||
        GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex != nullptr) CloseHandle(mutex);
        return 0;
    }
    winrt::init_apartment(
        winrt::apartment_type::single_threaded);
    AgentApp application(labNativeSwitch);
    const auto result = application.Run(instance);
    CloseHandle(mutex);
    return result;
}

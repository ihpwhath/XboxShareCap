#include "common.h"
#include "config.h"
#include "input_manager.h"
#include "tray.h"
#include "ui_window.h"
#include "overlay.h"
#include "pad_commander.h"
#include "toast.h"
#include "watchdog.h"
#include "spring.h"
#include "gfx_cache.h"

#include <gdiplus.h>
#include <shellapi.h>
#include <dbt.h>
#include <wtsapi32.h>
#include <initguid.h>
#include <hidclass.h>

#include <atomic>
#include <cstring>
#include <string>
#include <thread>

namespace {

constexpr UINT WM_APP_HOTKEY_DONE = WM_APP + 10;

HINSTANCE          g_hInst               = nullptr;
HWND               g_hHostWnd            = nullptr;
HDEVNOTIFY         g_hDevNotify          = nullptr;
UINT               g_msgTaskbar          = 0;
UINT               g_msgShowUi           = 0;
bool               g_watchdogActive      = false;

// Remember the game/app window that owned foreground focus before Overlay/PadCommander opened
HWND               g_prevGameWnd         = nullptr;
bool               g_suppressFocusReturn = false;

AppConfig          g_cfg{};
InputManager       g_input;
TrayManager        g_tray;
SettingsWindow     g_ui;
OverlayWindow      g_overlay;
PadCommanderWindow g_commander;
ToastWindow        g_toast;

std::atomic<bool>  g_hotkeyBusy{false};

// Share button state machine (deduplicated across GameInput / RawInput / XInput)
bool      g_srcDown[3]     = {false, false, false};
bool      g_shareHeld      = false;
bool      g_longPressFired = false;
ULONGLONG g_lastReleaseMs  = 0;

// Xbox Guide (Home) button state machine for floating overlay
bool      g_guideSrcDown[3]   = {false, false, false};
bool      g_guideHeld         = false;
ULONGLONG g_lastGuideToggleMs = 0;
bool      g_escWasDown        = false;

LONG WINAPI WorkerUnhandledExceptionFilter(EXCEPTION_POINTERS* /*ep*/) {
    TerminateProcess(GetCurrentProcess(), 0xE0000001u);
    return EXCEPTION_EXECUTE_HANDLER;
}

void PlayHapticIfEnabled(HapticCue cue) {
    if (g_cfg.enableHaptics) {
        g_input.PlayHaptic(cue);
    }
}

std::wstring ExtractFileName(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? path.substr(pos + 1) : path;
}

std::wstring QueryProcessExeName(DWORD pid) {
    if (pid == 0) return L"";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return L"";
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = static_cast<DWORD>(std::size(buf));
    std::wstring result;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &len)) {
        result = ExtractFileName(std::wstring(buf, len));
    }
    CloseHandle(hProc);
    return result;
}

bool IsProtectedSystemProcess(const std::wstring& exeName) {
    if (exeName.empty()) return false;
    static const wchar_t* kProtected[] = {
        L"explorer.exe",
        L"dwm.exe",
        L"csrss.exe",
        L"winlogon.exe",
        L"wininit.exe",
        L"lsass.exe",
        L"services.exe",
        L"smss.exe",
        L"sihost.exe",
        L"shellexperiencehost.exe",
        L"startmenuexperiencehost.exe",
        L"searchhost.exe",
        L"searchapp.exe",
        L"lockapp.exe",
        L"textinputhost.exe",
        L"applicationframehost.exe",
    };
    for (const wchar_t* p : kProtected) {
        if (_wcsicmp(exeName.c_str(), p) == 0) return true;
    }
    return false;
}

bool IsProtectedShellWindow(HWND hwnd) {
    if (!hwnd) return true;
    if (hwnd == GetDesktopWindow() || hwnd == GetShellWindow()) return true;
    wchar_t cls[128]{};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) > 0) {
        static const wchar_t* kShellClasses[] = {
            L"Progman",
            L"WorkerW",
            L"Shell_TrayWnd",
            L"Shell_SecondaryTrayWnd",
            L"NotifyIconOverflowWindow",
            L"TaskListThumbnailWnd",
        };
        for (const wchar_t* c : kShellClasses) {
            if (_wcsicmp(cls, c) == 0) return true;
        }
    }
    return false;
}

void RememberPreviousForegroundIfExternal() {
    if (g_overlay.IsWindowShown() || g_commander.IsWindowShown()) return;
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid != 0 && pid != GetCurrentProcessId()) {
        g_prevGameWnd = fg;
    }
}

void MaybeRestorePreviousForeground() {
    if (g_overlay.IsWindowShown() || g_commander.IsWindowShown()) return;
    HWND prev = g_prevGameWnd;
    g_prevGameWnd = nullptr;
    const bool suppress = g_suppressFocusReturn;
    g_suppressFocusReturn = false;
    if (!suppress && prev && IsWindow(prev)) {
        RestoreForegroundWindow(prev);
    }
}

ForegroundTargetInfo CaptureForegroundTarget() {
    ForegroundTargetInfo info{};
    HWND fg = GetForegroundWindow();
    if (!fg || IsProtectedShellWindow(fg)) {
        return info;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) {
        return info;
    }

    std::wstring exe = QueryProcessExeName(pid);

    if (_wcsicmp(exe.c_str(), L"ApplicationFrameHost.exe") == 0) {
        struct UwpSearch { DWORD hostPid; DWORD realPid; } ctx{pid, 0};
        EnumChildWindows(fg, [](HWND child, LPARAM lp) -> BOOL {
            auto* s = reinterpret_cast<UwpSearch*>(lp);
            DWORD cpid = 0;
            GetWindowThreadProcessId(child, &cpid);
            if (cpid != 0 && cpid != s->hostPid) {
                s->realPid = cpid;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));

        if (ctx.realPid != 0) {
            pid = ctx.realPid;
            exe = QueryProcessExeName(pid);
        }
    }

    if (IsProtectedSystemProcess(exe)) {
        return info;
    }

    wchar_t titleBuf[256]{};
    GetWindowTextW(fg, titleBuf, static_cast<int>(std::size(titleBuf)));

    info.pid         = pid;
    info.exeName     = exe;
    info.windowTitle = titleBuf;
    info.killable    = true;
    return info;
}

void SendNvidiaHotkey(WORD vkKey) {
    bool expected = false;
    if (!g_hotkeyBusy.compare_exchange_strong(expected, true)) {
        return;
    }

    HWND notifyWnd = g_hHostWnd;
    std::thread([vkKey, notifyWnd]() {
        auto makeKey = [](WORD vk, bool keyUp) -> INPUT {
            INPUT in{};
            in.type       = INPUT_KEYBOARD;
            in.ki.wVk     = vk;
            in.ki.wScan   = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            in.ki.dwFlags = keyUp ? KEYEVENTF_KEYUP : 0;
            return in;
        };

        INPUT altDown = makeKey(VK_LMENU, false);
        INPUT keyDown = makeKey(vkKey,    false);
        INPUT keyUp   = makeKey(vkKey,    true);
        INPUT altUp   = makeKey(VK_LMENU, true);

        SendInput(1, &altDown, sizeof(INPUT));
        Sleep(22);
        SendInput(1, &keyDown, sizeof(INPUT));
        Sleep(38);
        SendInput(1, &keyUp,   sizeof(INPUT));
        Sleep(22);
        SendInput(1, &altUp,   sizeof(INPUT));

        // Delay screenshot toast so it never appears inside the captured frame
        Sleep(vkKey == VK_F1 ? 220 : 30);

        g_hotkeyBusy.store(false);
        if (notifyWnd && IsWindow(notifyWnd)) {
            PostMessageW(notifyWnd, WM_APP_HOTKEY_DONE, static_cast<WPARAM>(vkKey), 0);
        }
    }).detach();
}

void TriggerNvidiaScreenshot() {
    SendNvidiaHotkey(VK_F1);
}

void TriggerNvidiaRecord() {
    SendNvidiaHotkey(VK_F9);
}

bool InvokeSetSuspendState(bool hibernate) {
    using SetSuspendStateFn = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);
    HMODULE hPowr = LoadLibraryW(L"powrprof.dll");
    if (!hPowr) return false;
    auto fn = reinterpret_cast<SetSuspendStateFn>(
        reinterpret_cast<void*>(GetProcAddress(hPowr, "SetSuspendState")));
    bool ok = fn ? (fn(hibernate ? TRUE : FALSE, FALSE, FALSE) != FALSE) : false;
    FreeLibrary(hPowr);
    return ok;
}

void TriggerSystemSleep() {
    g_suppressFocusReturn = true;
    g_input.StopHaptics();
    g_toast.Dismiss();
    if (!InvokeSetSuspendState(false) && g_cfg.showNotifications) {
        g_toast.Show(ToastKind::Error, L"睡眠失败");
    }
}

void TriggerSystemHibernate() {
    g_suppressFocusReturn = true;
    g_input.StopHaptics();
    g_toast.Dismiss();
    if (!InvokeSetSuspendState(true) && g_cfg.showNotifications) {
        g_toast.Show(ToastKind::Error, L"未启用休眠功能");
    }
}

void TriggerSystemShutdown() {
    g_suppressFocusReturn = true;
    g_input.StopHaptics();
    g_toast.Dismiss();

    HANDLE hToken = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        TOKEN_PRIVILEGES tp{};
        if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) {
            tp.PrivilegeCount           = 1;
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(hToken, FALSE, &tp, 0, nullptr, nullptr);
        }
        CloseHandle(hToken);
    }

    if (!ExitWindowsEx(EWX_SHUTDOWN | EWX_POWEROFF,
                       SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED)) {
        if (g_cfg.showNotifications) {
            g_toast.Show(ToastKind::Error, L"关机失败");
        }
    }
}

std::wstring QueryRegistryString(HKEY root, const wchar_t* subkey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return {};
    }
    wchar_t buf[MAX_PATH * 4]{};
    DWORD cb = static_cast<DWORD>((std::size(buf) - 1) * sizeof(wchar_t));
    DWORD type = 0;
    std::wstring out;
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<BYTE*>(buf), &cb) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && cb >= sizeof(wchar_t)) {
        size_t chars = std::min<size_t>(cb / sizeof(wchar_t), std::size(buf) - 1);
        buf[chars] = L'\0';
        out.assign(buf);
    }
    RegCloseKey(hKey);
    return out;
}

void LaunchSteamBigPicture() {
    g_suppressFocusReturn = true;

    HINSTANCE res = ShellExecuteW(
        nullptr, L"open", L"steam://open/bigpicture", nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) > 32) {
        if (g_cfg.showNotifications) {
            g_toast.Show(ToastKind::Success, L"Steam 大屏幕");
        }
        return;
    }

    std::wstring steamExe = QueryRegistryString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe");
    if (steamExe.empty()) {
        std::wstring installDir = QueryRegistryString(
            HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
        if (!installDir.empty()) {
            steamExe = installDir + L"\\steam.exe";
        }
    }
    if (steamExe.empty()) {
        steamExe = L"C:\\Program Files (x86)\\Steam\\steam.exe";
    }

    HINSTANCE fbRes = ShellExecuteW(
        nullptr, L"open", steamExe.c_str(), L"-bigpicture", nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(fbRes) > 32) {
        if (g_cfg.showNotifications) {
            g_toast.Show(ToastKind::Success, L"Steam 大屏幕");
        }
    } else if (g_cfg.showNotifications) {
        g_toast.Show(ToastKind::Error, L"未找到 Steam");
    }
}

void UpdateTimersForCurrentState() {
    if (!g_hHostWnd) return;

    const bool needGuideBackup = (!g_input.IsGameInputActive() && g_cfg.fallbackMode != FALLBACK_GUIDE);
    if (g_cfg.fallbackMode != FALLBACK_NONE || needGuideBackup) {
        SetTimer(g_hHostWnd, TIMER_XINPUT_POLL, 35, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_XINPUT_POLL);
    }

    if (g_overlay.IsVisible() || g_commander.IsVisible()) {
        SetTimer(g_hHostWnd, TIMER_OVERLAY_POLL, 16, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_OVERLAY_POLL);
    }

    if (g_ui.IsVisible()) {
        SetTimer(g_hHostWnd, TIMER_UI_REFRESH, 1000, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_UI_REFRESH);
    }
}

void RefreshUiAndTray() {
    ControllerStatus st = g_input.QueryStatus(g_watchdogActive);
    g_ui.UpdateState(g_cfg, st);
    g_tray.SetTooltip(st.connected ? (L"已连接：" + st.deviceHint) : L"等待手柄连接");
    UpdateTimersForCurrentState();
}

void TerminateForegroundGame(DWORD pid, const std::wstring& displayName) {
    g_suppressFocusReturn = true;
    if (pid == 0 || pid == GetCurrentProcessId()) return;

    std::wstring currentExe = QueryProcessExeName(pid);
    if (IsProtectedSystemProcess(currentExe)) return;

    const std::wstring label = !displayName.empty() ? displayName
                             : (!currentExe.empty() ? currentExe : (L"PID " + std::to_wstring(pid)));

    HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!hProc) {
        if (g_cfg.showNotifications) {
            g_toast.Show(ToastKind::Error, L"结束失败：" + label);
        }
        return;
    }

    BOOL ok = TerminateProcess(hProc, 1);
    CloseHandle(hProc);

    if (g_cfg.showNotifications) {
        g_toast.Show(ok ? ToastKind::Success : ToastKind::Error,
                     (ok ? L"已结束 " : L"结束失败：") + label);
    }
}

void OpenFileManager() {
    RememberPreviousForegroundIfExternal();
    if (g_overlay.IsWindowShown()) {
        g_suppressFocusReturn = true;
        g_overlay.HideImmediate();
        g_suppressFocusReturn = false;
    }
    g_input.ResetOverlayNavState();
    g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    g_commander.Show();
    UpdateTimersForCurrentState();
}

void ToggleOverlay() {
    if (g_commander.IsVisible()) {
        PlayHapticIfEnabled(HapticCue::Tick);
        g_commander.Hide();
    } else if (g_overlay.IsVisible()) {
        PlayHapticIfEnabled(HapticCue::Tick);
        g_overlay.Hide();
    } else {
        RememberPreviousForegroundIfExternal();
        g_suppressFocusReturn = false;
        g_input.ResetOverlayNavState();
        g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        g_overlay.SetForegroundTarget(CaptureForegroundTarget());
        PlayHapticIfEnabled(HapticCue::Tick);
        g_overlay.Show();
    }
    UpdateTimersForCurrentState();
}

void RequestCleanExit() {
    g_suppressFocusReturn = true;
    g_input.StopHaptics();
    g_toast.Dismiss();
    g_commander.HideImmediate();
    g_overlay.HideImmediate();
    PostQuitMessage(0);
}

void FireShareCaptureAction(bool isRecord) {
    PlayHapticIfEnabled(isRecord ? HapticCue::DoublePulse : HapticCue::Shutter);
    // If our Overlay or PadCommander is currently on screen, dismiss & restore game focus FIRST
    // so we never accidentally capture our own overlay!
    const bool uiWasOpen = g_overlay.IsWindowShown() || g_commander.IsWindowShown();
    if (uiWasOpen) {
        g_suppressFocusReturn = false;
        g_commander.HideImmediate();
        g_overlay.HideImmediate();
        SetTimer(g_hHostWnd, isRecord ? TIMER_OVERLAY_REC : TIMER_OVERLAY_SHOT, 110, nullptr);
    } else {
        if (isRecord) TriggerNvidiaRecord();
        else          TriggerNvidiaScreenshot();
    }
}

void HandleShareStateChange(bool pressed, int source) {
    if (source < 0 || source > 2) return;
    g_srcDown[source] = pressed;

    const bool anyDown = g_srcDown[0] || g_srcDown[1] || g_srcDown[2];
    const ULONGLONG now = GetTickCount64();

    if (anyDown && !g_shareHeld) {
        if (now - g_lastReleaseMs < 120) return;

        g_shareHeld      = true;
        g_longPressFired = false;

        if (g_cfg.enableLongPressRec) {
            SetTimer(g_hHostWnd, TIMER_LONG_PRESS, static_cast<UINT>(g_cfg.longPressMs), nullptr);
        }
    } else if (!anyDown && g_shareHeld) {
        KillTimer(g_hHostWnd, TIMER_LONG_PRESS);
        g_shareHeld     = false;
        g_lastReleaseMs = now;

        if (!g_longPressFired) {
            FireShareCaptureAction(false);
        }
    }
}

void HandleGuideStateChange(bool pressed, int source) {
    if (source < 0 || source > 2) return;
    if (g_cfg.fallbackMode == FALLBACK_GUIDE) return;

    g_guideSrcDown[source] = pressed;
    const bool anyDown = g_guideSrcDown[0] || g_guideSrcDown[1] || g_guideSrcDown[2];
    const ULONGLONG now = GetTickCount64();

    if (anyDown && !g_guideHeld) {
        g_guideHeld = true;
        if (now - g_lastGuideToggleMs >= 250) {
            g_lastGuideToggleMs = now;
            ToggleOverlay();
        }
    } else if (!anyDown && g_guideHeld) {
        g_guideHeld = false;
    }
}

void ScheduleResumeRecovery() {
    if (!g_hHostWnd) return;
    SetTimer(g_hHostWnd, TIMER_RESUME_REINIT_1, 1500, nullptr);
    SetTimer(g_hHostWnd, TIMER_RESUME_REINIT_2, 5000, nullptr);
}

LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg != 0 && msg == g_msgTaskbar) {
        g_tray.Restore();
        RefreshUiAndTray();
        return 0;
    }
    if (msg != 0 && msg == g_msgShowUi) {
        g_ui.ShowAndActivate();
        RefreshUiAndTray();
        return 0;
    }

    switch (msg) {
        case WM_INPUT:
            g_input.HandleRawInput(reinterpret_cast<HRAWINPUT>(lParam));
            return 0;

        case WM_INPUT_DEVICE_CHANGE:
            g_input.HandleDeviceChange(wParam, reinterpret_cast<HANDLE>(lParam));
            return 0;

        case WM_DEVICECHANGE:
            if (wParam == DBT_DEVICEARRIVAL ||
                wParam == DBT_DEVICEREMOVECOMPLETE ||
                wParam == DBT_DEVNODES_CHANGED) {
                RefreshUiAndTray();
            }
            return TRUE;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                g_suppressFocusReturn = true;
                g_input.StopHaptics();
                g_toast.Dismiss();
                g_commander.HideImmediate();
                g_overlay.HideImmediate();
                g_srcDown[0] = g_srcDown[1] = g_srcDown[2] = false;
                g_guideSrcDown[0] = g_guideSrcDown[1] = g_guideSrcDown[2] = false;
                g_shareHeld = false;
                g_guideHeld = false;
                KillTimer(hwnd, TIMER_LONG_PRESS);
                UpdateTimersForCurrentState();
                return TRUE;
            }
            if (wParam == PBT_APMRESUMEAUTOMATIC ||
                wParam == PBT_APMRESUMESUSPEND ||
                wParam == PBT_APMRESUMECRITICAL) {
                ScheduleResumeRecovery();
                return TRUE;
            }
            break;

        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_SESSION_UNLOCK) {
                ScheduleResumeRecovery();
            }
            return 0;

        case WM_APP_SHARE_STATE:
            HandleShareStateChange(wParam != 0, static_cast<int>(lParam));
            return 0;

        case WM_APP_GUIDE_STATE:
            HandleGuideStateChange(wParam != 0, static_cast<int>(lParam));
            return 0;

        case WM_APP_DEVICE_REFRESH:
            RefreshUiAndTray();
            return 0;

        case WM_APP_REINIT_INPUT:
            g_input.Reinitialize();
            RefreshUiAndTray();
            return 0;

        case WM_APP_HOTKEY_DONE:
            if (g_cfg.showNotifications) {
                const WORD vk = static_cast<WORD>(wParam);
                g_toast.Show(ToastKind::Success, vk == VK_F1 ? L"截图 (Alt+F1)" : L"录屏 (Alt+F9)");
            }
            return 0;

        case WM_TIMER:
            switch (wParam) {
                case TIMER_HAPTIC_STEP:
                    g_input.OnHapticTimer();
                    return 0;

                case TIMER_LONG_PRESS:
                    KillTimer(hwnd, TIMER_LONG_PRESS);
                    if (g_shareHeld && !g_longPressFired && g_cfg.enableLongPressRec) {
                        g_longPressFired = true;
                        FireShareCaptureAction(true);
                    }
                    return 0;

                case TIMER_XINPUT_POLL: {
                    const bool needGuideBackup = (!g_input.IsGameInputActive() && g_cfg.fallbackMode != FALLBACK_GUIDE);
                    g_input.PollXInputFallback(g_cfg.fallbackMode, needGuideBackup);
                    return 0;
                }

                case TIMER_OVERLAY_POLL: {
                    const bool cmdVis = g_commander.IsVisible();
                    const bool ovVis  = g_overlay.IsVisible();
                    if (!cmdVis && !ovVis) {
                        KillTimer(hwnd, TIMER_OVERLAY_POLL);
                        return 0;
                    }

                    const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                    if (escDown && !g_escWasDown) {
                        g_escWasDown = true;
                        if (cmdVis) g_commander.HandleNav(OVNAV_B);
                        else        g_overlay.HandleBack();
                        UpdateTimersForCurrentState();
                        return 0;
                    }
                    g_escWasDown = escDown;

                    OverlayNavKey nav = g_input.PollOverlayNav();
                    if (nav != OVNAV_NONE) {
                        if (cmdVis) g_commander.HandleNav(nav);
                        else        g_overlay.HandleNav(nav);
                        UpdateTimersForCurrentState();
                    }
                    return 0;
                }

                case TIMER_OVERLAY_SHOT:
                    KillTimer(hwnd, TIMER_OVERLAY_SHOT);
                    TriggerNvidiaScreenshot();
                    return 0;

                case TIMER_OVERLAY_REC:
                    KillTimer(hwnd, TIMER_OVERLAY_REC);
                    TriggerNvidiaRecord();
                    return 0;

                case TIMER_RESUME_REINIT_1:
                    KillTimer(hwnd, TIMER_RESUME_REINIT_1);
                    g_input.Reinitialize();
                    RefreshUiAndTray();
                    return 0;

                case TIMER_RESUME_REINIT_2:
                    KillTimer(hwnd, TIMER_RESUME_REINIT_2);
                    if (!g_input.IsGameInputActive()) {
                        g_input.Reinitialize();
                    }
                    RefreshUiAndTray();
                    return 0;

                case TIMER_UI_REFRESH:
                    RefreshUiAndTray();
                    return 0;
            }
            break;

        case WM_APP_TRAY:
            if (lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONUP) {
                g_ui.ShowAndActivate();
                RefreshUiAndTray();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                g_tray.ShowContextMenu(g_cfg.autoStart);
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDM_TRAY_OPEN_SETTINGS:
                    g_ui.ShowAndActivate();
                    RefreshUiAndTray();
                    return 0;
                case IDM_TRAY_TOGGLE_OVERLAY:
                    ToggleOverlay();
                    return 0;
                case IDM_TRAY_FILE_MANAGER:
                    OpenFileManager();
                    return 0;
                case IDM_TRAY_STEAM_BP:
                    LaunchSteamBigPicture();
                    return 0;
                case IDM_TRAY_SCREENSHOT:
                    TriggerNvidiaScreenshot();
                    return 0;
                case IDM_TRAY_TOGGLE_REC:
                    TriggerNvidiaRecord();
                    return 0;
                case IDM_TRAY_SLEEP:
                    TriggerSystemSleep();
                    return 0;
                case IDM_TRAY_HIBERNATE:
                    TriggerSystemHibernate();
                    return 0;
                case IDM_TRAY_SHUTDOWN:
                    g_suppressFocusReturn = false;
                    g_input.ResetOverlayNavState();
                    g_overlay.ShowShutdownConfirm();
                    UpdateTimersForCurrentState();
                    return 0;
                case IDM_TRAY_AUTOSTART:
                    g_cfg.autoStart = !g_cfg.autoStart;
                    Config::Save(g_cfg);
                    RefreshUiAndTray();
                    return 0;
                case IDM_TRAY_EXIT:
                    RequestCleanExit();
                    return 0;
            }
            break;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) {
                g_suppressFocusReturn = true;
                g_input.StopHaptics();
                g_toast.Dismiss();
                g_commander.HideImmediate();
                g_overlay.HideImmediate();
                PostQuitMessage(0);
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int RunWorker(bool startMinimized, bool recoveredFromCrash, bool hasWatchdog) {
    g_watchdogActive = hasWatchdog;

    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(WorkerUnhandledExceptionFilter);

    HANDLE hWorkerMutex = CreateMutexW(nullptr, TRUE, WORKER_MUTEX);
    if (!hWorkerMutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!startMinimized) {
            UINT showMsg = RegisterWindowMessageW(SHOW_UI_MSG_NAME);
            if (showMsg != 0) PostMessageW(HWND_BROADCAST, showMsg, 0, 0);
        }
        CloseHandle(hWorkerMutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    Gdiplus::GdiplusStartupInput gdipIn{};
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipIn, nullptr);
    GfxUtil::InitSharedResources();

    g_cfg = Config::Load();

    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgShowUi  = RegisterWindowMessageW(SHOW_UI_MSG_NAME);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = HostWndProc;
    wc.hInstance     = g_hInst;
    wc.lpszClassName = L"XboxShareCap_HostWnd";
    RegisterClassExW(&wc);

    g_hHostWnd = CreateWindowExW(
        0, wc.lpszClassName, APP_NAME, WS_OVERLAPPED,
        0, 0, 0, 0, nullptr, nullptr, g_hInst, nullptr);

    if (!g_hHostWnd) {
        GfxUtil::ShutdownSharedResources();
        Gdiplus::GdiplusShutdown(gdipToken);
        CoUninitialize();
        ReleaseMutex(hWorkerMutex);
        CloseHandle(hWorkerMutex);
        return 1;
    }

    DEV_BROADCAST_DEVICEINTERFACE_W dbi{};
    dbi.dbcc_size       = sizeof(dbi);
    dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    dbi.dbcc_classguid  = GUID_DEVINTERFACE_HID;
    g_hDevNotify = RegisterDeviceNotificationW(g_hHostWnd, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);
    WTSRegisterSessionNotification(g_hHostWnd, NOTIFY_FOR_THIS_SESSION);

    g_tray.Initialize(g_hHostWnd);
    g_input.Initialize(g_hHostWnd);

    // Settings Window
    UiCallbacks uiCb{};
    uiCb.onConfigChanged = [](const AppConfig& newCfg) {
        const bool turnedOnHaptics = (!g_cfg.enableHaptics && newCfg.enableHaptics);
        g_cfg = newCfg;
        if (!g_cfg.enableHaptics) g_input.StopHaptics();
        else if (turnedOnHaptics) g_input.PlayHaptic(HapticCue::Tick);
        Config::Save(g_cfg);
        RefreshUiAndTray();
    };
    uiCb.onMinimizeToTray = []() {
        g_ui.HideToTray();
        UpdateTimersForCurrentState();
    };
    uiCb.onExitApp = []() { RequestCleanExit(); };
    g_ui.Create(g_hInst, g_hHostWnd, g_tray.GetAppIcon(), g_cfg, std::move(uiCb));

    // Xbox Guide Floating Overlay
    OverlayCallbacks ovCb{};
    ovCb.onScreenshot = []() {
        SetTimer(g_hHostWnd, TIMER_OVERLAY_SHOT, 110, nullptr);
    };
    ovCb.onToggleRecording = []() {
        SetTimer(g_hHostWnd, TIMER_OVERLAY_REC, 110, nullptr);
    };
    ovCb.onLaunchSteamBigPicture = []() { LaunchSteamBigPicture(); };
    ovCb.onOpenFileManager       = []() { OpenFileManager(); };
    ovCb.onKillGame              = [](DWORD pid, const std::wstring& name) { TerminateForegroundGame(pid, name); };
    ovCb.onSleep                 = []() { TriggerSystemSleep(); };
    ovCb.onHibernate             = []() { TriggerSystemHibernate(); };
    ovCb.onShutdown              = []() { TriggerSystemShutdown(); };
    ovCb.onHaptic                = [](HapticCue cue) { PlayHapticIfEnabled(cue); };
    ovCb.onClosed                = []() {
        MaybeRestorePreviousForeground();
        UpdateTimersForCurrentState();
    };
    g_overlay.Create(g_hInst, std::move(ovCb));

    // Integrated PadCommander Dual-Pane Gamepad File Manager (MIT)
    PadCommanderCallbacks cmdCb{};
    cmdCb.onLaunched = [](const std::wstring& name, const std::wstring& /*path*/, bool /*isExe*/, bool ok) {
        if (ok) g_suppressFocusReturn = true;
        if (g_cfg.showNotifications) {
            g_toast.Show(ok ? ToastKind::Success : ToastKind::Error,
                         ok ? (L"已启动 " + name) : (L"打开失败：" + name));
        }
    };
    cmdCb.onStatusToast = [](const std::wstring& title, bool isError) {
        if (g_cfg.showNotifications) {
            g_toast.Show(isError ? ToastKind::Error : ToastKind::Success, title);
        }
    };
    cmdCb.onPathsChanged = [](const std::wstring& leftDir, const std::wstring& rightDir) {
        if (g_cfg.leftPaneDir != leftDir || g_cfg.rightPaneDir != rightDir) {
            g_cfg.leftPaneDir  = leftDir;
            g_cfg.rightPaneDir = rightDir;
            Config::Save(g_cfg);
        }
    };
    cmdCb.onHaptic = [](HapticCue cue) { PlayHapticIfEnabled(cue); };
    cmdCb.onClosed = []() {
        MaybeRestorePreviousForeground();
        UpdateTimersForCurrentState();
    };
    g_commander.SetInitialPaths(g_cfg.leftPaneDir, g_cfg.rightPaneDir);
    g_commander.Create(g_hInst, std::move(cmdCb));

    g_toast.Create(g_hInst);

    if (recoveredFromCrash && g_cfg.showNotifications) {
        g_toast.Show(ToastKind::Success, L"已自动恢复运行");
    }

    if (!startMinimized) {
        g_ui.ShowAndActivate();
    }
    RefreshUiAndTray();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_toast.Destroy();
    g_commander.Destroy();
    g_overlay.Destroy();
    g_ui.Destroy();
    g_input.Shutdown();
    g_tray.Shutdown();
    WTSUnRegisterSessionNotification(g_hHostWnd);
    if (g_hDevNotify) {
        UnregisterDeviceNotification(g_hDevNotify);
        g_hDevNotify = nullptr;
    }
    DestroyWindow(g_hHostWnd);
    g_hHostWnd = nullptr;

    // Destroy shared GDI+ FontFamily & StringFormats strictly BEFORE GdiplusShutdown
    GfxUtil::ShutdownSharedResources();
    Gdiplus::GdiplusShutdown(gdipToken);
    CoUninitialize();
    ReleaseMutex(hWorkerMutex);
    CloseHandle(hWorkerMutex);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrev*/, LPWSTR /*lpCmdLine*/, int /*nShowCmd*/) {
    g_hInst = hInstance;

    using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (HMODULE hUser = GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<SetDpiCtxFn>(
            reinterpret_cast<void*>(GetProcAddress(hUser, "SetProcessDpiAwarenessContext")));
        if (fn) fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    bool isWorker   = false;
    bool minimized  = false;
    bool recovered  = false;
    bool noWatchdog = false;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--worker") == 0)           isWorker   = true;
            else if (_wcsicmp(argv[i], L"--minimized") == 0)   minimized  = true;
            else if (_wcsicmp(argv[i], L"--recovered") == 0)   recovered  = true;
            else if (_wcsicmp(argv[i], L"--no-watchdog") == 0) noWatchdog = true;
        }
        LocalFree(argv);
    }

    if (isWorker) {
        return RunWorker(minimized, recovered, true);
    }
    if (noWatchdog) {
        return RunWorker(minimized, false, false);
    }
    return Watchdog::RunGuardian(minimized);
}

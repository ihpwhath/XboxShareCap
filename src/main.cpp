#include "common.h"
#include "config.h"
#include "input_manager.h"
#include "capture.h"
#include "tray.h"
#include "ui_window.h"
#include "overlay.h"
#include "file_browser.h"
#include "toast.h"
#include "watchdog.h"

#include <gdiplus.h>
#include <shellapi.h>
#include <dbt.h>
#include <wtsapi32.h>
#include <initguid.h>
#include <hidclass.h>

#include <cstring>
#include <string>

namespace {

HINSTANCE       g_hInst          = nullptr;
HWND            g_hHostWnd       = nullptr;
HDEVNOTIFY      g_hDevNotify     = nullptr;
UINT            g_msgTaskbar     = 0;
UINT            g_msgShowUi      = 0;
bool            g_watchdogActive = false;

AppConfig         g_cfg{};
InputManager      g_input;
CaptureEngine     g_capture;
TrayManager       g_tray;
SettingsWindow    g_ui;
OverlayWindow     g_overlay;
FileBrowserWindow g_browser;
ToastWindow       g_toast;

// Share button state machine (deduplicated across GameInput / RawInput / XInput)
bool      g_srcDown[3]     = {false, false, false};
bool      g_shareHeld      = false;
bool      g_longPressFired = false;
ULONGLONG g_lastReleaseMs  = 0;

// Xbox Guide (Home) button state machine for Game Bar-style overlay
bool      g_guideSrcDown[3]   = {false, false, false};
bool      g_guideHeld         = false;
ULONGLONG g_lastGuideToggleMs = 0;
bool      g_escWasDown        = false;

std::wstring g_lastEvent = L"短按分享键截图 · 长按录屏 · 按 Xbox 键打开快捷浮层";

LONG WINAPI WorkerUnhandledExceptionFilter(EXCEPTION_POINTERS* /*ep*/) {
    // Signal recorder to stop if running, then exit immediately with non-zero code
    // so the Watchdog guardian relaunches cleanly without blocking on a crash dialog.
    g_capture.StopRecording();
    TerminateProcess(GetCurrentProcess(), 0xE0000001u);
    return EXCEPTION_EXECUTE_HANDLER;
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

ForegroundTargetInfo CaptureForegroundTarget() {
    ForegroundTargetInfo info{};
    HWND fg = GetForegroundWindow();
    if (!fg || IsProtectedShellWindow(fg)) {
        info.blockedReason = L"当前前台为系统桌面或任务栏，已保护防误杀";
        return info;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == 0) {
        info.blockedReason = L"未能识别当前前台窗口所属进程";
        return info;
    }
    if (pid == GetCurrentProcessId()) {
        info.blockedReason = L"当前前台是本程序自身，请先切回游戏窗口";
        return info;
    }

    std::wstring exe = QueryProcessExeName(pid);

    // For UWP / Microsoft Store games hosted inside ApplicationFrameHost.exe,
    // resolve the real child CoreWindow process PID so we terminate the game itself.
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
        info.blockedReason = L"当前前台为系统关键进程 (" + exe + L")，已保护防误杀";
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

void UpdateTimersForCurrentState() {
    if (!g_hHostWnd) return;

    // Poll XInput only if:
    // 1) User selected an XInput Share fallback mode, OR
    // 2) GameInput is unavailable (needed to catch Xbox Guide over USB/Adapter via ordinal 100)
    const bool needGuideBackup = (!g_input.IsGameInputActive() && g_cfg.fallbackMode != FALLBACK_GUIDE);
    if (g_cfg.fallbackMode != FALLBACK_NONE || needGuideBackup) {
        SetTimer(g_hHostWnd, TIMER_XINPUT_POLL, 35, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_XINPUT_POLL);
    }

    // Fast controller navigation timer ONLY while overlay HUD or file browser is open
    if (g_overlay.IsVisible() || g_browser.IsVisible()) {
        SetTimer(g_hHostWnd, TIMER_OVERLAY_POLL, 25, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_OVERLAY_POLL);
    }

    // Gentle 1s UI refresh timer ONLY while Settings, Overlay, or recording is active
    if (g_ui.IsVisible() || g_capture.IsRecording() || g_overlay.IsVisible()) {
        SetTimer(g_hHostWnd, TIMER_UI_REFRESH, 1000, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_UI_REFRESH);
    }
}

void RefreshUiAndTray() {
    ControllerStatus st = g_input.QueryStatus(g_watchdogActive);
    const bool rec = g_capture.IsRecording();
    const uint64_t secs = g_capture.GetRecordingElapsedSeconds();
    g_ui.UpdateState(g_cfg, st, rec, secs, g_lastEvent);
    g_overlay.SetRecordingState(rec, secs);
    g_tray.SetRecordingState(rec, st.connected ? (L"已连接：" + st.deviceHint) : L"等待手柄连接");
    UpdateTimersForCurrentState();
}

void TerminateForegroundGame(DWORD pid, const std::wstring& displayName) {
    if (pid == 0 || pid == GetCurrentProcessId()) return;

    std::wstring currentExe = QueryProcessExeName(pid);
    if (IsProtectedSystemProcess(currentExe)) {
        g_lastEvent = L"已拦截结束系统进程：" + currentExe;
        RefreshUiAndTray();
        return;
    }

    const std::wstring label = !displayName.empty() ? displayName
                             : (!currentExe.empty() ? currentExe : (L"PID " + std::to_wstring(pid)));

    HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!hProc) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            g_lastEvent = L"结束进程失败（权限不足，目标可能以管理员运行或受反作弊保护）：" + label;
            if (g_cfg.showNotifications) {
                g_toast.ShowStatus(ToastKind::Error, L"结束游戏失败", L"权限不足或受反作弊保护：" + label);
            }
        } else {
            g_lastEvent = L"结束进程失败（进程可能已退出）：" + label;
            if (g_cfg.showNotifications) {
                g_toast.ShowStatus(ToastKind::Error, L"结束游戏失败", L"目标进程可能已退出：" + label);
            }
        }
        RefreshUiAndTray();
        return;
    }

    BOOL ok = TerminateProcess(hProc, 1);
    CloseHandle(hProc);

    if (ok) {
        g_lastEvent = L"已结束前台进程：" + label;
        if (g_cfg.showNotifications) {
            g_toast.ShowStatus(ToastKind::Success, L"已结束游戏进程", label);
        }
    } else {
        g_lastEvent = L"强制结束进程失败：" + label;
        if (g_cfg.showNotifications) {
            g_toast.ShowStatus(ToastKind::Error, L"结束游戏失败", L"系统拒绝结束：" + label);
        }
    }
    RefreshUiAndTray();
}

void OpenFileBrowser() {
    if (g_overlay.IsVisible()) g_overlay.Hide();
    g_input.ResetOverlayNavState();
    g_browser.Show(g_cfg.saveDir);
    UpdateTimersForCurrentState();
}

void ToggleOverlay() {
    if (g_browser.IsVisible()) {
        g_browser.Hide();
    } else if (g_overlay.IsVisible()) {
        g_overlay.Hide();
    } else {
        g_input.ResetOverlayNavState();
        g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        g_overlay.SetForegroundTarget(CaptureForegroundTarget());
        g_overlay.SetRecordingState(g_capture.IsRecording(), g_capture.GetRecordingElapsedSeconds());
        g_overlay.Show();
    }
    UpdateTimersForCurrentState();
}

void TriggerScreenshot() {
    g_lastEvent = L"正在截取当前屏幕...";
    g_ui.SetLastEvent(g_lastEvent);
    if (!g_capture.TakeScreenshotAsync(g_hHostWnd, g_cfg.saveDir)) {
        g_lastEvent = L"上一张截图正在保存中，请稍候";
        g_ui.SetLastEvent(g_lastEvent);
    }
}

void ToggleRecording() {
    if (g_capture.IsRecording()) {
        g_lastEvent = L"正在停止并封装 MP4 录屏...";
        g_ui.SetLastEvent(g_lastEvent);
        g_capture.StopRecording();
    } else {
        if (g_capture.StartRecording(g_hHostWnd, g_cfg.saveDir, g_cfg.recordFps, g_cfg.recordSystemAudio)) {
            g_lastEvent = L"已开始录屏，再次长按分享键或通过浮层停止";
            if (g_cfg.showNotifications) {
                g_toast.ShowStatus(ToastKind::Recording, L"开始录屏", L"再次长按分享键或通过浮层停止");
            }
            RefreshUiAndTray();
        } else {
            g_lastEvent = L"启动录屏失败";
            g_ui.SetLastEvent(g_lastEvent);
            if (g_cfg.showNotifications) {
                g_toast.ShowStatus(ToastKind::Error, L"启动录屏失败", L"请检查保存目录权限或视频编码器");
            }
        }
    }
}

void OpenSaveFolder() {
    Config::EnsureDirectoryExists(g_cfg.saveDir);
    ShellExecuteW(nullptr, L"open", g_cfg.saveDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void RequestCleanExit() {
    g_toast.Dismiss();
    g_browser.Hide();
    g_overlay.Hide();
    g_capture.StopRecordingAndWait();
    PostQuitMessage(0);
}

void HandleShareStateChange(bool pressed, int source) {
    if (source < 0 || source > 2) return;
    g_srcDown[source] = pressed;

    const bool anyDown = g_srcDown[0] || g_srcDown[1] || g_srcDown[2];
    const ULONGLONG now = GetTickCount64();

    if (anyDown && !g_shareHeld) {
        // Basic release debounce (120ms) prevents double firing on noisy BT/HID packets
        if (now - g_lastReleaseMs < 120) return;

        g_shareHeld      = true;
        g_longPressFired = false;
        g_lastEvent      = L"检测到分享键按下...";
        g_ui.SetLastEvent(g_lastEvent);

        if (g_cfg.enableLongPressRec) {
            SetTimer(g_hHostWnd, TIMER_LONG_PRESS, static_cast<UINT>(g_cfg.longPressMs), nullptr);
        }
    } else if (!anyDown && g_shareHeld) {
        KillTimer(g_hHostWnd, TIMER_LONG_PRESS);
        g_shareHeld     = false;
        g_lastReleaseMs = now;

        if (!g_longPressFired) {
            TriggerScreenshot();
        }
    }
}

void HandleGuideStateChange(bool pressed, int source) {
    if (source < 0 || source > 2) return;
    // If user explicitly bound Xbox Guide as Share fallback key, let Share fallback own it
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
    // Two-stage reinit after wake: 1.5s for fast USB/GIP + 5s for slow BLE reconnection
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
                g_toast.Dismiss();
                g_browser.Hide();
                g_overlay.Hide();
                // Cleanly finalize active MP4 recording before system enters sleep/hibernate
                if (g_capture.IsRecording()) {
                    g_capture.StopRecordingAndWait();
                }
                g_srcDown[0] = g_srcDown[1] = g_srcDown[2] = false;
                g_guideSrcDown[0] = g_guideSrcDown[1] = g_guideSrcDown[2] = false;
                g_shareHeld = false;
                g_guideHeld = false;
                KillTimer(hwnd, TIMER_LONG_PRESS);
                return TRUE;
            }
            if (wParam == PBT_APMRESUMEAUTOMATIC ||
                wParam == PBT_APMRESUMESUSPEND ||
                wParam == PBT_APMRESUMECRITICAL) {
                g_lastEvent = L"系统已从休眠唤醒，正在自动恢复手柄监听...";
                g_ui.SetLastEvent(g_lastEvent);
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

        case WM_APP_SHOT_FINISHED: {
            auto* heapMsg = reinterpret_cast<std::wstring*>(lParam);
            std::wstring text = heapMsg ? *heapMsg : L"";
            delete heapMsg;

            if (wParam != 0) {
                std::wstring fn = ExtractFileName(text);
                g_lastEvent = L"已保存截图：" + fn;
                if (g_cfg.showNotifications) {
                    g_toast.ShowScreenshotSaved(L"截图已保存", fn, text);
                }
            } else {
                g_lastEvent = L"截图失败：" + text;
                if (g_cfg.showNotifications) {
                    g_toast.ShowStatus(ToastKind::Error, L"截图失败", text);
                }
            }
            RefreshUiAndTray();
            return 0;
        }

        case WM_APP_REC_FINISHED: {
            auto* heapMsg = reinterpret_cast<std::wstring*>(lParam);
            std::wstring text = heapMsg ? *heapMsg : L"";
            delete heapMsg;

            if (wParam != 0) {
                std::wstring fn = ExtractFileName(text);
                g_lastEvent = L"录屏已保存：" + fn;
                if (g_cfg.showNotifications) {
                    int tw = 0, th = 0;
                    uint64_t durSecs = 0;
                    std::vector<uint8_t> thumbBgra;
                    if (g_capture.TakeLastRecThumbnail(tw, th, thumbBgra, durSecs)) {
                        g_toast.ShowVideoSaved(L"录屏已保存", fn, text, tw, th, thumbBgra, durSecs);
                    } else {
                        g_toast.ShowStatus(ToastKind::Success, L"录屏已保存", fn, text);
                    }
                }
            } else {
                g_lastEvent = L"录屏失败：" + text;
                if (g_cfg.showNotifications) {
                    g_toast.ShowStatus(ToastKind::Error, L"录屏失败", text);
                }
            }
            RefreshUiAndTray();
            return 0;
        }

        case WM_TIMER:
            switch (wParam) {
                case TIMER_LONG_PRESS:
                    KillTimer(hwnd, TIMER_LONG_PRESS);
                    if (g_shareHeld && !g_longPressFired && g_cfg.enableLongPressRec) {
                        g_longPressFired = true;
                        ToggleRecording();
                    }
                    return 0;

                case TIMER_XINPUT_POLL: {
                    const bool needGuideBackup = (!g_input.IsGameInputActive() && g_cfg.fallbackMode != FALLBACK_GUIDE);
                    g_input.PollXInputFallback(g_cfg.fallbackMode, needGuideBackup);
                    return 0;
                }

                case TIMER_OVERLAY_POLL: {
                    if (g_browser.IsVisible()) {
                        OverlayNavKey nav = g_input.PollOverlayNav();
                        if (nav != OVNAV_NONE) {
                            g_browser.HandleNav(nav);
                            UpdateTimersForCurrentState();
                        }
                        return 0;
                    }
                    if (!g_overlay.IsVisible()) {
                        KillTimer(hwnd, TIMER_OVERLAY_POLL);
                        return 0;
                    }
                    // Edge-triggered Esc key so confirmation mode steps back once before closing overlay
                    const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                    if (escDown && !g_escWasDown) {
                        g_escWasDown = true;
                        g_overlay.HandleBack();
                        UpdateTimersForCurrentState();
                        return 0;
                    }
                    g_escWasDown = escDown;

                    switch (g_input.PollOverlayNav()) {
                        case OVNAV_LEFT:  g_overlay.MoveSelection(-1); break;
                        case OVNAV_RIGHT: g_overlay.MoveSelection(+1); break;
                        case OVNAV_A:     g_overlay.ConfirmSelection(); break;
                        case OVNAV_B:     g_overlay.HandleBack(); UpdateTimersForCurrentState(); break;
                        default: break;
                    }
                    return 0;
                }

                case TIMER_OVERLAY_SHOT:
                    KillTimer(hwnd, TIMER_OVERLAY_SHOT);
                    TriggerScreenshot();
                    return 0;

                case TIMER_RESUME_REINIT_1:
                    KillTimer(hwnd, TIMER_RESUME_REINIT_1);
                    g_input.Reinitialize();
                    g_lastEvent = L"休眠唤醒后已自动恢复监听";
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
                g_tray.ShowContextMenu(g_capture.IsRecording(), g_cfg.autoStart);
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
                case IDM_TRAY_FILE_BROWSER:
                    OpenFileBrowser();
                    return 0;
                case IDM_TRAY_SCREENSHOT:
                    TriggerScreenshot();
                    return 0;
                case IDM_TRAY_TOGGLE_REC:
                    ToggleRecording();
                    return 0;
                case IDM_TRAY_OPEN_FOLDER:
                    OpenSaveFolder();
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
                g_toast.Dismiss();
                g_browser.Hide();
                g_overlay.Hide();
                g_capture.StopRecordingAndWait();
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

    // Suppress OS crash dialogs so Watchdog can recover immediately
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

    // Initialize GDI+ for crisp vector tray icons, Settings UI & Game Bar Overlay
    Gdiplus::GdiplusStartupInput gdipIn{};
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipIn, nullptr);

    g_cfg = Config::Load();
    Config::EnsureDirectoryExists(g_cfg.saveDir);

    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgShowUi  = RegisterWindowMessageW(SHOW_UI_MSG_NAME);

    // Create normal invisible top-level host window (NOT HWND_MESSAGE, so we receive
    // WM_POWERBROADCAST, WM_DEVICECHANGE, WM_INPUT with RIDEV_INPUTSINK, and TaskbarCreated!)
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
        Gdiplus::GdiplusShutdown(gdipToken);
        CoUninitialize();
        ReleaseMutex(hWorkerMutex);
        CloseHandle(hWorkerMutex);
        return 1;
    }

    // Register HID device arrival/removal & lock-screen unlock notifications
    DEV_BROADCAST_DEVICEINTERFACE_W dbi{};
    dbi.dbcc_size       = sizeof(dbi);
    dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    dbi.dbcc_classguid  = GUID_DEVINTERFACE_HID;
    g_hDevNotify = RegisterDeviceNotificationW(g_hHostWnd, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);
    WTSRegisterSessionNotification(g_hHostWnd, NOTIFY_FOR_THIS_SESSION);

    // Initialize Tray & Input Listeners (GameInput + Raw Input HID + XInput probe)
    g_tray.Initialize(g_hHostWnd);
    g_input.Initialize(g_hHostWnd);

    // Build modern dark Settings Window
    UiCallbacks cb{};
    cb.onConfigChanged = [](const AppConfig& newCfg) {
        g_cfg = newCfg;
        Config::EnsureDirectoryExists(g_cfg.saveDir);
        Config::Save(g_cfg);
        RefreshUiAndTray();
    };
    cb.onTakeScreenshot  = []() { TriggerScreenshot(); };
    cb.onToggleRecording = []() { ToggleRecording(); };
    cb.onOpenSaveFolder  = []() { OpenSaveFolder(); };
    cb.onMinimizeToTray  = []() {
        g_ui.HideToTray();
        UpdateTimersForCurrentState();
    };
    cb.onExitApp         = []() { RequestCleanExit(); };

    g_ui.Create(g_hInst, g_hHostWnd, g_tray.GetAppIcon(), g_cfg, std::move(cb));

    // Build Game Bar-style Floating Overlay (triggered by Xbox Guide button)
    OverlayCallbacks ovCb{};
    ovCb.onScreenshot = []() {
        // Delay 90ms after overlay hides so DWM finishes compositing a clean frame without the overlay
        SetTimer(g_hHostWnd, TIMER_OVERLAY_SHOT, 90, nullptr);
    };
    ovCb.onToggleRecording = []() { ToggleRecording(); };
    ovCb.onOpenFileBrowser = []() { OpenFileBrowser(); };
    ovCb.onOpenFolder      = []() { OpenSaveFolder(); };
    ovCb.onKillGame        = [](DWORD pid, const std::wstring& name) { TerminateForegroundGame(pid, name); };
    ovCb.onExitApp         = []() { RequestCleanExit(); };
    ovCb.onClosed          = []() { UpdateTimersForCurrentState(); };
    g_overlay.Create(g_hInst, std::move(ovCb));

    FileBrowserCallbacks fbCb{};
    fbCb.onLaunched = [](const std::wstring& name, const std::wstring& /*path*/, bool isExe, bool ok) {
        if (ok) {
            g_lastEvent = (isExe ? L"已启动：" : L"已打开：") + name;
            if (g_cfg.showNotifications) {
                g_toast.ShowStatus(ToastKind::Success, isExe ? L"正在启动游戏" : L"已打开文件", name);
            }
        } else {
            g_lastEvent = L"无法打开：" + name;
            if (g_cfg.showNotifications) {
                g_toast.ShowStatus(ToastKind::Error, L"打开失败", name);
            }
        }
        RefreshUiAndTray();
    };
    fbCb.onClosed = []() { UpdateTimersForCurrentState(); };
    g_browser.Create(g_hInst, std::move(fbCb));

    g_toast.Create(g_hInst);

    if (recoveredFromCrash) {
        g_lastEvent = L"程序异常后已由守护进程自动拉起并恢复监听";
        if (g_cfg.showNotifications) {
            g_toast.ShowStatus(ToastKind::Success, L"已自动恢复运行", L"守护进程已自动重启并恢复手柄监听");
        }
    }

    if (!startMinimized) {
        g_ui.ShowAndActivate();
    }
    RefreshUiAndTray();

    // Main zero-busy-wait event loop
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Clean teardown
    g_toast.Destroy();
    g_browser.Destroy();
    g_overlay.Destroy();
    g_capture.StopRecordingAndWait();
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

    Gdiplus::GdiplusShutdown(gdipToken);
    CoUninitialize();
    ReleaseMutex(hWorkerMutex);
    CloseHandle(hWorkerMutex);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrev*/, LPWSTR /*lpCmdLine*/, int /*nShowCmd*/) {
    g_hInst = hInstance;

    // Enable Per-Monitor V2 DPI Awareness programmatically (belt-and-suspenders with manifest)
    using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (HMODULE hUser = GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser, "SetProcessDpiAwarenessContext"));
        if (fn) fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    bool isWorker    = false;
    bool minimized   = false;
    bool recovered   = false;
    bool noWatchdog  = false;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--worker") == 0)      isWorker   = true;
            else if (_wcsicmp(argv[i], L"--minimized") == 0) minimized  = true;
            else if (_wcsicmp(argv[i], L"--recovered") == 0) recovered  = true;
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

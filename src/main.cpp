#include "common.h"
#include "config.h"
#include "input_manager.h"
#include "tray.h"
#include "ui_window.h"
#include "overlay.h"
#include "pad_commander.h"
#include "toast.h"
#include "backdrop.h"
#include "gpu_ui.h"
#include "watchdog.h"
#include "spring.h"

#include <shellapi.h>
#include <dbt.h>
#include <wtsapi32.h>
#include <initguid.h>
#include <hidclass.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace {

HINSTANCE            g_hInst               = nullptr;
HWND                 g_hHostWnd            = nullptr;
HDEVNOTIFY           g_hDevNotify          = nullptr;
UINT                 g_msgTaskbar          = 0;
UINT                 g_msgShowUi           = 0;
bool                 g_watchdogActive      = false;

// Remember foreground window before Overlay / PadCommander opens so focus returns seamlessly
HWND                 g_prevGameWnd         = nullptr;
bool                 g_suppressFocusReturn = false;

// Foreground game suspended while a floating surface is open (v6.3 modal freeze).
// XInput has no foreground-exclusive mode, so games keep polling the pad in the
// background no matter who owns focus; freezing the process is the only
// injection-free, driver-free way to truly block pad input from reaching it.
HANDLE               g_suspendedProc       = nullptr;
int                  g_resumeRetryCount    = 0;
ULONGLONG            g_lastShieldMaintainMs = 0;
bool                 g_deferShieldTeardown  = false; // Shield release deferred past close animation
std::wstring         g_freezeStatus; // Last freeze result (diagnostics)
std::atomic<ULONGLONG> g_uiHeartbeatMs{0}; // UI thread liveness for freeze watchdog

// Live NVIDIA recording toggle tracker (synced across Share key, Overlay, Dynamic Island & Tray)
bool                 g_isRecording         = false;
ULONGLONG            g_recStartMs          = 0;
std::wstring         g_lastSavedRecDur;

// Controller connection edge tracker for Dynamic Island "手柄已连接" notification
bool                 g_connInitialized     = false;
bool                 g_wasConnected        = false;
ULONGLONG            g_lastConnToastMs     = 0;
int                  g_trayRetryCount      = 0;
int                  g_focusGuardPulses    = 0;

AppConfig            g_cfg{};
InputManager         g_input;
TrayManager          g_tray;
SettingsWindow       g_ui;
BackdropWindow       g_backdrop;
OverlayWindow        g_overlay;
PadCommanderWindow   g_commander;
ToastWindow          g_toast;

std::atomic<bool>    g_hotkeyBusy{false};

// Share button state machine (deduplicated across GameInput / RawInput / XInput)
bool                 g_srcDown[3]          = {false, false, false};
bool                 g_shareHeld           = false;
bool                 g_longPressFired      = false;
ULONGLONG            g_lastReleaseMs       = 0;

// Xbox Guide (Home) button state machine for floating overlay
bool                 g_guideSrcDown[3]     = {false, false, false};
bool                 g_guideHeld           = false;
ULONGLONG            g_lastGuideToggleMs   = 0;
bool                 g_escWasDown          = false;

LONG WINAPI WorkerUnhandledExceptionFilter(EXCEPTION_POINTERS* /*ep*/) {
    TerminateProcess(GetCurrentProcess(), 0xE0000001u);
    return EXCEPTION_EXECUTE_HANDLER;
}

std::wstring FormatElapsedMMSS(ULONGLONG elapsedMs) {
    const uint64_t sec = elapsedMs / 1000ULL;
    wchar_t buf[24]{};
    swprintf(buf, std::size(buf), L"%02llu:%02llu",
             static_cast<unsigned long long>(sec / 60ULL),
             static_cast<unsigned long long>(sec % 60ULL));
    return buf;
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
    if (fg == g_ui.GetHwnd() && g_ui.IsVisible()) {
        g_prevGameWnd = fg;
        return;
    }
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
        g_freezeStatus = L"FREEZE: NO TARGET (shell/desktop foreground)";
        return info;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) {
        g_freezeStatus = L"FREEZE: NO TARGET (own window foreground)";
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
        g_freezeStatus = L"FREEZE: SKIP protected " + exe;
        return info;
    }

    wchar_t titleBuf[256]{};
    GetWindowTextW(fg, titleBuf, static_cast<int>(std::size(titleBuf)));

    info.hwnd        = fg;
    info.pid         = pid;
    info.exeName     = exe;
    info.windowTitle = titleBuf;
    info.killable    = true;
    return info;
}

// ============================================================================
// Modal game freeze (v6.3)
//
// Why: most games read the pad through XInput, which has no foreground /
// exclusive mode at all. RawInput foreground registration, GameInput focus
// policy and DirectInput exclusive acquire (the v6.2 "shield") therefore
// cannot stop a background game from seeing pad input. Suspending the
// foreground process while the overlay / file manager is open can, without
// injecting into the game or installing a driver. It also stops the game
// from eating GPU/CPU while the overlay animates, which keeps the overlay
// animation smooth under heavy game load.
//
// Safety: the suspended PID + process creation time + exe name are written
// to a recovery file in %TEMP% right after suspending. If this worker
// crashes or is killed while a game is frozen, the next launch resumes it
// (creation time + exe name are re-verified first, so a reused PID is never
// resumed by mistake). Clean exit, system sleep/shutdown and overlay close
// all resume immediately / after a short button-release guard delay.
// ============================================================================

using NtSuspendResumeFn = LONG(NTAPI*)(HANDLE);

NtSuspendResumeFn GetNtSuspendFn() {
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (!hNtdll) return nullptr;
    return reinterpret_cast<NtSuspendResumeFn>(
        reinterpret_cast<void*>(GetProcAddress(hNtdll, "NtSuspendProcess")));
}

NtSuspendResumeFn GetNtResumeFn() {
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (!hNtdll) return nullptr;
    return reinterpret_cast<NtSuspendResumeFn>(
        reinterpret_cast<void*>(GetProcAddress(hNtdll, "NtResumeProcess")));
}

std::wstring SuspendedRecoveryPath() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetTempPathW(static_cast<DWORD>(std::size(buf)), buf);
    std::wstring dir = (len > 0 && len < std::size(buf)) ? std::wstring(buf, len) : std::wstring(L".\\");
    return dir + L"XboxShareCap_suspended.txt";
}

ULONGLONG ProcessCreationQuad(HANDLE hProc) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(hProc, &created, &exited, &kernel, &user)) return 0;
    ULARGE_INTEGER q{};
    q.LowPart  = created.dwLowDateTime;
    q.HighPart = created.dwHighDateTime;
    return q.QuadPart;
}

void WriteSuspendedRecoveryFile(DWORD pid, ULONGLONG creationQuad, const std::wstring& exeName) {
    wchar_t text[1024]{};
    int chars = swprintf(text, std::size(text), L"%lu\n%llu\n%s\n",
                         static_cast<unsigned long>(pid),
                         static_cast<unsigned long long>(creationQuad),
                         exeName.c_str());
    if (chars <= 0) return;
    HANDLE hFile = CreateFileW(SuspendedRecoveryPath().c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(hFile, text, static_cast<DWORD>(chars * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(hFile);
}

void ClearSuspendedRecoveryFile() {
    DeleteFileW(SuspendedRecoveryPath().c_str());
}

// Freeze the current foreground app (the game) until ResumeSuspendedGame().
// Returns true when a process is frozen (or already was). hadTarget reports
// whether there was a freezable foreground app at all, so callers can tell
// "nothing to freeze" (desktop / own window) from "freeze was refused"
// (elevated or anti-cheat-protected game).
bool SuspendCapturedGame(const ForegroundTargetInfo& captured, bool* hadTarget = nullptr) {
    if (hadTarget) *hadTarget = false;
    if (g_hHostWnd) KillTimer(g_hHostWnd, TIMER_RESUME_GAME);
    if (g_suspendedProc) {
        if (hadTarget) *hadTarget = true;
        return true;
    }

    // Freeze whatever external app owned foreground (shell/system
    // processes are already excluded by CaptureForegroundTarget).
    // A fullscreen-coverage check here (v6.3.1) silently skipped
    // windowed / 1080p-on-1600p games, so the game kept seeing the pad.
    const ForegroundTargetInfo& target = captured;
    if (target.pid == 0 || !target.killable) return false;
    if (_wcsicmp(target.exeName.c_str(), L"XboxShareCap.exe") == 0) {
        g_freezeStatus = L"FREEZE: SKIP own exe";
        return false;
    }
    if (hadTarget) *hadTarget = true;

    HANDLE hProc = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION,
                               FALSE, target.pid);
    if (!hProc) {
        g_freezeStatus = L"FREEZE FAIL open err=" + std::to_wstring(GetLastError()) +
                         L" " + target.exeName + L" pid=" + std::to_wstring(target.pid);
        return false;
    }

    // Re-verify identity on the opened handle (guards against PID reuse
    // between capturing the foreground window and opening the process).
    std::wstring exeNow = QueryProcessExeName(target.pid);
    if (!exeNow.empty() && !target.exeName.empty() &&
        _wcsicmp(exeNow.c_str(), target.exeName.c_str()) != 0) {
        CloseHandle(hProc);
        return false;
    }
    if (IsProtectedSystemProcess(exeNow)) {
        CloseHandle(hProc);
        return false;
    }

    auto ntSuspend = GetNtSuspendFn();
    const long ntStatus = ntSuspend ? ntSuspend(hProc) : -1;
    if (!ntSuspend || ntStatus < 0) {
        g_freezeStatus = L"FREEZE FAIL ntstatus=" + std::to_wstring(ntStatus) +
                         L" " + target.exeName + L" pid=" + std::to_wstring(target.pid);
        CloseHandle(hProc);
        return false;
    }
    g_freezeStatus = L"FROZEN " + target.exeName + L" pid=" + std::to_wstring(target.pid);

    g_suspendedProc    = hProc;
    g_resumeRetryCount = 0;
    g_uiHeartbeatMs.store(GetTickCount64());
    static std::atomic<bool> watchdogStarted{false};
    if (!watchdogStarted.exchange(true)) {
        std::thread([]() {
            HANDLE lastRescued = nullptr;
            for (;;) {
                Sleep(500);
                HANDLE h = g_suspendedProc;
                if (!h || h == lastRescued) continue;
                const ULONGLONG hb = g_uiHeartbeatMs.load();
                if (hb != 0 && GetTickCount64() - hb > 4000) {
                    // UI thread has not ticked for 4s while a game is
                    // frozen: it is deadlocked. Resume the game here;
                    // the UI thread's own resume path stays harmless.
                    if (auto fn = GetNtResumeFn()) fn(h);
                    lastRescued = h;
                }
            }
        }).detach();
    }
    WriteSuspendedRecoveryFile(target.pid, ProcessCreationQuad(hProc), target.exeName);
    return true;
}

void ResumeSuspendedGame() {
    if (g_hHostWnd) KillTimer(g_hHostWnd, TIMER_RESUME_GAME);
    if (!g_suspendedProc) return;

    DWORD exitCode = STILL_ACTIVE;
    bool exited = GetExitCodeProcess(g_suspendedProc, &exitCode) && exitCode != STILL_ACTIVE;

    auto ntResume = GetNtResumeFn();
    bool ok = exited || (ntResume && ntResume(g_suspendedProc) >= 0);
    if (ok) {
        CloseHandle(g_suspendedProc);
        g_suspendedProc    = nullptr;
        g_resumeRetryCount = 0;
        ClearSuspendedRecoveryFile();
        return;
    }

    // Resume was refused (should not happen after a successful suspend).
    // Retry a few times, then keep the recovery file so the next launch
    // resumes the game instead of leaving it frozen forever.
    if (++g_resumeRetryCount <= 5 && g_hHostWnd) {
        SetTimer(g_hHostWnd, TIMER_RESUME_GAME, 1000, nullptr);
    } else {
        CloseHandle(g_suspendedProc);
        g_suspendedProc = nullptr;
    }
}

// Resume shortly after the floating surface closes. The delay covers the
// overlay -> file-manager transition (which must stay frozen) and gives the
// user a moment to release the pad buttons so the closing press does not
// bleed into the game the instant it unfreezes.
void ScheduleResumeSuspendedGame() {
    if (!g_suspendedProc) return;
    if (g_overlay.IsWindowShown() || g_commander.IsWindowShown()) return;
    if (g_hHostWnd) {
        SetTimer(g_hHostWnd, TIMER_RESUME_GAME, 150, nullptr);
    } else {
        ResumeSuspendedGame();
    }
}

// If a previous run died while a game was frozen, unfreeze it now.
void RecoverSuspendedGameFromPreviousRun() {
    std::wstring path = SuspendedRecoveryPath();
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return;

    wchar_t buf[1024]{};
    DWORD bytesRead = 0;
    BOOL readOk = ReadFile(hFile, buf, static_cast<DWORD>(sizeof(buf) - sizeof(wchar_t)),
                           &bytesRead, nullptr);
    CloseHandle(hFile);
    if (!readOk || bytesRead == 0) {
        ClearSuspendedRecoveryFile();
        return;
    }
    buf[bytesRead / sizeof(wchar_t)] = L'\0';

    unsigned long pid = 0;
    unsigned long long creationQuad = 0;
    wchar_t exeName[512]{};
    if (swscanf(buf, L"%lu\n%llu\n%511[^\n]", &pid, &creationQuad, exeName) < 2 ||
        pid == 0 || pid == GetCurrentProcessId()) {
        ClearSuspendedRecoveryFile();
        return;
    }

    HANDLE hProc = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION,
                               FALSE, static_cast<DWORD>(pid));
    if (!hProc) {
        ClearSuspendedRecoveryFile(); // Process is gone; nothing left frozen.
        return;
    }

    bool identityOk = true;
    if (creationQuad != 0) {
        ULONGLONG nowQuad = ProcessCreationQuad(hProc);
        if (nowQuad != 0 && nowQuad != creationQuad) identityOk = false;
    }
    if (identityOk && exeName[0] != L'\0') {
        std::wstring exeNow = QueryProcessExeName(static_cast<DWORD>(pid));
        if (!exeNow.empty() && _wcsicmp(exeNow.c_str(), exeName) != 0) identityOk = false;
        if (IsProtectedSystemProcess(exeNow)) identityOk = false;
    }

    if (!identityOk) {
        CloseHandle(hProc);
        ClearSuspendedRecoveryFile();
        return;
    }

    auto ntResume = GetNtResumeFn();
    if (ntResume && ntResume(hProc) >= 0) {
        ClearSuspendedRecoveryFile();
    }
    CloseHandle(hProc);
}

void UpdateTimersForCurrentState();

HWND GetDesiredShieldWindow() {
    if (g_commander.IsWindowShown()) return g_commander.GetHwnd();
    if (g_overlay.IsWindowShown())   return g_overlay.GetHwnd();
    if (g_ui.IsWindowShown()) {
        if (!g_ui.IsVisible() || GetForegroundWindow() == g_ui.GetHwnd()) {
            return g_ui.GetHwnd();
        }
    }
    return nullptr;
}

void SyncForegroundShield(bool force = false) {
    HWND desired = GetDesiredShieldWindow();
    if (g_deferShieldTeardown && !force) {
        if (desired != nullptr && desired == g_input.GetShieldHwnd()) {
            // Reopened the same surface before teardown ran: keep shield.
            g_deferShieldTeardown = false;
            if (g_hHostWnd) KillTimer(g_hHostWnd, TIMER_SHIELD_DEFER);
            return;
        }
        if (desired == nullptr) return; // Teardown timer will release it.
        // A different surface wants the shield: fall through and switch.
        g_deferShieldTeardown = false;
    }
    if (desired != g_input.GetShieldHwnd()) {
        // Entrance-animation guard: setting the shield up (RawInput
        // re-register, GameInput policy, DirectInput enumerate/acquire)
        // runs on the UI thread and used to land exactly on the first
        // overlay frames, making the entrance stutter (v6.2/v6.3).
        // The game is frozen meanwhile (or this is the desktop), and pad
        // navigation polls XInput directly, so deferring the shield by
        // ~450ms costs nothing and lets the spring settle first.
        if (desired != nullptr && !force && g_hHostWnd) {
            ULONGLONG showTick = 0;
            if (g_commander.IsVisible())    showTick = g_commander.GetShowTickMs();
            else if (g_overlay.IsVisible()) showTick = g_overlay.GetShowTickMs();
            const ULONGLONG nowMs = GetTickCount64();
            if (showTick != 0 && nowMs - showTick < 450) {
                SetTimer(g_hHostWnd, TIMER_SHIELD_DEFER,
                         static_cast<UINT>(450 - (nowMs - showTick)), nullptr);
                return;
            }
        }
        if (desired == nullptr && g_hHostWnd) {
            KillTimer(g_hHostWnd, TIMER_SHIELD_DEFER);
        }
        if (desired != nullptr && g_input.GetShieldHwnd() == nullptr) {
            g_input.ResetOverlayNavState();
            g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        }
        g_input.SetForegroundShield(desired);
    }
}

void EnforceModalForegroundIfNeeded() {
    // Never fight for foreground while the game is frozen: attaching our
    // UI thread to a suspended process thread deadlocks the UI (v6.3.0
    // froze the whole PC this way). The overlay already owns foreground
    // before the freeze happens; if it somehow does not, leave it.
    if (g_suspendedProc) return;
    if (g_tray.IsMenuOpen() || g_commander.IsModalShellBusy()) return;

    HWND      modalHwnd = nullptr;
    ULONGLONG showTick  = 0;
    bool      isCmd     = false;

    if (g_commander.IsVisible()) {
        modalHwnd = g_commander.GetHwnd();
        showTick  = g_commander.GetShowTickMs();
        isCmd     = true;
    } else if (g_overlay.IsVisible()) {
        modalHwnd = g_overlay.GetHwnd();
        showTick  = g_overlay.GetShowTickMs();
    } else {
        return;
    }

    if (!modalHwnd || GetForegroundWindow() == modalHwnd) return;

    const bool userKeySwitch =
        ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) ||
        ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
        ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

    bool userMouseOutside = false;
    if ((GetTickCount64() - showTick > 320) &&
        (((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
         ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0))) {
        POINT pt{};
        RECT  wr{};
        if (GetCursorPos(&pt) && GetWindowRect(modalHwnd, &wr) && !PtInRect(&wr, pt)) {
            userMouseOutside = true;
        }
    }

    if (userKeySwitch || userMouseOutside) {
        g_backdrop.Hide();
        if (isCmd) g_commander.Hide();
        else       g_overlay.Hide();
    } else {
        ForceForegroundWindow(modalHwnd);
        SyncForegroundShield();
        g_input.MaintainForegroundShield();
    }
}

void OnFloatingSurfaceClosed() {
    if (g_overlay.IsWindowShown() || g_commander.IsWindowShown()) return;
    g_backdrop.Hide();
    g_toast.SetSuppressedByOverlay(false);
    // Defer shield teardown (RawInput re-register, GameInput policy,
    // DirectInput unacquire) and foreground restore until the close /
    // backdrop fade animation has finished: doing them synchronously in
    // FinishHide stalled the last animation frames (close stutter).
    // Order is preserved in the timer: shield release first, then focus
    // restore, so the game still sees the controller free on activation.
    // Foreground restore must also wait until after the game resume:
    // restoring focus to a still-frozen game deadlocks the UI thread
    // (see EnforceModalForegroundIfNeeded).
    if (g_suspendedProc) {
        ScheduleResumeSuspendedGame();
    }
    if (g_input.GetShieldHwnd() != nullptr && g_hHostWnd) {
        g_deferShieldTeardown = true;
        SetTimer(g_hHostWnd, TIMER_SHIELD_DEFER, 400, nullptr);
    } else if (!g_suspendedProc) {
        MaybeRestorePreviousForeground();
    }
    UpdateTimersForCurrentState();
}

void SendNvidiaHotkey(WORD vkKey, LPARAM stateTag) {
    bool expected = false;
    if (!g_hotkeyBusy.compare_exchange_strong(expected, true)) {
        return;
    }

    HWND notifyWnd = g_hHostWnd;
    std::thread([vkKey, stateTag, notifyWnd]() {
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

        // Wait 200ms after Alt+F1 so NVIDIA captures a 100% clean frame before Dynamic Island appears
        Sleep(vkKey == VK_F1 ? 200 : 30);

        g_hotkeyBusy.store(false);
        if (notifyWnd && IsWindow(notifyWnd)) {
            PostMessageW(notifyWnd, WM_APP_HOTKEY_DONE, static_cast<WPARAM>(vkKey), stateTag);
        }
    }).detach();
}

void TriggerNvidiaScreenshot() {
    SendNvidiaHotkey(VK_F1, 0);
}

void TriggerNvidiaRecord() {
    if (g_hotkeyBusy.load()) return;

    if (!g_isRecording) {
        g_isRecording = true;
        g_recStartMs  = GetTickCount64();
        g_overlay.SetRecordingState(true, g_recStartMs);
        SendNvidiaHotkey(VK_F9, 1);
    } else {
        const ULONGLONG elapsed = (GetTickCount64() >= g_recStartMs) ? (GetTickCount64() - g_recStartMs) : 0;
        g_lastSavedRecDur = FormatElapsedMMSS(elapsed);
        g_isRecording     = false;
        g_recStartMs      = 0;
        g_overlay.SetRecordingState(false, 0);
        SendNvidiaHotkey(VK_F9, 0);
    }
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
    g_backdrop.HideImmediate();
    g_input.StopHaptics();
    g_toast.Dismiss();
    if (!InvokeSetSuspendState(false) && g_cfg.showNotifications) {
        g_toast.ShowBanner(IslandIcon::Error, L"睡眠失败");
    }
}

void TriggerSystemHibernate() {
    g_suppressFocusReturn = true;
    g_backdrop.HideImmediate();
    g_input.StopHaptics();
    g_toast.Dismiss();
    if (!InvokeSetSuspendState(true) && g_cfg.showNotifications) {
        g_toast.ShowBanner(IslandIcon::Error, L"未启用休眠功能");
    }
}

void TriggerSystemShutdown() {
    g_suppressFocusReturn = true;
    ResumeSuspendedGame(); // Let the game close cleanly during shutdown.
    g_backdrop.HideImmediate();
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
            g_toast.ShowBanner(IslandIcon::Error, L"关机失败");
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
            g_toast.ShowBanner(IslandIcon::Check, L"Steam 大屏幕");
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
            g_toast.ShowBanner(IslandIcon::Check, L"Steam 大屏幕");
        }
    } else if (g_cfg.showNotifications) {
        g_toast.ShowBanner(IslandIcon::Error, L"未找到 Steam");
    }
}

void UpdateTimersForCurrentState() {
    if (!g_hHostWnd) return;

    SyncForegroundShield();

    const bool needGuideBackup = (!g_input.IsGameInputActive() && g_cfg.fallbackMode != FALLBACK_GUIDE);
    if (g_cfg.fallbackMode != FALLBACK_NONE || needGuideBackup) {
        SetTimer(g_hHostWnd, TIMER_XINPUT_POLL, 35, nullptr);
    } else {
        KillTimer(g_hHostWnd, TIMER_XINPUT_POLL);
    }

    if (g_input.GetShieldHwnd() != nullptr ||
        g_overlay.IsWindowShown() ||
        g_commander.IsWindowShown()) {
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

    if (!g_connInitialized) {
        g_connInitialized = true;
        g_wasConnected    = st.connected;
    } else if (!g_wasConnected && st.connected) {
        const ULONGLONG now = GetTickCount64();
        if (now - g_lastConnToastMs > 2000) {
            g_lastConnToastMs = now;
            if (g_cfg.showNotifications) {
                std::wstring label = st.viaBluetooth    ? L"Xbox 手柄已连接 · 蓝牙"
                                   : st.viaUsbOrAdapter ? L"Xbox 手柄已连接 · USB"
                                                        : L"Xbox 手柄已连接";
                g_toast.ShowBanner(IslandIcon::Gamepad, label, 2800);
            }
            PlayHapticIfEnabled(HapticCue::DoublePulse);
        }
    }
    g_wasConnected = st.connected;

    g_ui.UpdateState(g_cfg, st);
    std::wstring tip = st.connected ? (L"已连接：" + st.deviceHint) : L"等待手柄连接";
    if (g_isRecording) tip += L" · 正在录屏";
    g_tray.SetTooltip(tip);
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
            g_toast.ShowBanner(IslandIcon::Error, L"结束失败：" + label);
        }
        return;
    }

    BOOL ok = TerminateProcess(hProc, 1);
    CloseHandle(hProc);

    if (g_cfg.showNotifications) {
        g_toast.ShowBanner(ok ? IslandIcon::Check : IslandIcon::Error,
                           (ok ? L"已结束 " : L"结束失败：") + label);
    }
}

void OpenFileManager() {
    const bool fromOverlay = g_overlay.IsWindowShown();
    if (!fromOverlay) {
        RememberPreviousForegroundIfExternal();
    }
    // Capture before showing; freeze after the commander owns foreground
    // (freezing first deadlocks the focus steal -- see ToggleOverlay).
    // No-op when coming from the overlay, which already froze the game;
    // also cancels any pending resume from the overlay closing.
    ForegroundTargetInfo target = CaptureForegroundTarget();

    g_toast.SetSuppressedByOverlay(true);
    g_input.ResetOverlayNavState();
    g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;

    g_backdrop.ShowOnMonitor(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTONEAREST), g_commander.GetHwnd());
    g_commander.Show();
    SuspendCapturedGame(target);

    if (fromOverlay) {
        g_suppressFocusReturn = true;
        g_overlay.HideImmediate();
        g_suppressFocusReturn = false;
    }
    UpdateTimersForCurrentState();
}

void ToggleOverlay() {
    if (g_commander.IsVisible()) {
        PlayHapticIfEnabled(HapticCue::Tick);
        g_backdrop.Hide();
        g_commander.Hide();
    } else if (g_overlay.IsVisible()) {
        PlayHapticIfEnabled(HapticCue::Tick);
        g_backdrop.Hide();
        g_overlay.Hide();
    } else {
        RememberPreviousForegroundIfExternal();
        g_suppressFocusReturn = false;
        g_input.ResetOverlayNavState();
        g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        ForegroundTargetInfo target = CaptureForegroundTarget();
        g_overlay.SetForegroundTarget(target);
        g_overlay.SetRecordingState(g_isRecording, g_recStartMs);
        g_toast.SetSuppressedByOverlay(true);
        PlayHapticIfEnabled(HapticCue::Tick);
        g_backdrop.ShowOnMonitor(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTONEAREST), g_overlay.GetHwnd());
        g_overlay.Show();
        // Freeze the game only AFTER the overlay owns foreground.
        // Freezing first and then stealing focus deadlocks: the focus
        // steal attaches our UI thread to the frozen game thread.
        // The freeze is what actually blocks pad input (XInput cannot
        // be fenced off by focus) and frees GPU/CPU for the animation.
        SuspendCapturedGame(target);
        g_overlay.SetFreezeStatus(std::wstring(L"v") + APP_VERSION + L" " + g_freezeStatus);
    }
    UpdateTimersForCurrentState();
}

void RequestCleanExit() {
    g_suppressFocusReturn = true;
    ResumeSuspendedGame();
    g_input.SetForegroundShield(nullptr);
    g_input.StopHaptics();
    g_toast.Dismiss();
    g_backdrop.HideImmediate();
    g_commander.HideImmediate();
    g_overlay.HideImmediate();
    PostQuitMessage(0);
}

void FireShareCaptureAction(bool isRecord) {
    PlayHapticIfEnabled(isRecord ? HapticCue::DoublePulse : HapticCue::Shutter);
    const bool uiWasOpen = g_overlay.IsWindowShown() || g_commander.IsWindowShown();
    if (uiWasOpen) {
        g_suppressFocusReturn = false;
        g_backdrop.HideImmediate();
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
        // Defeat Steam's delayed Guide-button-release focus steal ("Guide Button Focuses Steam")
        if (g_overlay.IsVisible() || g_commander.IsVisible()) {
            EnforceModalForegroundIfNeeded();
            g_focusGuardPulses = 6;
            SetTimer(g_hHostWnd, TIMER_FOCUS_GUARD, 45, nullptr);
        }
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
        case WM_APP_VSYNC:
            VsyncPacer::Instance().AckFrame();
            g_backdrop.StepAnimation();
            g_overlay.StepAnimation();
            g_commander.StepAnimation();
            g_ui.StepAnimation();
            g_toast.StepAnimation();
            return 0;

        case WM_APP_ENFORCE_FOCUS:
            EnforceModalForegroundIfNeeded();
            UpdateTimersForCurrentState();
            return 0;

        case WM_APP_UI_ACTIVATE:
            SyncForegroundShield();
            UpdateTimersForCurrentState();
            return 0;

        case WM_INPUT:
            g_input.HandleRawInput(reinterpret_cast<HRAWINPUT>(lParam));
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_INPUT_DEVICE_CHANGE:
            g_input.HandleDeviceChange(wParam, reinterpret_cast<HANDLE>(lParam));
            SetTimer(hwnd, TIMER_CONN_DEBOUNCE, 550, nullptr);
            return 0;

        case WM_DEVICECHANGE:
            if (wParam == DBT_DEVICEARRIVAL ||
                wParam == DBT_DEVICEREMOVECOMPLETE ||
                wParam == DBT_DEVNODES_CHANGED) {
                SystemVolumeControl::Invalidate();
                RefreshUiAndTray();
                g_commander.RefreshIfOnDrives();
                SetTimer(hwnd, TIMER_CONN_DEBOUNCE, 550, nullptr);
            }
            return TRUE;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                g_suppressFocusReturn = true;
                g_isRecording = false;
                g_recStartMs  = 0;
                g_overlay.SetRecordingState(false, 0);
                g_input.SetForegroundShield(nullptr);
                g_input.StopHaptics();
                g_toast.Dismiss();
                g_backdrop.HideImmediate();
                g_commander.HideImmediate();
                g_overlay.HideImmediate();
                g_srcDown[0] = g_srcDown[1] = g_srcDown[2] = false;
                g_guideSrcDown[0] = g_guideSrcDown[1] = g_guideSrcDown[2] = false;
                g_shareHeld = false;
                g_guideHeld = false;
                KillTimer(hwnd, TIMER_LONG_PRESS);
                KillTimer(hwnd, TIMER_SHOT_SAVED);
                KillTimer(hwnd, TIMER_CONN_DEBOUNCE);
                KillTimer(hwnd, TIMER_FOCUS_GUARD);
                UpdateTimersForCurrentState();
                return TRUE;
            }
            if (wParam == PBT_APMRESUMEAUTOMATIC ||
                wParam == PBT_APMRESUMESUSPEND ||
                wParam == PBT_APMRESUMECRITICAL) {
                SystemVolumeControl::Invalidate();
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

        case WM_APP_HOTKEY_DONE: {
            const WORD vk = static_cast<WORD>(wParam);
            if (vk == VK_F1) {
                if (g_cfg.showNotifications) {
                    g_toast.ShowBanner(IslandIcon::Camera, L"正在截图", 2000);
                    SetTimer(hwnd, TIMER_SHOT_SAVED, 520, nullptr);
                }
            } else if (vk == VK_F9) {
                const bool started = (lParam != 0);
                if (g_cfg.showNotifications) {
                    if (started) {
                        g_toast.StartRecordingIsland(g_recStartMs);
                    } else {
                        std::wstring msgTxt = g_lastSavedRecDur.empty()
                            ? L"录屏已保存"
                            : (L"录屏已保存 · " + g_lastSavedRecDur);
                        g_toast.StopRecordingIsland(msgTxt);
                    }
                }
                RefreshUiAndTray();
            }
            return 0;
        }

        case WM_TIMER:
            switch (wParam) {
                case TIMER_HAPTIC_STEP:
                    g_input.OnHapticTimer();
                    return 0;

                case TIMER_FOCUS_GUARD:
                    EnforceModalForegroundIfNeeded();
                    if (--g_focusGuardPulses <= 0 || (!g_overlay.IsVisible() && !g_commander.IsVisible())) {
                        KillTimer(hwnd, TIMER_FOCUS_GUARD);
                    }
                    return 0;

                case TIMER_RESUME_GAME:
                    KillTimer(hwnd, TIMER_RESUME_GAME);
                    // A floating surface may have reopened since this was
                    // scheduled; only unfreeze when nothing modal is up.
                    if (!g_overlay.IsWindowShown() && !g_commander.IsWindowShown()) {
                        ResumeSuspendedGame();
                        if (!g_suspendedProc) {
                            MaybeRestorePreviousForeground();
                        }
                    }
                    return 0;

                case TIMER_SHOT_SAVED:
                    KillTimer(hwnd, TIMER_SHOT_SAVED);
                    if (g_cfg.showNotifications) {
                        g_toast.ShowBanner(IslandIcon::Check, L"已保存截图", 1500);
                    }
                    return 0;

                case TIMER_CONN_DEBOUNCE:
                    KillTimer(hwnd, TIMER_CONN_DEBOUNCE);
                    RefreshUiAndTray();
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
                    // Focus/shield maintenance is throttled to ~4Hz: running
                    // it every 16ms on the UI thread (GameInput reads,
                    // DirectInput Poll/Acquire retries, foreground fights)
                    // starved the vsync animation frames and made the
                    // overlay stutter under game load in v6.2. Pad polling
                    // below stays at 16ms; it is cheap XInput reads only.
                    const ULONGLONG nowMs = GetTickCount64();
                    g_uiHeartbeatMs.store(nowMs);
                    const bool closingNow =
                        (g_overlay.IsWindowShown() && !g_overlay.IsVisible()) ||
                        (g_commander.IsWindowShown() && !g_commander.IsVisible());
                    if (!closingNow && nowMs - g_lastShieldMaintainMs >= 250) {
                        g_lastShieldMaintainMs = nowMs;
                        EnforceModalForegroundIfNeeded();
                        SyncForegroundShield();
                        g_input.MaintainForegroundShield();
                    }

                    const bool cmdVis = g_commander.IsVisible();
                    const bool ovVis  = g_overlay.IsVisible();
                    const bool uiVis  = (!cmdVis && !ovVis && g_ui.IsVisible() &&
                                         GetForegroundWindow() == g_ui.GetHwnd());

                    if (!cmdVis && !ovVis && !uiVis) {
                        if (g_input.GetShieldHwnd() == nullptr) {
                            KillTimer(hwnd, TIMER_OVERLAY_POLL);
                            return 0;
                        }
                        // Closing button-release guard active: keep shield locked without dispatching new actions
                        g_input.PollOverlayNav();
                        return 0;
                    }

                    if (!g_input.IsGamepadActiveRecently(280)) {
                        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                        if (escDown && !g_escWasDown) {
                            g_escWasDown = true;
                            if (cmdVis)      g_commander.HandleNav(OVNAV_B);
                            else if (ovVis)  g_overlay.HandleBack();
                            else if (uiVis)  g_ui.HandleNav(OVNAV_B);
                            UpdateTimersForCurrentState();
                            return 0;
                        }
                        g_escWasDown = escDown;
                    } else {
                        g_escWasDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                    }

                    OverlayNavKey nav = g_input.PollOverlayNav();
                    if (nav != OVNAV_NONE) {
                        if (cmdVis)      g_commander.HandleNav(nav);
                        else if (ovVis)  g_overlay.HandleNav(nav);
                        else if (uiVis)  g_ui.HandleNav(nav);
                        UpdateTimersForCurrentState();
                    }
                    return 0;
                }

                case TIMER_SHIELD_DEFER: {
                    KillTimer(hwnd, TIMER_SHIELD_DEFER);
                    const bool wasTeardown = g_deferShieldTeardown;
                    g_deferShieldTeardown = false;
                    SyncForegroundShield(true);
                    if (wasTeardown && !g_suspendedProc &&
                        !g_overlay.IsWindowShown() && !g_commander.IsWindowShown()) {
                        MaybeRestorePreviousForeground();
                    }
                    UpdateTimersForCurrentState();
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

                case TIMER_TRAY_RETRY:
                    if (g_tray.IsAdded() || ++g_trayRetryCount > 30) {
                        KillTimer(hwnd, TIMER_TRAY_RETRY);
                    } else {
                        g_tray.Restore();
                        if (g_tray.IsAdded()) {
                            KillTimer(hwnd, TIMER_TRAY_RETRY);
                            RefreshUiAndTray();
                        }
                    }
                    return 0;
            }
            break;

        case WM_APP_TRAY:
            if (lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONUP) {
                g_ui.ShowAndActivate();
                RefreshUiAndTray();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                g_tray.ShowContextMenu(g_cfg.autoStart, g_isRecording);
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
                    {
                        ForegroundTargetInfo target = CaptureForegroundTarget();
                        g_toast.SetSuppressedByOverlay(true);
                        g_backdrop.ShowOnMonitor(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTONEAREST), g_overlay.GetHwnd());
                        g_overlay.ShowShutdownConfirm();
                        SuspendCapturedGame(target);
                    }
                    UpdateTimersForCurrentState();
                    return 0;
                case IDM_TRAY_AUTOSTART: {
                    const bool want = !g_cfg.autoStart;
                    g_cfg.autoStart = want;
                    const bool ok     = Config::Save(g_cfg, true);
                    const bool actual = Config::IsAutoStartEnabled();
                    if (!ok || actual != want) {
                        g_cfg.autoStart = actual;
                        g_toast.ShowBanner(IslandIcon::Error, L"开机自启写入失败（可能被安全软件拦截）", 3200);
                    } else if (g_cfg.showNotifications) {
                        g_toast.ShowBanner(IslandIcon::Check,
                                           actual ? L"已开启静默开机自启" : L"已关闭开机自启", 2200);
                    }
                    RefreshUiAndTray();
                    return 0;
                }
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
                ResumeSuspendedGame();
                g_input.SetForegroundShield(nullptr);
                g_input.StopHaptics();
                g_toast.Dismiss();
                g_backdrop.HideImmediate();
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

    // If a previous run died while a game was frozen by the overlay,
    // unfreeze it before doing anything else.
    RecoverSuspendedGameFromPreviousRun();

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GpuEngine::Instance().Initialize();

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
        GpuEngine::Instance().Shutdown();
        CoUninitialize();
        ReleaseMutex(hWorkerMutex);
        CloseHandle(hWorkerMutex);
        return 1;
    }

    // Allow Explorer TaskbarCreated & non-elevated ShowUI wakeups even if running elevated
    {
        using ChangeWndMsgFilterExFn = BOOL(WINAPI*)(HWND, UINT, DWORD, PCHANGEFILTERSTRUCT);
        if (HMODULE hUser = GetModuleHandleW(L"user32.dll")) {
            auto fn = reinterpret_cast<ChangeWndMsgFilterExFn>(
                reinterpret_cast<void*>(GetProcAddress(hUser, "ChangeWindowMessageFilterEx")));
            if (fn) {
                if (g_msgTaskbar) fn(g_hHostWnd, g_msgTaskbar, MSGFLT_ALLOW, nullptr);
                if (g_msgShowUi)  fn(g_hHostWnd, g_msgShowUi,  MSGFLT_ALLOW, nullptr);
            }
        }
    }

    VsyncPacer::Instance().Start(g_hHostWnd);

    DEV_BROADCAST_DEVICEINTERFACE_W dbi{};
    dbi.dbcc_size       = sizeof(dbi);
    dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    dbi.dbcc_classguid  = GUID_DEVINTERFACE_HID;
    g_hDevNotify = RegisterDeviceNotificationW(g_hHostWnd, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);
    WTSRegisterSessionNotification(g_hHostWnd, NOTIFY_FOR_THIS_SESSION);

    g_tray.Initialize(g_hHostWnd);
    if (!g_tray.IsAdded()) {
        g_trayRetryCount = 0;
        SetTimer(g_hHostWnd, TIMER_TRAY_RETRY, 2000, nullptr);
    }
    g_input.Initialize(g_hHostWnd);

    // Full-screen GPU Backdrop behind Overlay & PadCommander
    g_backdrop.Create(g_hInst, []() {
        g_backdrop.Hide();
        if (g_commander.IsVisible())    g_commander.Hide();
        else if (g_overlay.IsVisible()) g_overlay.Hide();
    });

    // Settings Cyberdeck Terminal
    UiCallbacks uiCb{};
    uiCb.onConfigChanged = [](const AppConfig& newCfg) {
        const bool turnedOnHaptics  = (!g_cfg.enableHaptics && newCfg.enableHaptics);
        const bool turnedOffNotify  = (g_cfg.showNotifications && !newCfg.showNotifications);
        const bool turnedOnNotify   = (!g_cfg.showNotifications && newCfg.showNotifications);
        const bool autoStartChanged = (g_cfg.autoStart != newCfg.autoStart);
        const bool wantAutoStart    = newCfg.autoStart;
        g_cfg = newCfg;
        if (!g_cfg.enableHaptics) g_input.StopHaptics();
        else if (turnedOnHaptics) g_input.PlayHaptic(HapticCue::Tick);
        if (turnedOffNotify) g_toast.Dismiss();
        else if (turnedOnNotify && g_isRecording) g_toast.StartRecordingIsland(g_recStartMs);

        const bool saveOk = Config::Save(g_cfg, autoStartChanged);
        if (autoStartChanged) {
            const bool actual = Config::IsAutoStartEnabled();
            if (!saveOk || actual != wantAutoStart) {
                g_cfg.autoStart = actual;
                g_toast.ShowBanner(IslandIcon::Error, L"开机自启写入失败（可能被安全软件拦截）", 3200);
            } else if (g_cfg.showNotifications) {
                g_toast.ShowBanner(IslandIcon::Check,
                                   actual ? L"已开启静默开机自启" : L"已关闭开机自启", 2200);
            }
        }
        RefreshUiAndTray();
    };
    uiCb.onPreviewOverlay = []() {
        if (!g_overlay.IsVisible()) {
            ToggleOverlay();
        }
    };
    uiCb.onMinimizeToTray = []() {
        g_ui.HideToTray();
        UpdateTimersForCurrentState();
    };
    uiCb.onExitApp                 = []() { RequestCleanExit(); };
    uiCb.onHaptic                  = [](HapticCue cue) { PlayHapticIfEnabled(cue); };
    uiCb.onClosed                  = []() { SyncForegroundShield(); UpdateTimersForCurrentState(); };
    uiCb.isGamepadActiveRecently   = []() { return g_input.IsGamepadActiveRecently(280); };
    uiCb.areGamepadButtonsDown     = []() { return g_input.AreAnyGamepadButtonsDown(); };
    g_ui.Create(g_hInst, g_hHostWnd, g_tray.GetAppIcon(), g_cfg, std::move(uiCb));

    // Xbox Guide 2077 Kiroshi Floating HUD
    OverlayCallbacks ovCb{};
    ovCb.onScreenshot = []() {
        SetTimer(g_hHostWnd, TIMER_OVERLAY_SHOT, 110, nullptr);
    };
    ovCb.onToggleRecording = []() {
        SetTimer(g_hHostWnd, TIMER_OVERLAY_REC, 110, nullptr);
    };
    ovCb.onLaunchSteamBigPicture   = []() { LaunchSteamBigPicture(); };
    ovCb.onOpenFileManager         = []() { OpenFileManager(); };
    ovCb.onKillGame                = [](DWORD pid, const std::wstring& name) { TerminateForegroundGame(pid, name); };
    ovCb.onSleep                   = []() { TriggerSystemSleep(); };
    ovCb.onHibernate               = []() { TriggerSystemHibernate(); };
    ovCb.onShutdown                = []() { TriggerSystemShutdown(); };
    ovCb.onHaptic                  = [](HapticCue cue) { PlayHapticIfEnabled(cue); };
    ovCb.onClosed                  = []() { OnFloatingSurfaceClosed(); };
    ovCb.isGamepadActiveRecently   = []() { return g_input.IsGamepadActiveRecently(280); };
    ovCb.areGamepadButtonsDown     = []() { return g_input.AreAnyGamepadButtonsDown(); };
    g_overlay.Create(g_hInst, g_hHostWnd, g_tray.GetAppIcon(), std::move(ovCb));

    // Integrated PadCommander Dual-Pane File Manager (MIT)
    PadCommanderCallbacks cmdCb{};
    cmdCb.onLaunched = [](const std::wstring& name, const std::wstring& /*path*/, bool /*isExe*/, bool ok) {
        if (ok) g_suppressFocusReturn = true;
        if (g_cfg.showNotifications) {
            g_toast.ShowBanner(ok ? IslandIcon::Check : IslandIcon::Error,
                               ok ? (L"已启动 " + name) : (L"打开失败：" + name));
        }
    };
    cmdCb.onStatusToast = [](const std::wstring& title, bool isError) {
        if (g_cfg.showNotifications) {
            g_toast.ShowBanner(isError ? IslandIcon::Error : IslandIcon::Check, title);
        }
    };
    cmdCb.onPathsChanged = [](const std::wstring& leftDir, const std::wstring& rightDir) {
        if (g_cfg.leftPaneDir != leftDir || g_cfg.rightPaneDir != rightDir) {
            g_cfg.leftPaneDir  = leftDir;
            g_cfg.rightPaneDir = rightDir;
            Config::Save(g_cfg, false);
        }
    };
    cmdCb.onHaptic                 = [](HapticCue cue) { PlayHapticIfEnabled(cue); };
    cmdCb.onClosed                 = []() { OnFloatingSurfaceClosed(); };
    cmdCb.isGamepadActiveRecently  = []() { return g_input.IsGamepadActiveRecently(280); };
    cmdCb.areGamepadButtonsDown    = []() { return g_input.AreAnyGamepadButtonsDown(); };
    g_commander.SetInitialPaths(g_cfg.leftPaneDir, g_cfg.rightPaneDir);
    g_commander.Create(g_hInst, g_hHostWnd, g_tray.GetAppIcon(), std::move(cmdCb));

    // Top-Center Enlarged 2077 Kiroshi Dynamic Island
    g_toast.Create(g_hInst);

    if (recoveredFromCrash && g_cfg.showNotifications) {
        g_toast.ShowBanner(IslandIcon::Check, L"已自动恢复运行");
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

    ResumeSuspendedGame();
    g_toast.Destroy();
    g_commander.Destroy();
    g_overlay.Destroy();
    g_backdrop.Destroy();
    g_ui.Destroy();
    VsyncPacer::Instance().Stop();
    g_input.Shutdown();
    g_tray.Shutdown();
    WTSUnRegisterSessionNotification(g_hHostWnd);
    if (g_hDevNotify) {
        UnregisterDeviceNotification(g_hDevNotify);
        g_hDevNotify = nullptr;
    }
    DestroyWindow(g_hHostWnd);
    g_hHostWnd = nullptr;

    SystemVolumeControl::Invalidate();
    GpuEngine::Instance().Shutdown();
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
            if (_wcsicmp(argv[i], L"--worker") == 0) isWorker = true;
            else if (_wcsicmp(argv[i], L"--minimized") == 0 ||
                     _wcsicmp(argv[i], L"-minimized")  == 0 ||
                     _wcsicmp(argv[i], L"/minimized")  == 0 ||
                     _wcsicmp(argv[i], L"--silent")    == 0 ||
                     _wcsicmp(argv[i], L"--autostart") == 0) minimized = true;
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

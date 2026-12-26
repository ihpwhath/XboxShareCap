#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>
#include <cstdint>
#include <string>

// Application identity
inline constexpr wchar_t APP_NAME[]         = L"XboxShareCap";
inline constexpr wchar_t APP_TITLE[]        = L"XboxShareCap";
inline constexpr wchar_t APP_VERSION[]      = L"4.0.0";
inline constexpr wchar_t WATCHDOG_MUTEX[]   = L"Local\\XboxShareCap_Watchdog_SingleInstance_v1";
inline constexpr wchar_t WORKER_MUTEX[]     = L"Local\\XboxShareCap_Worker_SingleInstance_v1";
inline constexpr wchar_t SHOW_UI_MSG_NAME[] = L"XboxShareCap_ShowSettingsWindow_v1";

// Custom window messages (main worker window)
enum AppMessages : UINT {
    WM_APP_TRAY              = WM_APP + 1,
    WM_APP_SHARE_STATE       = WM_APP + 2,  // WPARAM: 1=down 0=up, LPARAM: InputSource
    WM_APP_DEVICE_REFRESH    = WM_APP + 3,
    WM_APP_REINIT_INPUT      = WM_APP + 4,
    WM_APP_GUIDE_STATE       = WM_APP + 5,  // WPARAM: 1=down 0=up, LPARAM: InputSource
};

// Timer IDs
enum AppTimers : UINT_PTR {
    TIMER_LONG_PRESS         = 1001,
    TIMER_XINPUT_POLL        = 1002,
    TIMER_RESUME_REINIT_1    = 1003,
    TIMER_RESUME_REINIT_2    = 1004,
    TIMER_UI_REFRESH         = 1005,
    TIMER_UI_ANIM            = 1006,
    TIMER_OVERLAY_POLL       = 1007,
    TIMER_OVERLAY_SHOT       = 1008,
    TIMER_OVERLAY_CLOCK      = 1009,
    TIMER_OVERLAY_ANIM       = 1010,
    TIMER_TOAST_ANIM         = 1011,
    TIMER_COMMANDER_ANIM     = 1012,
    TIMER_OVERLAY_REC        = 1013,
    TIMER_HAPTIC_STEP        = 1014,
};

enum OverlayNavKey : int {
    OVNAV_NONE  = 0,
    OVNAV_LEFT  = 1,
    OVNAV_RIGHT = 2,
    OVNAV_UP    = 3,
    OVNAV_DOWN  = 4,
    OVNAV_A     = 5,
    OVNAV_B     = 6,
    OVNAV_X     = 7,
    OVNAV_Y     = 8,
    OVNAV_LB    = 9,
    OVNAV_RB    = 10,
};

enum class HapticCue : int {
    Tick        = 0, // Ultra-crisp 14ms navigation detent
    Confirm     = 1, // Crisp 22ms action press
    Shutter     = 2, // Camera shutter click for Alt+F1 screenshot
    DoublePulse = 3, // Distinct double-tap for Alt+F9 recording toggle
    Warning     = 4, // Low-frequency thump for destructive confirmation (Kill Game / Shutdown)
};

enum InputSource : int {
    SRC_GAMEINPUT = 0,
    SRC_RAWINPUT  = 1,
    SRC_XINPUT    = 2,
};

enum FallbackMode : int {
    FALLBACK_NONE      = 0,  // Share button only (default)
    FALLBACK_VIEW_MENU = 1,  // View + Menu combo via XInput
    FALLBACK_GUIDE     = 2,  // Xbox Guide button via XInputGetStateEx (ordinal 100)
};

struct AppConfig {
    bool         enableLongPressRec = true;  // Long press Share -> NVIDIA Alt+F9
    bool         autoStart          = false; // HKCU Run (default OFF)
    bool         showNotifications  = true;  // Minimal dark floating toast
    bool         enableHaptics      = true;  // Subtle Apple-Taptic-style controller micro-haptics
    int          longPressMs        = 600;   // Threshold for long press
    int          fallbackMode       = FALLBACK_NONE;
    std::wstring leftPaneDir;                // Persisted PadCommander left pane path
    std::wstring rightPaneDir;               // Persisted PadCommander right pane path
};

struct ControllerStatus {
    bool connected           = false;
    int  connectedCount      = 0;
    bool viaBluetooth        = false;
    bool viaUsbOrAdapter     = false;
    bool gameInputActive     = false;
    bool rawInputActive      = false;
    bool gameInputMissing    = false;
    bool watchdogActive      = false;
    std::wstring deviceHint;
};

inline DWORD GetRealWindowsBuild() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (!hNtdll) return 0;
    auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(hNtdll, "RtlGetVersion")));
    if (!fn) return 0;
    OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    if (fn(&osvi) == 0) {
        return osvi.dwBuildNumber;
    }
    return 0;
}

inline std::wstring GetExePath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, len);
}

inline std::wstring GetExeDir() {
    std::wstring p = GetExePath();
    size_t pos = p.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? p.substr(0, pos) : L".";
}

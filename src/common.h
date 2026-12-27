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
inline constexpr wchar_t APP_VERSION[]      = L"6.3.7";
inline constexpr wchar_t WATCHDOG_MUTEX[]   = L"Local\\XboxShareCap_Watchdog_SingleInstance_v1";
inline constexpr wchar_t WORKER_MUTEX[]     = L"Local\\XboxShareCap_Worker_SingleInstance_v1";
inline constexpr wchar_t SHOW_UI_MSG_NAME[] = L"XboxShareCap_ShowSettingsWindow_v1";

// Custom window messages (main worker window)
enum AppMessages : UINT {
    WM_APP_TRAY           = WM_APP + 1,
    WM_APP_SHARE_STATE    = WM_APP + 2,  // WPARAM: 1=down 0=up, LPARAM: InputSource
    WM_APP_DEVICE_REFRESH = WM_APP + 3,
    WM_APP_REINIT_INPUT   = WM_APP + 4,
    WM_APP_GUIDE_STATE    = WM_APP + 5,  // WPARAM: 1=down 0=up, LPARAM: InputSource
    WM_APP_HOTKEY_DONE    = WM_APP + 10, // WPARAM: VK_F1 or VK_F9
    WM_APP_VSYNC          = WM_APP + 11, // Native DwmFlush VSync animation tick
    WM_APP_ENFORCE_FOCUS  = WM_APP + 12, // Immediate <1ms foreground reclaim if game/Steam steals focus
    WM_APP_UI_ACTIVATE    = WM_APP + 13, // Settings/UI activation state changed -> resync controller shield
};

// Timer IDs
enum AppTimers : UINT_PTR {
    TIMER_LONG_PRESS      = 1001,
    TIMER_XINPUT_POLL     = 1002,
    TIMER_RESUME_REINIT_1 = 1003,
    TIMER_RESUME_REINIT_2 = 1004,
    TIMER_UI_REFRESH      = 1005,
    TIMER_OVERLAY_POLL    = 1007,
    TIMER_OVERLAY_SHOT    = 1008,
    TIMER_OVERLAY_CLOCK   = 1009,
    TIMER_TOAST_HOLD      = 1011,
    TIMER_OVERLAY_REC     = 1013,
    TIMER_HAPTIC_STEP     = 1014,
    TIMER_SHOT_SAVED      = 1016,
    TIMER_TOAST_PULSE     = 1017,
    TIMER_CONN_DEBOUNCE   = 1018,
    TIMER_TRAY_RETRY      = 1019,
    TIMER_FOCUS_GUARD     = 1020,
    TIMER_RESUME_GAME     = 1021, // Delayed resume of the suspended foreground game after overlay closes
    TIMER_SHIELD_DEFER    = 1022, // Deferred input-shield setup, after overlay entrance animation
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
    Tick        = 0,
    Confirm     = 1,
    Shutter     = 2,
    DoublePulse = 3,
    Warning     = 4,
};

enum InputSource : int {
    SRC_GAMEINPUT = 0,
    SRC_RAWINPUT  = 1,
    SRC_XINPUT    = 2,
};

enum FallbackMode : int {
    FALLBACK_NONE      = 0,
    FALLBACK_VIEW_MENU = 1,
    FALLBACK_GUIDE     = 2,
};

struct AppConfig {
    bool         enableLongPressRec = true;  // Long press Share -> NVIDIA Alt+F9
    bool         autoStart          = false; // HKCU Run (default OFF)
    bool         showNotifications  = true;  // Dynamic Island toast
    bool         enableHaptics      = true;  // Xbox controller micro-haptics
    int          longPressMs        = 600;   // 400 / 600 / 800 / 1000 ms
    int          fallbackMode       = FALLBACK_NONE;
    std::wstring leftPaneDir;
    std::wstring rightPaneDir;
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
    return (fn(&osvi) == 0) ? osvi.dwBuildNumber : 0;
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

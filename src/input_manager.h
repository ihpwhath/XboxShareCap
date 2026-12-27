#pragma once

#include "common.h"
#include "gameinput_min.h"

#include <atomic>
#include <unordered_map>
#include <vector>

struct IDirectInput8W;
struct IDirectInputDevice8W;

class InputManager {
public:
    InputManager() = default;
    ~InputManager();

    bool Initialize(HWND hwnd);
    void Shutdown();

    // Full teardown + re-register after sleep/hibernate resume or device reset
    void Reinitialize();

    // Handle WM_INPUT and WM_INPUT_DEVICE_CHANGE on the main window (or forwarded from foreground UI)
    void HandleRawInput(HRAWINPUT hRawInput);
    void HandleDeviceChange(WPARAM wParam, HANDLE hDevice);

    // 3-API OS-level Foreground Controller Shield (Kernel RawInput + GameInputSvc + DirectInput8).
    // Pass the active foreground XboxShareCap UI HWND (Overlay, PadCommander, or Settings),
    // or nullptr to release exclusivity immediately back to games / Steam Big Picture Mode.
    void SetForegroundShield(HWND activeFgHwnd);
    void MaintainForegroundShield();
    HWND GetShieldHwnd() const { return m_shieldHwnd; }

    // True when physical XInput buttons/triggers/sticks were active within windowMs (guards synthetic keys)
    bool IsGamepadActiveRecently(ULONGLONG windowMs = 280) const;

    // True while any physical controller button/trigger/Guide/Share is held down (prevents close bleed-through)
    bool AreAnyGamepadButtonsDown() const;

    // Optional XInput fallback polling (called only when fallbackMode != FALLBACK_NONE or Guide backup needed)
    void PollXInputFallback(int fallbackMode, bool pollGuideBackup);

    // Poll controller D-Pad / Left Stick / A / B / X / Y / LB / RB while any XboxShareCap UI is active
    OverlayNavKey PollOverlayNav();
    void ResetOverlayNavState();

    // Apple-Taptic-inspired zero-thread Xbox controller micro-haptic pulses
    void PlayHaptic(HapticCue cue);
    void OnHapticTimer();
    void StopHaptics();

    // Query live controller & backend status for Settings UI
    ControllerStatus QueryStatus(bool watchdogActive) const;

    bool IsGameInputActive() const { return m_gameInputActive; }
    bool IsRawInputActive()  const { return m_rawInputActive; }

private:
    struct CachedHidDev {
        DWORD vendorId   = 0;
        DWORD productId  = 0;
        USHORT usagePage = 0;
        USHORT usage     = 0;
        bool hasShare    = false; // Usage 0x0C / 0x00B2 (Record)
        bool hasGuide    = false; // Usage 0x0C / 0x0223 (AC Home)
        bool shareDown   = false;
        bool guideDown   = false;
        std::vector<BYTE> preparsed;
    };

    bool InitGameInput();
    void ShutdownGameInput();
    void ApplyGameInputShield(bool exclusiveForeground);

    bool InitRawInput();
    void ShutdownRawInput();
    bool ApplyRawInputMode(HWND shieldHwnd);

    void AcquireDirectInputShield(HWND shieldHwnd);
    void ReleaseDirectInputShield();
    void DropDirectInputCache();
    void ShutdownDirectInput();

    void InitXInput();
    void ShutdownXInput();
    void SetAllMotors(WORD leftSpeed, WORD rightSpeed);

    CachedHidDev* GetOrCacheHidDevice(HANDLE hDev);

    static void CALLBACK OnGameInputSystemButton(
        GameInputCallbackToken callbackToken,
        void* context,
        IGameInputDevice* device,
        uint64_t timestamp,
        GameInputSystemButtons currentButtons,
        GameInputSystemButtons previousButtons);

    HWND    m_hwnd       = nullptr;
    HWND    m_shieldHwnd = nullptr;
    ULONGLONG m_lastMaintainMs = 0; // Throttles MaintainForegroundShield (see .cpp)

    // GameInput backend
    HMODULE                m_hGameInputDll    = nullptr;
    IGameInput*            m_gameInput        = nullptr;
    GameInputCallbackToken m_giToken          = GAMEINPUT_INVALID_CALLBACK_TOKEN_VALUE;
    bool                   m_gameInputActive  = false;
    bool                   m_gameInputMissing = false;

    // Raw Input HID backend
    bool m_rawInputActive = false;
    bool m_rawShareDown   = false;
    bool m_rawGuideDown   = false;
    std::unordered_map<HANDLE, CachedHidDev> m_hidCache;
    std::vector<BYTE> m_rawBuf;
    mutable std::vector<RAWINPUTDEVICELIST> m_devListScratch;

    // DirectInput8 foreground-exclusive shield (dynamically loaded dinput8.dll)
    HMODULE                            m_hDInputDll = nullptr;
    IDirectInput8W*                    m_dinput     = nullptr;
    std::vector<IDirectInputDevice8W*> m_diDevices;

    // XInput (dynamic, zero extra DLL dependencies)
    struct XInputGamepadEx {
        WORD  wButtons;
        BYTE  bLeftTrigger;
        BYTE  bRightTrigger;
        SHORT sThumbLX;
        SHORT sThumbLY;
        SHORT sThumbRX;
        SHORT sThumbRY;
    };
    struct XInputStateEx {
        DWORD           dwPacketNumber;
        XInputGamepadEx Gamepad;
    };
    struct XInputVibration {
        WORD wLeftMotorSpeed;
        WORD wRightMotorSpeed;
    };
    using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XInputStateEx*);
    using XInputSetStateFn = DWORD(WINAPI*)(DWORD, XInputVibration*);

    HMODULE          m_hXInputDll         = nullptr;
    XInputGetStateFn m_xinputGetState     = nullptr;
    XInputGetStateFn m_xinputGetEx        = nullptr; // ordinal 100 (exposes Guide 0x0400)
    XInputSetStateFn m_xinputSetState     = nullptr;
    bool             m_xinputFallbackDown = false;
    bool             m_xinputGuideDown    = false;

    // Zero-thread timer-driven micro-haptic state machine (supports 1-pulse & 2-pulse patterns)
    int              m_hapticStage        = 0; // 0 = idle, 1 = waiting to stop pulse 1, 2 = gap, 3 = pulse 2
    WORD             m_hapticL2           = 0;
    WORD             m_hapticR2           = 0;
    UINT             m_hapticDur2Ms       = 0;
    bool             m_motorsRunning      = false;
    std::atomic<unsigned long long> m_hapticGen{0}; // Failsafe stop generation

    // Edge-detection & directional repeat state for UI navigation
    bool             m_navPrevA           = false;
    bool             m_navPrevB           = false;
    bool             m_navPrevX           = false;
    bool             m_navPrevY           = false;
    bool             m_navPrevLB          = false;
    bool             m_navPrevRB          = false;
    OverlayNavKey    m_navHeldDir         = OVNAV_NONE;
    ULONGLONG        m_navDirNextMs       = 0;
    ULONGLONG        m_lastPhysicalPadMs  = 0;
};

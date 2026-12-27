#pragma once

#include "common.h"
#include "spring.h"
#include "audio_control.h"
#include "gpu_ui.h"

#include <functional>
#include <string>

struct ForegroundTargetInfo {
    HWND         hwnd = nullptr;
    DWORD        pid = 0;
    std::wstring exeName;
    std::wstring windowTitle;
    bool         killable = false;
};

struct OverlayCallbacks {
    std::function<void()>                           onScreenshot;
    std::function<void()>                           onToggleRecording;
    std::function<void()>                           onLaunchSteamBigPicture;
    std::function<void()>                           onOpenFileManager;
    std::function<void(DWORD, const std::wstring&)> onKillGame;
    std::function<void()>                           onSleep;
    std::function<void()>                           onHibernate;
    std::function<void()>                           onShutdown;
    std::function<void(HapticCue)>                  onHaptic;
    std::function<void()>                           onClosed;
    std::function<bool()>                           isGamepadActiveRecently;
    std::function<bool()>                           areGamepadButtonsDown;
};

// Cyberpunk 2077 Kiroshi Optics Floating Control HUD triggered by the Xbox Guide button.
// 144/240Hz Direct2D + DirectComposition with asymmetric chamfered armor geometry,
// gliding Electric Yellow selection block, slanted 22-cell Cyan audio energy meter,
// live recording state, and kinetic shockwave + holographic scan-sweep FX on every interaction.
class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow() { Destroy(); }

    bool Create(HINSTANCE hInst, HWND hostWnd, HICON appIcon, OverlayCallbacks cb);
    void Destroy();

    void Show();
    void ShowPowerMenu();
    void ShowShutdownConfirm();
    void Hide();
    void HideImmediate();
    void StepAnimation();

    bool      IsVisible() const { return m_visible && !m_closing; }
    bool      IsWindowShown() const { return m_visible; }
    HWND      GetHwnd() const { return m_hwnd; }
    HMONITOR  GetActiveMonitor() const { return m_activeMon; }
    ULONGLONG GetShowTickMs() const { return m_showTickMs; }

    void SetForegroundTarget(const ForegroundTargetInfo& target);
    void SetFreezeStatus(const std::wstring& status) { m_freezeStatus = status; }
    void SetRecordingState(bool recording, ULONGLONG recStartMs);

    void HandleNav(OverlayNavKey key);
    void HandleBack();

private:
    enum ActionIndex : int {
        ACT_SCREENSHOT    = 0,
        ACT_RECORD        = 1,
        ACT_STEAM_BP      = 2,
        ACT_FILE_MANAGER  = 3,
        ACT_KILL_GAME     = 4,
        ACT_POWER         = 5,
        ACT_CLOSE_OVERLAY = 6,
        ACT_COUNT         = 7,
    };

    enum PowerIndex : int {
        PWR_CANCEL    = 0,
        PWR_SLEEP     = 1,
        PWR_HIBERNATE = 2,
        PWR_SHUTDOWN  = 3,
        PWR_COUNT     = 4,
    };

    enum class Mode : int {
        MainMenu        = 0,
        ConfirmKill     = 1,
        KillUnavailable = 2,
        PowerMenu       = 3,
        ConfirmShutdown = 4,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * m_scale; }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void ShowInternal(Mode startMode);
    void PositionOnActiveMonitor();
    void EnsureFonts();
    void ReleaseFonts();
    void SetAnimating(bool on);
    void FinishHide();
    void TriggerCyberPulse(float cx, float cy, const D2D1_COLOR_F& col, bool strongGlitch = false);
    void TriggerTilePulse(int idx);
    void TriggerPowerPulse(int idx);
    const std::wstring& CachedClockStr();
    const std::wstring& CachedRecDurStr();
    void Render();

    int  HitTestButton(int x, int y) const;
    void AdjustVolume(float delta01);
    void SetVolumeFromMouseX(int mouseX);
    void ToggleMute();
    void EmitHaptic(HapticCue cue);
    void ExecuteMainAction(int idx);
    void ExecuteConfirmKillAction(int idx);
    void ExecutePowerAction(int idx);
    void ExecuteConfirmShutdownAction(int idx);

    HWND                 m_hwnd         = nullptr;
    HWND                 m_hostWnd      = nullptr;
    HINSTANCE            m_hInst        = nullptr;
    HMONITOR             m_activeMon    = nullptr;
    GpuSurface           m_surf;
    UINT                 m_dpi          = 96;
    float                m_scale        = 1.0f;
    float                m_fontScale    = 0.0f;

    IDWriteTextFormat*   m_fmtTitle     = nullptr;
    IDWriteTextFormat*   m_fmtClock     = nullptr;
    IDWriteTextFormat*   m_fmtMicro     = nullptr;
    IDWriteTextFormat*   m_fmtRecPill   = nullptr;
    IDWriteTextFormat*   m_fmtLabel     = nullptr;
    IDWriteTextFormat*   m_fmtVol       = nullptr;
    IDWriteTextFormat*   m_fmtDlgTitle  = nullptr;
    IDWriteTextFormat*   m_fmtDlgBtn    = nullptr;

    bool                 m_visible      = false;
    bool                 m_closing      = false;
    bool                 m_animating    = false;
    ULONGLONG            m_showTickMs   = 0;
    ULONGLONG            m_closeStartMs = 0;
    ULONGLONG            m_compAnimEndMs = 0; // v6.3.7 DComp enter/exit end tick
    bool                 m_compAnimActive = false;

    bool                 m_isRecording = false;
    ULONGLONG            m_recStartMs  = 0;

    // Zero-alloc cached display strings
    int                  m_cachedMin   = -1;
    std::wstring         m_cachedClock = L"00:00";
    uint64_t             m_cachedRecS  = UINT64_MAX;
    std::wstring         m_cachedRec   = L"00:00";

    Mode                 m_mode        = Mode::MainMenu;
    int                  m_selected    = 0;
    int                  m_confirmSel  = 0;
    int                  m_powerSel    = 0;
    int                  m_hoverIdx    = -1;
    int                  m_downIdx     = -1;
    bool                 m_tracking    = false;
    bool                 m_volHover    = false;
    bool                 m_volDragging = false;

    SystemVolumeControl::State m_volState{};
    RECT                 m_volMuteRect{};
    RECT                 m_volTrackRect{};

    AnimClock            m_clock{};
    Spring               m_openSpring{};
    Spring               m_selSpring{};
    Spring               m_confirmSpring{};
    Spring               m_powerSpring{};
    Spring               m_modeSpring{};
    Spring               m_pressSpring{};
    Spring               m_volSpring{};
    Spring               m_scanSpring{};   // Holographic scan-sweep beam
    Spring               m_fxSpring{};     // Kinetic shockwave ripple [0..1]
    Spring               m_glitchSpring{}; // Brief Kiroshi RGB split kick [1..0]
    float                m_fxX         = 0.0f;
    float                m_fxY         = 0.0f;
    D2D1_COLOR_F         m_fxCol       = Theme::CyberYellow;
    Spring               m_tileFocus[ACT_COUNT]{};
    Spring               m_powerFocus[PWR_COUNT]{};

    RECT                 m_tileRects[ACT_COUNT]{};
    RECT                 m_confirmRects[2]{};
    RECT                 m_powerRects[PWR_COUNT]{};
    ForegroundTargetInfo m_target{};
    std::wstring         m_freezeStatus;
    OverlayCallbacks     m_cb{};
};

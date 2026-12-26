#pragma once

#include "common.h"
#include "spring.h"
#include "audio_control.h"

#include <functional>
#include <string>

struct ForegroundTargetInfo {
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
};

// Apple-grade dark floating HUD triggered by the Xbox Guide button.
// Features 120Hz iOS damped spring physics, specular glass rim lighting, liquid gliding
// selection pills, live WASAPI volume pill (LB/RB/X/mouse-scrub/wheel), real foreground
// focus takeover, click-outside auto-dismiss, and safe Power (Sleep/Hibernate/Shutdown) controls.
class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow();

    bool Create(HINSTANCE hInst, OverlayCallbacks cb);
    void Destroy();

    void Show();
    void ShowPowerMenu();
    void ShowShutdownConfirm();
    void Hide();          // Smooth iOS spring close animation
    void HideImmediate(); // Instant hide (before screenshot / suspend / commander)
    bool IsVisible() const { return m_visible && !m_closing; }
    bool IsWindowShown() const { return m_visible; }

    void SetForegroundTarget(const ForegroundTargetInfo& target);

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
    void EnsureBackbuffer(int w, int h);
    void ReleaseBackbuffer();
    void EnsureCachedIcon(int pxSize);
    void StartAnimTimer();
    void OnAnimTick();
    void FinishHide();
    void RenderLayered();
    int  HitTestButton(int x, int y) const;
    void AdjustVolume(float delta01);
    void SetVolumeFromMouseX(int mouseX);
    void ToggleMute();
    void EmitHaptic(HapticCue cue);
    void ExecuteMainAction(int idx);
    void ExecuteConfirmKillAction(int idx);
    void ExecutePowerAction(int idx);
    void ExecuteConfirmShutdownAction(int idx);

    HWND                 m_hwnd        = nullptr;
    HINSTANCE            m_hInst       = nullptr;
    UINT                 m_dpi         = 96;
    float                m_scale       = 1.0f;
    bool                 m_visible     = false;
    bool                 m_closing     = false;
    bool                 m_animActive  = false;
    ULONGLONG            m_showTickMs  = 0;
    Mode                 m_mode        = Mode::MainMenu;
    int                  m_selected    = 0;
    int                  m_confirmSel  = 0;
    int                  m_powerSel    = 0;
    int                  m_hoverIdx    = -1;
    int                  m_downIdx     = -1;
    bool                 m_tracking    = false;
    bool                 m_volHover    = false;
    bool                 m_volDragging = false;

    // Live WASAPI system volume state
    SystemVolumeControl::State m_volState{};
    RECT                 m_volMuteRect{};
    RECT                 m_volTrackRect{};

    // Persistent reusable 32-bit ARGB backbuffer & icon cache (zero per-frame allocation)
    HDC                  m_memDC       = nullptr;
    HBITMAP              m_hBmp        = nullptr;
    HGDIOBJ              m_oldBmp      = nullptr;
    int                  m_bufW        = 0;
    int                  m_bufH        = 0;
    void*                m_iconBmp     = nullptr; // Gdiplus::Bitmap*
    int                  m_iconPx      = 0;

    // iOS-style damped spring animation states
    AnimClock            m_clock{};
    Spring               m_openSpring{};
    Spring               m_selSpring{};
    Spring               m_confirmSpring{};
    Spring               m_powerSpring{};
    Spring               m_modeSpring{};
    Spring               m_pressSpring{};
    Spring               m_volSpring{};
    Spring               m_tileFocus[ACT_COUNT]{};
    Spring               m_powerFocus[PWR_COUNT]{};

    RECT                 m_tileRects[ACT_COUNT]{};
    RECT                 m_confirmRects[2]{};
    RECT                 m_powerRects[PWR_COUNT]{};
    ForegroundTargetInfo m_target{};
    OverlayCallbacks     m_cb{};
};

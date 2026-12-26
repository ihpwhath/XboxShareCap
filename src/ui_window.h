#pragma once

#include "common.h"
#include "spring.h"
#include "gpu_ui.h"

#include <functional>
#include <vector>

struct UiCallbacks {
    std::function<void(const AppConfig&)> onConfigChanged;
    std::function<void()>                 onPreviewOverlay;
    std::function<void()>                 onMinimizeToTray;
    std::function<void()>                 onExitApp;
    std::function<void(HapticCue)>        onHaptic;
    std::function<void()>                 onClosed;
    std::function<bool()>                 isGamepadActiveRecently;
    std::function<bool()>                 areGamepadButtonsDown;
};

// Cyberpunk 2077 Cyberdeck Settings Terminal (Direct2D + DirectComposition + 144/240Hz VSync).
// Fixed-size borderless chamfered Kiroshi chassis with zero white flash, zero resize jitter,
// iOS-grade horizontal NavigationStack slide, 2077 armored switches, and kinetic shockwave FX.
class SettingsWindow {
public:
    SettingsWindow() = default;
    ~SettingsWindow() { Destroy(); }

    bool Create(HINSTANCE hInst, HWND ownerOrParent, HICON appIcon,
                const AppConfig& cfg, UiCallbacks callbacks);
    void Destroy();

    void ShowAndActivate();
    void HideToTray();
    void StepAnimation();

    bool IsVisible() const { return m_visible && !m_closing; }
    bool IsWindowShown() const { return m_visible; }
    HWND GetHwnd() const { return m_hwnd; }

    void UpdateState(const AppConfig& cfg, const ControllerStatus& status);
    void HandleNav(OverlayNavKey key);

private:
    enum class HitId : int {
        None = 0,
        BtnMinimize,
        BtnClose,
        BtnNavBack,
        RowToggleRec,
        RowToggleAutoStart,
        RowToggleNotify,
        RowToggleHaptics,
        RowOpenAdvanced,
        SegFbNone,
        SegFbViewMenu,
        SegFbGuide,
        SegLp400,
        SegLp600,
        SegLp800,
        SegLp1000,
        BtnPreviewOverlay,
        BtnExit,
        BtnHideTray,
    };

    struct HitRect {
        HitId id;
        RECT  rc;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * m_scale; }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void UpdateDpi(UINT newDpi, bool reposition);
    void EnsureFonts();
    void ReleaseFonts();
    void SetAnimating(bool on);
    void SyncSpringTargets(bool instant);
    void TriggerCyberPulse(float cx, float cy, const D2D1_COLOR_F& col, bool scanSweep = false);
    void TriggerHitPulse(HitId id, const D2D1_COLOR_F& col, bool scanSweep = false);
    HitId CurrentPadFocusId() const;
    void EmitHaptic(HapticCue cue);
    void FinishHide();
    void Render();

    HitId HitTest(int x, int y) const;
    void  OnClick(HitId id, int clickX, int clickY);
    static int LongPressMsToIdx(int ms);
    static int IdxToLongPressMs(int idx);

    HWND               m_hwnd          = nullptr;
    HWND               m_hostWnd       = nullptr;
    HINSTANCE          m_hInst         = nullptr;
    GpuSurface         m_surf;
    UINT               m_dpi           = 96;
    float              m_scale         = 1.0f;
    float              m_fontScale     = 0.0f;

    IDWriteTextFormat* m_fmtBrand      = nullptr;
    IDWriteTextFormat* m_fmtMicro      = nullptr;
    IDWriteTextFormat* m_fmtMicroLeft  = nullptr;
    IDWriteTextFormat* m_fmtNavTitle   = nullptr;
    IDWriteTextFormat* m_fmtHeroTitle  = nullptr;
    IDWriteTextFormat* m_fmtBadge      = nullptr;
    IDWriteTextFormat* m_fmtRow        = nullptr;
    IDWriteTextFormat* m_fmtSection    = nullptr;
    IDWriteTextFormat* m_fmtSeg        = nullptr;
    IDWriteTextFormat* m_fmtBtn        = nullptr;

    AppConfig          m_cfg{};
    ControllerStatus   m_status{};
    UiCallbacks        m_cb{};

    bool               m_visible       = false;
    bool               m_closing       = false;
    bool               m_animating     = false;
    bool               m_advancedPage  = false;
    ULONGLONG          m_closeStartMs  = 0;
    int                m_padRow        = 0;
    int                m_padBottomCol  = 1;

    AnimClock          m_clock{};
    Spring             m_openSpring{};
    Spring             m_pageSpring{};
    Spring             m_toggleSpring[4]{};
    Spring             m_fbSegSpring{};
    Spring             m_lpSegSpring{};
    Spring             m_btnPress[2]{};
    Spring             m_scanSpring{};
    Spring             m_fxSpring{};
    float              m_fxX           = 0.0f;
    float              m_fxY           = 0.0f;
    D2D1_COLOR_F       m_fxCol         = Theme::CyberCyan;

    std::vector<HitRect> m_hits;
    RECT               m_headerDragRect{};
    HitId              m_hoverId       = HitId::None;
    HitId              m_downId        = HitId::None;
    bool               m_trackingMouse = false;
};

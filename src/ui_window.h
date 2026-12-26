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
};

// Apple-grade GPU-accelerated Settings Window (Direct2D + DirectComposition + native VSync).
// Fixed-size borderless Obsidian Glass panel with zero white flash, zero resize jitter,
// iOS NavigationStack horizontal push/pop into Advanced settings, and tactile UISwitches.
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
    HWND GetHwnd() const { return m_hwnd; }

    void UpdateState(const AppConfig& cfg, const ControllerStatus& status);

private:
    enum class HitId : int {
        None = 0,
        BtnMinimize,
        BtnClose,
        BtnNavBack,
        RowToggleRec,
        RowTogglePauseGame,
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
    void FinishHide();
    void Render();

    HitId HitTest(int x, int y) const;
    void  OnClick(HitId id);
    static int LongPressMsToIdx(int ms);
    static int IdxToLongPressMs(int idx);

    HWND               m_hwnd          = nullptr;
    HINSTANCE          m_hInst         = nullptr;
    GpuSurface         m_surf;
    UINT               m_dpi           = 96;
    float              m_scale         = 1.0f;
    float              m_fontScale     = 0.0f;

    IDWriteTextFormat* m_fmtBrand      = nullptr;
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

    AnimClock          m_clock{};
    Spring             m_openSpring{};
    Spring             m_pageSpring{};      // 0 = Main, 1 = Advanced (iOS NavigationStack)
    Spring             m_toggleSpring[5]{}; // 5 UISwitches
    Spring             m_fbSegSpring{};     // 0..2
    Spring             m_lpSegSpring{};     // 0..3
    Spring             m_btnPress[2]{};     // Bottom left / right buttons

    std::vector<HitRect> m_hits;
    RECT               m_headerDragRect{};
    HitId              m_hoverId       = HitId::None;
    HitId              m_downId        = HitId::None;
    bool               m_trackingMouse = false;
};

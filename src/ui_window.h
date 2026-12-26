#pragma once

#include "common.h"
#include "spring.h"

#include <functional>
#include <vector>

struct UiCallbacks {
    std::function<void(const AppConfig&)> onConfigChanged;
    std::function<void()>                 onMinimizeToTray;
    std::function<void()>                 onExitApp;
};

class SettingsWindow {
public:
    SettingsWindow() = default;
    ~SettingsWindow();

    bool Create(HINSTANCE hInst, HWND ownerOrParent, HICON appIcon,
                const AppConfig& cfg, UiCallbacks callbacks);
    void Destroy();

    void ShowAndActivate();
    void HideToTray();
    bool IsVisible() const;
    HWND GetHwnd() const { return m_hwnd; }

    void UpdateState(const AppConfig& cfg, const ControllerStatus& status);

private:
    enum class HitId {
        None = 0,
        BtnMinimize,
        BtnClose,
        RowToggleRec,
        RowToggleAutoStart,
        RowToggleNotify,
        RowToggleHaptics,
        RowToggleAdvanced,
        SegFbNone,
        SegFbViewMenu,
        SegFbGuide,
        BtnExit,
        BtnHideTray,
    };

    struct HitRect {
        HitId id;
        RECT  rc;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void ApplyDwmStyle();
    void UpdateDpi(UINT newDpi);
    void EnsureBackbuffer(HDC refDc, int w, int h);
    void ReleaseBackbuffer();
    void EnsureCachedIcon(int pxSize);
    void StartAnimTimer();

    float CurrentLogicalH() const;
    void  ResizeToFit();
    float S(float logicalPx) const { return logicalPx * (static_cast<float>(m_dpi) / 96.0f); }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void OnPaint();
    void OnMouseMove(int x, int y);
    void OnLButtonDown(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnClick(HitId id);
    void OnAnimTick();

    HitId HitTest(int x, int y) const;
    void  SyncSpringTargets(bool instant);

    HWND             m_hwnd         = nullptr;
    HINSTANCE        m_hInst        = nullptr;
    UINT             m_dpi          = 96;
    AppConfig        m_cfg{};
    ControllerStatus m_status{};
    bool             m_advancedOpen = false;
    UiCallbacks      m_cb{};

    // Persistent backbuffer & cached app icon
    HDC              m_memDC        = nullptr;
    HBITMAP          m_hBmp         = nullptr;
    HGDIOBJ          m_oldBmp       = nullptr;
    int              m_bufW         = 0;
    int              m_bufH         = 0;
    void*            m_iconBmp      = nullptr; // Gdiplus::Bitmap*
    int              m_iconPx       = 0;

    // 120Hz iOS spring animations
    AnimClock        m_clock{};
    Spring           m_toggleSpring[4]{};
    Spring           m_advSpring{};
    Spring           m_segSpring{};
    Spring           m_btnPress[2]{};
    Spring           m_winAlphaSpring{};
    bool             m_animActive   = false;
    int              m_lastWinH     = 0;

    std::vector<HitRect> m_hits;
    HitId m_hoverId       = HitId::None;
    HitId m_downId        = HitId::None;
    bool  m_trackingMouse = false;
};

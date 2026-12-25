#pragma once

#include "common.h"

#include <functional>
#include <vector>

struct UiCallbacks {
    std::function<void(const AppConfig&)> onConfigChanged;
    std::function<void()>                 onTakeScreenshot;
    std::function<void()>                 onToggleRecording;
    std::function<void()>                 onOpenSaveFolder;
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

    void UpdateState(const AppConfig& cfg,
                     const ControllerStatus& status,
                     bool isRecording,
                     uint64_t recSeconds,
                     const std::wstring& lastEvent);

    void SetLastEvent(const std::wstring& msg);

private:
    enum class HitId {
        None = 0,
        BtnMinimize,
        BtnClose,
        BtnBrowse,
        BtnOpenDir,
        RowToggleRec,
        RowToggleAudio,
        RowToggleAutoStart,
        RowToggleNotify,
        RowToggleAdvanced,
        SegFps30,
        SegFps60,
        SegFbNone,
        SegFbViewMenu,
        SegFbGuide,
        BtnTestShot,
        BtnTestRec,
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
    float CurrentLogicalH() const;
    void ResizeToFit();
    float S(float logicalPx) const { return logicalPx * (static_cast<float>(m_dpi) / 96.0f); }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void OnPaint();
    void OnMouseMove(int x, int y);
    void OnLButtonDown(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnClick(HitId id);
    void OnAnimTick();

    HitId HitTest(int x, int y) const;
    bool  PickFolderDialog(std::wstring& inOutDir);
    void  SyncToggleTargets(bool instant);

    HWND             m_hwnd     = nullptr;
    UINT             m_dpi      = 96;
    AppConfig        m_cfg{};
    ControllerStatus m_status{};
    bool             m_recording    = false;
    bool             m_advancedOpen = false;
    uint64_t         m_recSecs      = 0;
    std::wstring     m_lastEvent;
    UiCallbacks      m_cb{};

    // Smooth toggle switch animations [0..1]
    float m_toggleAnim[4]   = {1.0f, 1.0f, 0.0f, 1.0f};
    float m_toggleTarget[4] = {1.0f, 1.0f, 0.0f, 1.0f};
    bool  m_animActive      = false;

    // Interactive hit-test state
    std::vector<HitRect> m_hits;
    HitId m_hoverId       = HitId::None;
    HitId m_downId        = HitId::None;
    bool  m_trackingMouse = false;
};

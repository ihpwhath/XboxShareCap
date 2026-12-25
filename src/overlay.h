#pragma once

#include "common.h"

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
    std::function<void()>                           onClosed;
};

// Minimal dark-grey + Xbox-green Game Bar floating overlay triggered by the Xbox Guide button.
// Clean title, live clock, and 6 spacious large-font action tiles — zero clutter text.
class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow();

    bool Create(HINSTANCE hInst, OverlayCallbacks cb);
    void Destroy();

    void Show();
    void Hide();
    bool IsVisible() const { return m_visible; }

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
        ACT_CLOSE_OVERLAY = 5,
        ACT_COUNT         = 6,
    };

    enum class Mode : int {
        MainMenu        = 0,
        ConfirmKill     = 1,
        KillUnavailable = 2,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * m_scale; }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void PositionOnActiveMonitor();
    void RenderLayered();
    int  HitTestButton(int x, int y) const;
    void ExecuteMainAction(int idx);
    void ExecuteConfirmAction(int idx);

    HWND                 m_hwnd       = nullptr;
    HINSTANCE            m_hInst      = nullptr;
    UINT                 m_dpi        = 96;
    float                m_scale      = 1.0f;
    bool                 m_visible    = false;
    Mode                 m_mode       = Mode::MainMenu;
    int                  m_selected   = 0;
    int                  m_confirmSel = 0; // 0 = Cancel (safe default), 1 = Confirm Kill
    int                  m_hoverIdx   = -1;
    int                  m_downIdx    = -1;
    bool                 m_tracking   = false;
    float                m_fadeAlpha  = 0.0f;
    RECT                 m_tileRects[ACT_COUNT]{};
    RECT                 m_confirmRects[2]{};
    ForegroundTargetInfo m_target{};
    OverlayCallbacks     m_cb{};
};

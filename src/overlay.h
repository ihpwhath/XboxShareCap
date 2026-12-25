#pragma once

#include "common.h"

#include <functional>
#include <vector>

struct ForegroundTargetInfo {
    DWORD        pid = 0;
    std::wstring exeName;
    std::wstring windowTitle;
    bool         killable = false;
    std::wstring blockedReason;
};

struct OverlayCallbacks {
    std::function<void()>                              onScreenshot;
    std::function<void()>                              onToggleRecording;
    std::function<void()>                              onOpenFileBrowser;
    std::function<void()>                              onOpenFolder;
    std::function<void(DWORD, const std::wstring&)>    onKillGame;
    std::function<void()>                              onExitApp;
    std::function<void()>                              onClosed;
};

// Game Bar-style dark frosted floating HUD triggered by the Xbox Guide (Home) button.
// Rendered with per-pixel alpha (UpdateLayeredWindow + GDI+) and WS_EX_NOACTIVATE so
// fullscreen/borderless games never lose focus when opened.
class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow();

    bool Create(HINSTANCE hInst, OverlayCallbacks cb);
    void Destroy();

    void Show();
    void Hide();
    void Toggle();
    bool IsVisible() const { return m_visible; }

    void SetRecordingState(bool isRecording, uint64_t recSeconds);
    void SetForegroundTarget(const ForegroundTargetInfo& target);

    // Controller / keyboard navigation while overlay is visible
    void MoveSelection(int delta);
    void ConfirmSelection();
    // Returns back from confirmation sub-screen to main menu, or hides overlay if on main menu
    void HandleBack();

private:
    enum ActionIndex : int {
        ACT_SCREENSHOT   = 0,
        ACT_RECORD       = 1,
        ACT_FILE_BROWSER = 2,
        ACT_FOLDER       = 3,
        ACT_KILL_GAME    = 4,
        ACT_EXIT         = 5,
        ACT_COUNT        = 6,
    };

    enum class Mode : int {
        MainMenu        = 0,
        ConfirmKill     = 1,
        KillUnavailable = 2,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * (static_cast<float>(m_dpi) / 96.0f); }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void PositionOnActiveMonitor();
    void RenderLayered();
    int  HitTestButton(int x, int y) const;
    void ExecuteMainAction(int idx);
    void ExecuteConfirmAction(int idx);

    HWND                 m_hwnd          = nullptr;
    UINT                 m_dpi           = 96;
    bool                 m_visible       = false;
    bool                 m_recording     = false;
    uint64_t             m_recSecs       = 0;
    Mode                 m_mode          = Mode::MainMenu;
    int                  m_selected      = 0;
    int                  m_confirmSel    = 0; // 0 = Cancel (safe default), 1 = Confirm Kill
    int                  m_hoverIdx      = -1;
    int                  m_downIdx       = -1;
    bool                 m_tracking      = false;
    float                m_fadeAlpha     = 0.0f; // 0.0 -> 1.0 fade-in
    RECT                 m_tileRects[ACT_COUNT]{};
    RECT                 m_confirmRects[2]{};
    ForegroundTargetInfo m_target{};
    OverlayCallbacks     m_cb{};
};

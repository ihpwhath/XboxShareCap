#pragma once

#include "common.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct ForegroundTargetInfo {
    DWORD        pid = 0;
    std::wstring exeName;
    std::wstring windowTitle;
    bool         killable = false;
    std::wstring blockedReason;
};

struct OverlayCallbacks {
    std::function<void()>                                                               onScreenshot;
    std::function<void()>                                                               onToggleRecording;
    std::function<void()>                                                               onOpenFolder;
    std::function<void(DWORD, const std::wstring&)>                                     onKillGame;
    std::function<void(const std::wstring&, const std::wstring&, bool isExe, bool ok)>  onLaunched;
    std::function<void()>                                                               onExitApp;
    std::function<void()>                                                               onClosed;
};

// Unified Xbox Guide (Home) floating HUD:
// Directly combines the couch-friendly big-text/big-icon gamepad File Manager
// with the top Game Bar quick-action strip (Screenshot, Record, Open Folder, Kill Game, Exit)
// and live clock — one single dark frosted floating overlay, zero separate windows, zero game scanning.
class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow();

    bool Create(HINSTANCE hInst, OverlayCallbacks cb);
    void Destroy();

    void Show(const std::wstring& capturesDir);
    void Hide();
    bool IsVisible() const { return m_visible; }

    void SetRecordingState(bool isRecording, uint64_t recSeconds);
    void SetForegroundTarget(const ForegroundTargetInfo& target);

    // Unified gamepad navigation handler (D-Pad / Left Stick / A / B / X / Y / LB / RB)
    void HandleNav(OverlayNavKey key);
    void HandleBack();

private:
    enum ActionIndex : int {
        ACT_SCREENSHOT = 0,
        ACT_RECORD     = 1,
        ACT_FOLDER     = 2,
        ACT_KILL_GAME  = 3,
        ACT_EXIT       = 4,
        ACT_COUNT      = 5,
    };

    enum class Mode : int {
        Normal          = 0,
        ConfirmKill     = 1,
        KillUnavailable = 2,
    };

    enum class FocusZone : int {
        TopActions = 0,
        FileGrid   = 1,
    };

    enum class EntryKind : int {
        QuickFolder = 0,
        Drive       = 1,
        Folder      = 2,
        Executable  = 3, // .exe, .lnk, .bat, .cmd, .url
        Image       = 4,
        Video       = 5,
        File        = 6,
    };

    struct Entry {
        EntryKind    kind = EntryKind::File;
        std::wstring name;
        std::wstring fullPath;
        std::wstring subtitle;
        uint64_t     sizeBytes  = 0;
        uint64_t     freeBytes  = 0;
        uint64_t     totalBytes = 0;
        float        usedRatio  = -1.0f; // >= 0 for Drive usage bar
    };

    struct HistoryState {
        std::wstring path;
        int          selected  = 0;
        int          scrollRow = 0;
    };

    struct HitResult {
        int zone = -1; // 0 = TopActions, 1 = FileGrid, 2 = ConfirmButtons
        int idx  = -1;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * m_scale; }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void PositionOnActiveMonitor();
    void LoadRoot();
    void LoadDirectory(const std::wstring& dirPath, const std::wstring& selectName = L"");
    void EnsureSelectionVisible();
    void OpenSelectedEntry();
    void GoUpOneLevel();
    void GoBackInBrowser();

    void ExecuteTopAction(int idx);
    void ExecuteConfirmAction(int idx);
    HitResult HitTest(int x, int y) const;
    void RenderLayered();

    HWND                 m_hwnd         = nullptr;
    UINT                 m_dpi          = 96;
    float                m_scale        = 1.0f;
    bool                 m_visible      = false;
    bool                 m_recording    = false;
    uint64_t             m_recSecs      = 0;
    float                m_fadeAlpha    = 0.0f;

    Mode                 m_mode         = Mode::Normal;
    FocusZone            m_zone         = FocusZone::FileGrid;
    int                  m_actionSel    = 0;
    int                  m_confirmSel   = 0; // 0 = Cancel (safe default), 1 = Confirm Kill

    // Embedded file manager state (pure on-demand filesystem browsing, no scanning)
    std::wstring         m_capturesDir;
    std::wstring         m_currentPath; // empty == "此电脑"
    std::wstring         m_errorMsg;
    std::vector<Entry>   m_items;
    std::vector<HistoryState> m_history;
    int                  m_fileSel      = 0;
    int                  m_scrollRow    = 0;

    // Mouse interaction state
    HitResult            m_hover{-1, -1};
    HitResult            m_down{-1, -1};
    bool                 m_tracking     = false;

    // Hit rects updated on every render
    RECT                 m_actionRects[ACT_COUNT]{};
    RECT                 m_confirmRects[2]{};
    std::vector<RECT>    m_itemRects;
    std::vector<int>     m_itemSlotIds;

    ForegroundTargetInfo m_target{};
    OverlayCallbacks     m_cb{};
};

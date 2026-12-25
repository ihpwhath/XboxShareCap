#pragma once

#include "common.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

struct PadCommanderCallbacks {
    std::function<void(const std::wstring& name, const std::wstring& path, bool isExe, bool ok)> onLaunched;
    std::function<void(const std::wstring& title, bool isError)>                                 onStatusToast;
    std::function<void()>                                                                        onClosed;
};

// Native C++20 port of PadCommander (https://github.com/geekrhapsody/padcommander, MIT License)
// Gamepad-first dual-pane file manager integrated directly into XboxShareCap.
// Controls: Up/Down select, Left/Right switch pane, A open/launch, B parent/close,
// X mark item, Y actions menu (Copy/Move/Recycle Bin/New Folder/Drives/Refresh), LB/RB page jump.
class PadCommanderWindow {
public:
    PadCommanderWindow() = default;
    ~PadCommanderWindow();

    bool Create(HINSTANCE hInst, PadCommanderCallbacks cb);
    void Destroy();

    void Show();
    void Hide();
    bool IsVisible() const { return m_visible; }

    void HandleNav(OverlayNavKey key);

private:
    enum class EntryKind : int {
        Drive      = 0,
        Folder     = 1,
        Executable = 2,
        File       = 3,
    };

    struct Entry {
        EntryKind    kind = EntryKind::File;
        std::wstring name;
        std::wstring fullPath;
        std::wstring meta; // size or free space
    };

    struct Pane {
        std::wstring           path; // empty == "此电脑"
        std::vector<Entry>     entries;
        std::set<std::wstring> marked;
        int                    selected  = 0;
        int                    scrollTop = 0;
        std::wstring           errorMsg;
    };

    enum ActionMenuId : int {
        PA_COPY    = 0,
        PA_MOVE    = 1,
        PA_DELETE  = 2,
        PA_MKDIR   = 3,
        PA_DRIVES  = 4,
        PA_REFRESH = 5,
        PA_CLOSE   = 6,
        PA_COUNT   = 7,
    };

    struct HitTarget {
        int kind = -1; // 0 = close btn, 1 = pane row, 2 = action menu row
        int pane = 0;
        int idx  = -1;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * m_scale; }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void PositionOnActiveMonitor();
    void LoadPaneRoot(Pane& pane, const std::wstring& selectPath = L"");
    void LoadPaneDir(Pane& pane, const std::wstring& dirPath, const std::wstring& selectName = L"");
    void EnsureVisible(Pane& pane);

    void OpenSelected();
    void GoParentOrClose();
    void ToggleMarkSelected();
    void ExecuteMenuAction(int idx);
    std::vector<std::wstring> GatherTargetPaths(const Pane& pane) const;

    void RenderLayered();
    HitTarget HitTest(int x, int y) const;

    HWND                  m_hwnd        = nullptr;
    HINSTANCE             m_hInst       = nullptr;
    UINT                  m_dpi         = 96;
    float                 m_scale       = 1.0f;
    bool                  m_visible     = false;
    bool                  m_initialized = false;
    float                 m_fadeAlpha   = 0.0f;

    Pane                  m_panes[2]{};
    int                   m_activePane  = 0; // 0 = Left, 1 = Right
    bool                  m_menuOpen    = false;
    int                   m_menuSel     = 0;

    HitTarget             m_hover{-1, 0, -1};
    bool                  m_tracking    = false;
    RECT                  m_closeRect{};
    struct RowHit { RECT rc; int pane; int idx; };
    std::vector<RowHit>   m_rowHits;
    RECT                  m_menuRects[PA_COUNT]{};

    PadCommanderCallbacks m_cb{};
};

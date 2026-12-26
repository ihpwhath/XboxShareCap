#pragma once

#include "common.h"
#include "spring.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

struct PadCommanderCallbacks {
    std::function<void(const std::wstring& name, const std::wstring& path, bool isExe, bool ok)> onLaunched;
    std::function<void(const std::wstring& title, bool isError)>                                 onStatusToast;
    std::function<void(const std::wstring& leftDir, const std::wstring& rightDir)>               onPathsChanged;
    std::function<void(HapticCue)>                                                               onHaptic;
    std::function<void()>                                                                        onClosed;
};

// Native C++20 port of PadCommander (https://github.com/geekrhapsody/padcommander, MIT License)
// Gamepad-first dual-pane file manager integrated directly into XboxShareCap.
// Features 120Hz iOS spring open/close, push/pop directory slides, inertial list scrolling,
// gliding row selection, natural filename sorting, drive usage bars, saved pane paths, and micro-haptics.
class PadCommanderWindow {
public:
    PadCommanderWindow() = default;
    ~PadCommanderWindow();

    bool Create(HINSTANCE hInst, PadCommanderCallbacks cb);
    void Destroy();

    void SetInitialPaths(const std::wstring& leftDir, const std::wstring& rightDir);

    void Show();
    void Hide();          // Smooth iOS spring sheet dismiss
    void HideImmediate(); // Instant hide (before game launch / suspend / exit)
    bool IsVisible() const { return m_visible && !m_closing; }
    bool IsWindowShown() const { return m_visible; }

    void HandleNav(OverlayNavKey key);

private:
    enum class EntryKind : int {
        Drive      = 0,
        Folder     = 1,
        Executable = 2,
        File       = 3,
    };

    struct Entry {
        EntryKind    kind         = EntryKind::File;
        std::wstring name;
        std::wstring fullPath;
        std::wstring meta;
        float        usedFraction = -1.0f; // >= 0 for drives to render sleek storage bar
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
    void EnsureBackbuffer(int w, int h);
    void ReleaseBackbuffer();
    void EnsureCachedIcon(int pxSize);
    void StartAnimTimer();
    void OnAnimTick();
    void FinishHide();
    void SyncPaneSprings(bool snap);
    void NotifyPathsChanged();
    void EmitHaptic(HapticCue cue);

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
    bool                  m_closing     = false;
    bool                  m_animActive  = false;
    bool                  m_initialized = false;
    std::wstring          m_initLeftDir;
    std::wstring          m_initRightDir;

    // Persistent reusable 32-bit ARGB backbuffer & icon cache
    HDC                   m_memDC       = nullptr;
    HBITMAP               m_hBmp        = nullptr;
    HGDIOBJ               m_oldBmp      = nullptr;
    int                   m_bufW        = 0;
    int                   m_bufH        = 0;
    void*                 m_iconBmp     = nullptr; // Gdiplus::Bitmap*
    int                   m_iconPx      = 0;

    // 120Hz iOS spring states
    AnimClock             m_clock{};
    Spring                m_openSpring{};
    Spring                m_scrollSpring[2]{};
    Spring                m_selSpring[2]{};
    Spring                m_paneFocus[2]{};
    Spring                m_paneSlide[2]{}; // iOS UINavigationController horizontal push/pop slide
    Spring                m_menuSpring{};
    Spring                m_menuSelSpring{};

    Pane                  m_panes[2]{};
    int                   m_activePane  = 0;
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

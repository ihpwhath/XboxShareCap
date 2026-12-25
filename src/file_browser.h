#pragma once

#include "common.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct FileBrowserCallbacks {
    // Called when user launches an executable or opens a file
    std::function<void(const std::wstring& name, const std::wstring& path, bool isExe, bool ok)> onLaunched;
    std::function<void()> onClosed;
};

// Couch-friendly, big-text / big-icon dark obsidian file browser designed for Xbox controllers.
// Supports D-Pad / Left Stick 2-column grid navigation, A open/launch, B back/close,
// X parent folder, Y jump to This PC (drives), LB/RB page scroll, plus mouse & keyboard.
class FileBrowserWindow {
public:
    FileBrowserWindow() = default;
    ~FileBrowserWindow();

    bool Create(HINSTANCE hInst, FileBrowserCallbacks cb);
    void Destroy();

    void Show(const std::wstring& capturesDir);
    void Hide();
    bool IsVisible() const { return m_visible; }

    // Dispatch gamepad navigation events polled by main host window
    void HandleNav(OverlayNavKey key);

private:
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
        uint64_t     sizeBytes   = 0;
        uint64_t     freeBytes   = 0;
        uint64_t     totalBytes  = 0;
        float        usedRatio   = -1.0f; // >= 0 for Drive usage bar
    };

    struct HistoryState {
        std::wstring path;
        int          selected = 0;
        int          scrollRow = 0;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * m_scale; }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void PositionOnActiveMonitor();
    void LoadRoot();
    void LoadDirectory(const std::wstring& dirPath, const std::wstring& selectName = L"");
    void OpenSelected();
    void GoUpOneLevel();
    void GoBack();
    void MoveGrid(int dCol, int dRow);
    void PageJump(int dRows);
    void EnsureSelectionVisible();

    void RenderLayered();
    int  HitTestItem(int x, int y) const;

    HWND                 m_hwnd        = nullptr;
    UINT                 m_dpi         = 96;
    float                m_scale       = 1.0f; // Effective DPI + monitor clamp scale
    bool                 m_visible     = false;
    float                m_fadeAlpha   = 0.0f;
    std::wstring         m_capturesDir;
    std::wstring         m_currentPath; // empty == "此电脑" root
    std::wstring         m_errorMsg;
    std::vector<Entry>   m_items;
    std::vector<HistoryState> m_history;
    int                  m_selected    = 0;
    int                  m_scrollRow   = 0;
    int                  m_hoverIdx    = -1;
    bool                 m_tracking    = false;
    std::vector<RECT>    m_itemRects;  // Visible card hit rects (indexed by visible slot)
    std::vector<int>     m_itemSlotIds; // Maps visible slot -> m_items index
    FileBrowserCallbacks m_cb{};
};

#include "pad_commander.h"

#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <unordered_set>

namespace {

constexpr wchar_t PC_WND_CLASS[]     = L"XboxShareCap_DataDeck2077";
constexpr wchar_t VPATH_STARTMENU[]  = L"::STARTMENU::";
constexpr wchar_t VPATH_DESKTOP[]    = L"::DESKTOP::";

constexpr float   PC_PAD             = 32.0f;
constexpr float   PC_PANEL_W         = 1004.0f;
constexpr float   PC_PANEL_H         = 624.0f;
constexpr float   PC_LOGICAL_W       = PC_PANEL_W + PC_PAD * 2.0f;
constexpr float   PC_LOGICAL_H       = PC_PANEL_H + PC_PAD * 2.0f;
constexpr int     PC_VISIBLE_ROWS    = 9;
constexpr size_t  MAX_CACHED_ICONS   = 192;

void SafeReleaseFmt(IDWriteTextFormat*& f) {
    if (f) { f->Release(); f = nullptr; }
}

std::wstring GetKnownFolderStr(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
}

std::wstring ToLowerCopy(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}

std::wstring StripTrailingSlash(std::wstring p) {
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return p;
}

std::wstring FormatSizeShort(uint64_t bytes) {
    wchar_t buf[48]{};
    const double b = static_cast<double>(bytes);
    if (bytes >= (1ULL << 40))      swprintf(buf, std::size(buf), L"%.1f TB", b / static_cast<double>(1ULL << 40));
    else if (bytes >= (1ULL << 30)) swprintf(buf, std::size(buf), L"%.1f GB", b / static_cast<double>(1ULL << 30));
    else if (bytes >= (1ULL << 20)) swprintf(buf, std::size(buf), L"%.1f MB", b / static_cast<double>(1ULL << 20));
    else if (bytes >= (1ULL << 10)) swprintf(buf, std::size(buf), L"%.0f KB", b / static_cast<double>(1ULL << 10));
    else                            swprintf(buf, std::size(buf), L"%llu B",  static_cast<unsigned long long>(bytes));
    return buf;
}

std::wstring LowerExt(const std::wstring& name) {
    const size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return L"";
    std::wstring ext;
    ext.reserve(name.size() - dot - 1);
    for (size_t i = dot + 1; i < name.size(); ++i) {
        ext.push_back(static_cast<wchar_t>(towlower(name[i])));
    }
    return ext;
}

bool IsShortcutExt(const std::wstring& ext) {
    return ext == L"lnk" || ext == L"url" || ext == L"appref-ms";
}

bool IsLaunchableExt(const std::wstring& ext) {
    return ext == L"exe" || ext == L"lnk" || ext == L"url" || ext == L"bat" || ext == L"cmd" || ext == L"appref-ms";
}

std::wstring StripExtension(const std::wstring& name) {
    size_t dot = name.find_last_of(L'.');
    return (dot != std::wstring::npos && dot > 0) ? name.substr(0, dot) : name;
}

std::wstring ParentOf(const std::wstring& path) {
    if (path.empty() || path == VPATH_STARTMENU || path == VPATH_DESKTOP) return L"";
    std::wstring p = StripTrailingSlash(path);
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') return L"";
    size_t pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    if (pos <= 2 && p.size() >= 2 && p[1] == L':') return p.substr(0, pos + 1);
    return p.substr(0, pos);
}

std::wstring LeafOf(const std::wstring& path) {
    if (path.empty()) return L"";
    std::wstring p = StripTrailingSlash(path);
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') return p;
    size_t pos = p.find_last_of(L"\\/");
    return (pos != std::wstring::npos && pos + 1 < p.size()) ? p.substr(pos + 1) : p;
}

std::vector<std::wstring> GetStartMenuDirs() {
    std::vector<std::wstring> dirs;
    std::wstring commonP = GetKnownFolderStr(FOLDERID_CommonPrograms);
    std::wstring userP   = GetKnownFolderStr(FOLDERID_Programs);
    if (!commonP.empty()) dirs.push_back(commonP);
    if (!userP.empty() && _wcsicmp(userP.c_str(), commonP.c_str()) != 0) dirs.push_back(userP);
    return dirs;
}

std::vector<std::wstring> GetDesktopDirs() {
    std::vector<std::wstring> dirs;
    std::wstring userD = GetKnownFolderStr(FOLDERID_Desktop);
    std::wstring pubD  = GetKnownFolderStr(FOLDERID_PublicDesktop);
    if (!userD.empty()) dirs.push_back(userD);
    if (!pubD.empty() && _wcsicmp(pubD.c_str(), userD.c_str()) != 0) dirs.push_back(pubD);
    return dirs;
}

std::wstring ResolveWritableDir(const std::wstring& panePath) {
    if (panePath == VPATH_DESKTOP)   return GetKnownFolderStr(FOLDERID_Desktop);
    if (panePath == VPATH_STARTMENU) return GetKnownFolderStr(FOLDERID_Programs);
    return panePath;
}

bool RunShellFileOp(UINT func, const std::vector<std::wstring>& srcs, const std::wstring& dstDir, bool allowUndo) {
    if (srcs.empty()) return false;
    std::wstring from;
    for (const auto& s : srcs) {
        from += s;
        from.push_back(L'\0');
    }
    from.push_back(L'\0');

    std::wstring to;
    if (!dstDir.empty()) {
        to = dstDir;
        to.push_back(L'\0');
        to.push_back(L'\0');
    }

    SHFILEOPSTRUCTW op{};
    op.wFunc  = func;
    op.pFrom  = from.c_str();
    op.pTo    = dstDir.empty() ? nullptr : to.c_str();
    op.fFlags = static_cast<FILEOP_FLAGS>(
        FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | (allowUndo ? FOF_ALLOWUNDO : 0));
    int rc = SHFileOperationW(&op);
    return (rc == 0 && !op.fAnyOperationsAborted);
}

} // namespace

bool PadCommanderWindow::Create(HINSTANCE hInst, HWND hostWnd, HICON appIcon, PadCommanderCallbacks cb) {
    m_hInst   = hInst;
    m_hostWnd = hostWnd;
    m_cb      = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hIcon         = appIcon;
    wc.hIconSm       = appIcon;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = PC_WND_CLASS;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        PC_WND_CLASS,
        L"PadCommander",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);
    if (m_hwnd) {
        m_surf.BindWindow(m_hwnd);
        if (appIcon) {
            SendMessageW(m_hwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(appIcon));
            SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIcon));
        }
    }
    return m_hwnd != nullptr;
}

void PadCommanderWindow::Destroy() {
    SetAnimating(false);
    ClearShellIconCache();
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseFonts();
    m_surf.Release();
    m_visible = false;
    m_closing = false;
}

void PadCommanderWindow::ReleaseFonts() {
    SafeReleaseFmt(m_fmtTitle);
    SafeReleaseFmt(m_fmtMicro);
    SafeReleaseFmt(m_fmtPath);
    SafeReleaseFmt(m_fmtRow);
    SafeReleaseFmt(m_fmtMeta);
    SafeReleaseFmt(m_fmtBadge);
    SafeReleaseFmt(m_fmtMenu);
    m_fontScale = 0.0f;
}

void PadCommanderWindow::EnsureFonts() {
    if (m_fmtTitle && std::fabs(m_fontScale - m_scale) < 0.005f) return;
    ReleaseFonts();
    auto& eng   = GpuEngine::Instance();
    m_fontScale = m_scale;
    m_fmtTitle = eng.CreateTextFormat(L"Bahnschrift",        S(17.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtMicro = eng.CreateTextFormat(L"Consolas",           S(10.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtPath  = eng.CreateTextFormat(L"Microsoft YaHei UI", S(13.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtRow   = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtMeta  = eng.CreateTextFormat(L"Bahnschrift",        S(12.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    m_fmtBadge = eng.CreateTextFormat(L"Microsoft YaHei UI", S(11.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtMenu  = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
}

void PadCommanderWindow::ClearShellIconCache() {
    for (auto& kv : m_iconCache) {
        if (kv.second) kv.second->Release();
    }
    m_iconCache.clear();
    m_iconCacheGen = 0;
}

ID2D1Bitmap* PadCommanderWindow::GetShellIconBitmap(const std::wstring& fullPath) {
    if (fullPath.empty()) return nullptr;
    const uint32_t curGen = m_surf.Generation();
    if (m_iconCacheGen != curGen) {
        ClearShellIconCache();
        m_iconCacheGen = curGen;
    }

    auto it = m_iconCache.find(fullPath);
    if (it != m_iconCache.end()) return it->second;

    if (m_iconCache.size() >= MAX_CACHED_ICONS) {
        ClearShellIconCache();
        m_iconCacheGen = curGen;
    }

    // Lazily extract real Windows Shell icon for .lnk / .exe / .url (zero extra DLLs!)
    ID2D1Bitmap* bmp = nullptr;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(fullPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) != 0 && sfi.hIcon) {
        bmp = m_surf.CreateBitmapFromHIcon(sfi.hIcon);
        DestroyIcon(sfi.hIcon);
    }
    m_iconCache.emplace(fullPath, bmp);
    return bmp;
}

void PadCommanderWindow::SetAnimating(bool on) {
    if (m_animating == on) return;
    m_animating = on;
    if (on) {
        m_clock.Reset();
        VsyncPacer::Instance().Acquire();
    } else {
        VsyncPacer::Instance().Release();
    }
}

void PadCommanderWindow::TriggerCyberPulse(float cx, float cy, const D2D1_COLOR_F& col, bool scanSweep) {
    m_fxX   = cx;
    m_fxY   = cy;
    m_fxCol = col;
    m_fxSpring.Snap(0.0f);
    m_fxSpring.target = 1.0f;
    if (scanSweep) {
        m_scanSpring.Snap(0.0f);
        m_scanSpring.target = 1.0f;
    }
    SetAnimating(true);
}

void PadCommanderWindow::TriggerActiveRowPulse() {
    const Pane& p = m_panes[m_activePane];
    const RECT& pr = m_paneRects[m_activePane];
    if (pr.right <= pr.left) return;
    const float listTop = static_cast<float>(pr.top) + S(48.0f);
    const float listH   = static_cast<float>(pr.bottom - pr.top) - S(54.0f);
    const float rowH    = listH / static_cast<float>(PC_VISIBLE_ROWS);
    const float ry      = listTop + (static_cast<float>(p.selected - p.scrollTop) + 0.5f) * rowH;
    TriggerCyberPulse((pr.left + pr.right) * 0.5f,
                      std::max(listTop, std::min(static_cast<float>(pr.bottom) - S(16.0f), ry)),
                      Theme::CyberYellow, false);
}

void PadCommanderWindow::SetInitialPaths(const std::wstring& leftDir, const std::wstring& rightDir) {
    m_initLeftDir  = leftDir;
    m_initRightDir = rightDir;
}

void PadCommanderWindow::NotifyPathsChanged() {
    if (m_cb.onPathsChanged) {
        m_cb.onPathsChanged(m_panes[0].path, m_panes[1].path);
    }
}

void PadCommanderWindow::EmitHaptic(HapticCue cue) {
    if (m_cb.onHaptic) m_cb.onHaptic(cue);
}

void PadCommanderWindow::SyncPaneSprings(bool snap) {
    for (int i = 0; i < 2; ++i) {
        const float scr = static_cast<float>(m_panes[i].scrollTop);
        const float sel = static_cast<float>(m_panes[i].selected);
        const float foc = (i == m_activePane) ? 1.0f : 0.0f;
        if (snap) {
            m_scrollSpring[i].Snap(scr);
            m_selSpring[i].Snap(sel);
            m_paneFocus[i].Snap(foc);
        } else {
            m_scrollSpring[i].target = scr;
            m_selSpring[i].target    = sel;
            m_paneFocus[i].target    = foc;
        }
    }
}

void PadCommanderWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_activeMon = mon;
    m_dpi       = GpuEngine::GetMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) area = mi.rcMonitor;

    const float monW = static_cast<float>(area.right - area.left);
    const float monH = static_cast<float>(area.bottom - area.top);
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;

    m_scale = std::min(dpiScale, std::min((monW * 0.94f) / PC_LOGICAL_W, (monH * 0.92f) / PC_LOGICAL_H));
    if (m_scale < 0.68f) m_scale = 0.68f;

    const int w = Si(PC_LOGICAL_W);
    const int h = Si(PC_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + ((area.bottom - area.top) - h) / 2;

    m_surf.EnsureSize(w, h);
    EnsureFonts();
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void PadCommanderWindow::Show() {
    if (!m_hwnd) return;

    if (!m_visible) {
        PositionOnActiveMonitor();
        m_openSpring.Snap(1.0f);
        m_openSpring.velocity = 0.0f;
    }

    auto validSavedPath = [](const std::wstring& d) -> bool {
        if (d.empty()) return false;
        if (d == VPATH_STARTMENU || d == VPATH_DESKTOP) return true;
        DWORD attr = GetFileAttributesW(d.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
    };

    if (!m_initialized) {
        m_initialized = true;
        if (validSavedPath(m_initLeftDir)) LoadPaneDir(m_panes[0], m_initLeftDir);
        else                               LoadPaneRoot(m_panes[0]);

        // Default right pane opens merged Start Menu so game shortcuts + real .lnk icons shine immediately!
        if (validSavedPath(m_initRightDir)) LoadPaneDir(m_panes[1], m_initRightDir);
        else                                LoadPaneDir(m_panes[1], VPATH_STARTMENU);
        m_activePane = 0;
    } else {
        for (int i = 0; i < 2; ++i) {
            if (m_panes[i].path.empty()) LoadPaneRoot(m_panes[i]);
            else                         LoadPaneDir(m_panes[i], m_panes[i].path);
        }
    }

    m_menuOpen   = false;
    m_menuSel    = 0;
    m_hover      = {-1, 0, -1};
    m_visible    = true;
    m_closing    = false;
    m_showTickMs = GetTickCount64();

    m_openSpring.target = 1.0f;
    m_menuSpring.Snap(0.0f);
    m_menuSelSpring.Snap(0.0f);
    m_paneSlide[0].Snap(0.0f);
    m_paneSlide[1].Snap(0.0f);
    m_scanSpring.Snap(0.0f);
    m_scanSpring.target = 1.0f;
    m_fxSpring.Snap(1.0f);
    SyncPaneSprings(true);

    m_openSpring.Snap(1.0f);
    Render();
    ShowWindow(m_hwnd, SW_SHOW);
    m_compAnimActive = m_surf.AnimateEnterExit(true, m_surf.Width() * 0.5f,
                                               m_surf.Height() * 0.5f, -S(14.0f));
    m_compAnimEndMs = GetTickCount64() + 280;
    ForceForegroundWindow(m_hwnd);
    SetAnimating(true);
}

void PadCommanderWindow::Hide() {
    if (!m_hwnd || !m_visible || m_closing) return;
    m_closing           = true;
    m_closeStartMs      = GetTickCount64();
    m_menuOpen          = false;
    m_menuSpring.target = 0.0f;
    m_openSpring.Snap(1.0f);
    Render();
    m_compAnimActive = m_surf.AnimateEnterExit(false, m_surf.Width() * 0.5f,
                                               m_surf.Height() * 0.5f, -S(14.0f));
    m_compAnimEndMs = GetTickCount64() + 180;
    if (!m_compAnimActive) m_openSpring.target = 0.0f;
    SetAnimating(true);
}

void PadCommanderWindow::HideImmediate() {
    if (!m_hwnd || !m_visible) return;
    FinishHide();
}

void PadCommanderWindow::FinishHide() {
    SetAnimating(false);
    m_visible  = false;
    m_closing  = false;
    m_menuOpen = false;
    m_hover    = {-1, 0, -1};
    m_compAnimActive = false;
    m_surf.ResetVisualTransform();
    ShowWindow(m_hwnd, SW_HIDE);
    if (m_cb.onClosed) m_cb.onClosed();
}

void PadCommanderWindow::RefreshIfOnDrives() {
    if (!m_visible || m_closing) return;
    bool changed = false;
    for (int i = 0; i < 2; ++i) {
        if (m_panes[i].path.empty()) {
            LoadPaneRoot(m_panes[i]);
            changed = true;
        }
    }
    if (changed) {
        SyncPaneSprings(false);
        SetAnimating(true);
    }
}

void PadCommanderWindow::StepAnimation() {
    if (!m_animating || !m_visible) {
        SetAnimating(false);
        return;
    }

    const float dt = m_clock.Tick();
    bool moving = false;

    if (m_closing && m_compAnimActive) {
        if (GetTickCount64() < m_compAnimEndMs) return;
        m_compAnimActive = false;
        m_surf.ResetVisualTransform();
        const bool padHeld = (m_cb.areGamepadButtonsDown && m_cb.areGamepadButtonsDown());
        if (padHeld && (GetTickCount64() - m_closeStartMs < 420)) return;
        FinishHide();
        return;
    }
    if (!m_closing && m_compAnimActive) {
        if (GetTickCount64() < m_compAnimEndMs) return;
        m_compAnimActive = false;
        m_surf.ResetVisualTransform();
        Render();
    }
    if (m_closing) {
        moving |= m_openSpring.Step(dt, 0.16f, 0.96f);
        if (m_openSpring.value <= 0.02f) {
            m_openSpring.Snap(0.0f);
            Render();
            const bool padHeld = (m_cb.areGamepadButtonsDown && m_cb.areGamepadButtonsDown());
            if (padHeld && (GetTickCount64() - m_closeStartMs < 420)) {
                return;
            }
            FinishHide();
            return;
        }
    } else {
        m_openSpring.Snap(1.0f);
    }

    for (int i = 0; i < 2; ++i) {
        moving |= m_scrollSpring[i].Step(dt, 0.22f, 0.88f);
        moving |= m_selSpring[i].Step(dt, 0.17f, 0.80f);
        moving |= m_paneFocus[i].Step(dt, 0.20f, 0.88f);
        moving |= m_paneSlide[i].Step(dt, 0.21f, 0.86f);
    }
    moving |= m_menuSpring.Step(dt, 0.22f, 0.82f);
    moving |= m_menuSelSpring.Step(dt, 0.17f, 0.80f);
    moving |= m_scanSpring.Step(dt, 0.44f, 0.96f);
    moving |= m_fxSpring.Step(dt, 0.34f, 0.94f);

    Render();

    if (!moving && !m_closing) {
        SetAnimating(false);
    }
}

void PadCommanderWindow::LoadPaneRoot(Pane& pane, const std::wstring& selectPath) {
    pane.path.clear();
    pane.entries.clear();
    pane.marked.clear();
    pane.errorMsg.clear();

    // Quick-access virtual folders (Start Menu merged + Desktop merged + Downloads + Documents)
    pane.entries.push_back({EntryKind::StartMenu, L"开始菜单", VPATH_STARTMENU, L"所有应用", -1.0f});
    pane.entries.push_back({EntryKind::Folder,    L"桌面",     VPATH_DESKTOP,   L"快捷目录", -1.0f});

    auto addKnown = [&](const wchar_t* label, REFKNOWNFOLDERID id) {
        std::wstring p = GetKnownFolderStr(id);
        if (!p.empty()) {
            pane.entries.push_back({EntryKind::Folder, label, p, L"快捷目录", -1.0f});
        }
    };
    addKnown(L"下载", FOLDERID_Downloads);
    addKnown(L"文档", FOLDERID_Documents);

    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1u << i)) == 0) continue;
        wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
        UINT dtype = GetDriveTypeW(root);
        if (dtype == DRIVE_NO_ROOT_DIR || dtype == DRIVE_UNKNOWN) continue;

        wchar_t volName[128]{};
        GetVolumeInformationW(root, volName, static_cast<DWORD>(std::size(volName)),
                              nullptr, nullptr, nullptr, nullptr, 0);

        std::wstring title = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":";
        if (volName[0] != L'\0') title += L"  " + std::wstring(volName);

        std::wstring meta;
        float usedFrac = -1.0f;
        ULARGE_INTEGER freeBytes{}, totalBytes{}, totalFree{};
        if (GetDiskFreeSpaceExW(root, &freeBytes, &totalBytes, &totalFree) && totalBytes.QuadPart > 0) {
            meta = FormatSizeShort(freeBytes.QuadPart) + L" FREE";
            const double used = static_cast<double>(totalBytes.QuadPart - freeBytes.QuadPart);
            usedFrac = static_cast<float>(std::max(0.0, std::min(1.0, used / static_cast<double>(totalBytes.QuadPart))));
        }

        pane.entries.push_back({EntryKind::Drive, title, root, meta, usedFrac});
    }

    pane.selected  = 0;
    pane.scrollTop = 0;
    if (!selectPath.empty()) {
        for (int i = 0; i < static_cast<int>(pane.entries.size()); ++i) {
            if (_wcsicmp(pane.entries[i].fullPath.c_str(), selectPath.c_str()) == 0) {
                pane.selected = i;
                break;
            }
        }
    }
    EnsureVisible(pane);
}

void PadCommanderWindow::LoadPaneMerged(Pane& pane, const std::wstring& virtualTag,
                                        const std::vector<std::wstring>& dirs, const std::wstring& selectName) {
    pane.path = virtualTag;
    pane.entries.clear();
    pane.marked.clear();
    pane.errorMsg.clear();

    std::vector<Entry> dirsOut, exesOut, filesOut;
    std::unordered_set<std::wstring> seen;

    for (const auto& dir : dirs) {
        if (dir.empty()) continue;
        std::wstring base = dir;
        if (base.back() != L'\\' && base.back() != L'/') base += L'\\';
        std::wstring pattern = base + L"*";

        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileExW(
            pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) continue;
            if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0) continue;

            const std::wstring rawName = fd.cFileName;
            const bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const std::wstring ext = isDir ? L"" : LowerExt(rawName);
            const std::wstring displayName = (!isDir && IsShortcutExt(ext)) ? StripExtension(rawName) : rawName;
            const std::wstring dedupKey = (isDir ? L"D:" : L"F:") + ToLowerCopy(displayName);
            if (!seen.insert(dedupKey).second) continue;

            Entry e{};
            e.name     = displayName;
            e.fullPath = base + rawName;
            if (isDir) {
                e.kind = EntryKind::Folder;
                dirsOut.push_back(std::move(e));
            } else if (IsLaunchableExt(ext)) {
                e.kind = EntryKind::Executable;
                e.meta = IsShortcutExt(ext) ? L"快捷方式"
                                            : FormatSizeShort((static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow);
                exesOut.push_back(std::move(e));
            } else {
                e.kind = EntryKind::File;
                e.meta = FormatSizeShort((static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow);
                filesOut.push_back(std::move(e));
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    auto byName = [](const Entry& a, const Entry& b) {
        return GpuEngine::NaturalCompareW(a.name.c_str(), b.name.c_str()) < 0;
    };
    std::sort(dirsOut.begin(),  dirsOut.end(),  byName);
    std::sort(exesOut.begin(),  exesOut.end(),  byName);
    std::sort(filesOut.begin(), filesOut.end(), byName);

    // Put apps/shortcuts FIRST in Start Menu & Desktop? Actually Folders first, then Shortcuts/EXEs, then Files!
    pane.entries.reserve(dirsOut.size() + exesOut.size() + filesOut.size());
    for (auto& x : exesOut)  pane.entries.push_back(std::move(x));
    for (auto& d : dirsOut)  pane.entries.push_back(std::move(d));
    for (auto& f : filesOut) pane.entries.push_back(std::move(f));

    pane.selected  = 0;
    pane.scrollTop = 0;
    if (!selectName.empty()) {
        for (int i = 0; i < static_cast<int>(pane.entries.size()); ++i) {
            if (_wcsicmp(pane.entries[i].name.c_str(), selectName.c_str()) == 0) {
                pane.selected = i;
                break;
            }
        }
    }
    EnsureVisible(pane);
}

void PadCommanderWindow::LoadPaneDir(Pane& pane, const std::wstring& dirPath, const std::wstring& selectName) {
    if (dirPath == VPATH_STARTMENU) {
        LoadPaneMerged(pane, VPATH_STARTMENU, GetStartMenuDirs(), selectName);
        return;
    }
    if (dirPath == VPATH_DESKTOP) {
        LoadPaneMerged(pane, VPATH_DESKTOP, GetDesktopDirs(), selectName);
        return;
    }

    pane.path = dirPath;
    pane.entries.clear();
    pane.marked.clear();
    pane.errorMsg.clear();

    std::wstring base = dirPath;
    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') base += L'\\';
    std::wstring pattern = base + L"*";

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileExW(
        pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (hFind == INVALID_HANDLE_VALUE) {
        pane.errorMsg  = L"无法访问该目录";
        pane.selected  = 0;
        pane.scrollTop = 0;
        return;
    }

    std::vector<Entry> dirs, exes, files;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) continue;
        if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0) continue;

        const std::wstring rawName = fd.cFileName;
        Entry e{};
        e.fullPath = base + rawName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            e.kind = EntryKind::Folder;
            e.name = rawName;
            dirs.push_back(std::move(e));
        } else {
            const std::wstring ext = LowerExt(rawName);
            const uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            if (IsLaunchableExt(ext)) {
                e.kind = EntryKind::Executable;
                e.name = IsShortcutExt(ext) ? StripExtension(rawName) : rawName;
                e.meta = IsShortcutExt(ext) ? L"快捷方式" : FormatSizeShort(sz);
                exes.push_back(std::move(e));
            } else {
                e.kind = EntryKind::File;
                e.name = rawName;
                e.meta = FormatSizeShort(sz);
                files.push_back(std::move(e));
            }
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    auto byName = [](const Entry& a, const Entry& b) {
        return GpuEngine::NaturalCompareW(a.name.c_str(), b.name.c_str()) < 0;
    };
    std::sort(dirs.begin(),  dirs.end(),  byName);
    std::sort(exes.begin(),  exes.end(),  byName);
    std::sort(files.begin(), files.end(), byName);

    pane.entries.reserve(dirs.size() + exes.size() + files.size());
    for (auto& d : dirs)  pane.entries.push_back(std::move(d));
    for (auto& x : exes)  pane.entries.push_back(std::move(x));
    for (auto& f : files) pane.entries.push_back(std::move(f));

    pane.selected  = 0;
    pane.scrollTop = 0;
    if (!selectName.empty()) {
        for (int i = 0; i < static_cast<int>(pane.entries.size()); ++i) {
            if (_wcsicmp(pane.entries[i].name.c_str(), selectName.c_str()) == 0) {
                pane.selected = i;
                break;
            }
        }
    }
    EnsureVisible(pane);
}

void PadCommanderWindow::EnsureVisible(Pane& pane) {
    const int n = static_cast<int>(pane.entries.size());
    if (n <= 0) { pane.selected = 0; pane.scrollTop = 0; return; }
    pane.selected = std::max(0, std::min(n - 1, pane.selected));
    if (pane.selected < pane.scrollTop) pane.scrollTop = pane.selected;
    else if (pane.selected >= pane.scrollTop + PC_VISIBLE_ROWS) pane.scrollTop = pane.selected - PC_VISIBLE_ROWS + 1;
    pane.scrollTop = std::max(0, std::min(std::max(0, n - PC_VISIBLE_ROWS), pane.scrollTop));
}

void PadCommanderWindow::OpenSelected() {
    Pane& pane = m_panes[m_activePane];
    if (pane.entries.empty() || pane.selected < 0 || pane.selected >= static_cast<int>(pane.entries.size())) return;

    const Entry e = pane.entries[pane.selected];
    if (e.kind == EntryKind::Drive || e.kind == EntryKind::Folder || e.kind == EntryKind::StartMenu) {
        EmitHaptic(HapticCue::Tick);
        LoadPaneDir(pane, e.fullPath);
        m_paneSlide[m_activePane].Snap(1.0f);
        m_paneSlide[m_activePane].target = 0.0f;
        SyncPaneSprings(true);
        NotifyPathsChanged();
        const RECT& pr = m_paneRects[m_activePane];
        TriggerCyberPulse((pr.left + pr.right) * 0.5f, (pr.top + pr.bottom) * 0.5f, Theme::CyberCyan, true);
        return;
    }

    EmitHaptic(HapticCue::Confirm);
    std::wstring workDir = ParentOf(e.fullPath);
    m_modalShellBusy = true;
    HINSTANCE res = ShellExecuteW(
        nullptr, L"open", e.fullPath.c_str(), nullptr,
        workDir.empty() ? nullptr : workDir.c_str(), SW_SHOWNORMAL);
    m_modalShellBusy = false;
    const bool ok = reinterpret_cast<INT_PTR>(res) > 32;
    if (ok) HideImmediate();
    if (m_cb.onLaunched) m_cb.onLaunched(e.name, e.fullPath, e.kind == EntryKind::Executable, ok);
}

void PadCommanderWindow::GoParentInPane(int paneIdx) {
    if (paneIdx < 0 || paneIdx > 1) return;
    Pane& pane = m_panes[paneIdx];
    if (pane.path.empty()) return;

    EmitHaptic(HapticCue::Tick);
    const std::wstring prevFull = pane.path;
    const std::wstring prevLeaf = LeafOf(prevFull);

    if (prevFull == VPATH_STARTMENU || prevFull == VPATH_DESKTOP) {
        LoadPaneRoot(pane, prevFull);
    } else {
        std::wstring parent = ParentOf(prevFull);
        auto matchesAny = [](const std::wstring& p, const std::vector<std::wstring>& list) {
            const std::wstring clean = StripTrailingSlash(p);
            for (const auto& d : list) {
                if (_wcsicmp(clean.c_str(), StripTrailingSlash(d).c_str()) == 0) return true;
            }
            return false;
        };

        if (parent.empty())                             LoadPaneRoot(pane, prevFull);
        else if (matchesAny(parent, GetStartMenuDirs())) LoadPaneDir(pane, VPATH_STARTMENU, prevLeaf);
        else if (matchesAny(parent, GetDesktopDirs()))   LoadPaneDir(pane, VPATH_DESKTOP, prevLeaf);
        else                                             LoadPaneDir(pane, parent, prevLeaf);
    }

    m_paneSlide[paneIdx].Snap(-1.0f);
    m_paneSlide[paneIdx].target = 0.0f;
    SyncPaneSprings(true);
    NotifyPathsChanged();
    const RECT& pr = m_paneRects[paneIdx];
    TriggerCyberPulse((pr.left + pr.right) * 0.5f, (pr.top + pr.bottom) * 0.5f, Theme::CyberRed, true);
}

void PadCommanderWindow::GoParentOrClose() {
    if (m_menuOpen) {
        EmitHaptic(HapticCue::Tick);
        m_menuOpen          = false;
        m_menuSpring.target = 0.0f;
        SetAnimating(true);
        return;
    }
    if (m_panes[m_activePane].path.empty()) {
        EmitHaptic(HapticCue::Tick);
        Hide();
        return;
    }
    GoParentInPane(m_activePane);
}

void PadCommanderWindow::ToggleMarkSelected() {
    Pane& pane = m_panes[m_activePane];
    if (pane.path.empty() || pane.entries.empty()) return;
    const std::wstring& fp = pane.entries[pane.selected].fullPath;
    if (pane.marked.count(fp)) pane.marked.erase(fp);
    else                       pane.marked.insert(fp);
    if (pane.selected + 1 < static_cast<int>(pane.entries.size())) {
        ++pane.selected;
        EnsureVisible(pane);
    }
    EmitHaptic(HapticCue::Tick);
    SyncPaneSprings(false);
    TriggerActiveRowPulse();
}

std::vector<std::wstring> PadCommanderWindow::GatherTargetPaths(const Pane& pane) const {
    std::vector<std::wstring> out;
    if (pane.path.empty()) return out;
    if (!pane.marked.empty()) {
        out.assign(pane.marked.begin(), pane.marked.end());
    } else if (!pane.entries.empty() && pane.selected >= 0 && pane.selected < static_cast<int>(pane.entries.size())) {
        out.push_back(pane.entries[pane.selected].fullPath);
    }
    return out;
}

void PadCommanderWindow::ExecuteMenuAction(int idx) {
    m_menuOpen          = false;
    m_menuSpring.target = 0.0f;

    Pane& src = m_panes[m_activePane];
    Pane& dst = m_panes[1 - m_activePane];

    auto toast = [&](const std::wstring& title, bool err = false) {
        if (m_cb.onStatusToast) m_cb.onStatusToast(title, err);
    };

    switch (idx) {
        case PA_COPY:
        case PA_MOVE: {
            auto files = GatherTargetPaths(src);
            const std::wstring realDst = ResolveWritableDir(dst.path);
            if (files.empty() || realDst.empty()) {
                EmitHaptic(HapticCue::Warning);
                toast(realDst.empty() ? L"另一侧请先进入文件夹" : L"未选中文件", true);
            } else {
                const bool isMove = (idx == PA_MOVE);
                m_modalShellBusy = true;
                bool ok = RunShellFileOp(isMove ? FO_MOVE : FO_COPY, files, realDst, true);
                m_modalShellBusy = false;
                EmitHaptic(ok ? HapticCue::Confirm : HapticCue::Warning);
                toast(ok ? (isMove ? L"已移动" : L"已复制") : (isMove ? L"移动失败" : L"复制失败"), !ok);
                LoadPaneDir(src, src.path);
                LoadPaneDir(dst, dst.path);
                SyncPaneSprings(true);
            }
            break;
        }
        case PA_DELETE: {
            auto files = GatherTargetPaths(src);
            if (files.empty()) {
                EmitHaptic(HapticCue::Warning);
                toast(L"未选中文件", true);
            } else {
                m_modalShellBusy = true;
                bool ok = RunShellFileOp(FO_DELETE, files, L"", true);
                m_modalShellBusy = false;
                EmitHaptic(ok ? HapticCue::Confirm : HapticCue::Warning);
                toast(ok ? L"已移入回收站" : L"删除失败", !ok);
                LoadPaneDir(src, src.path);
                SyncPaneSprings(true);
            }
            break;
        }
        case PA_MKDIR: {
            const std::wstring realSrc = ResolveWritableDir(src.path);
            if (realSrc.empty()) {
                EmitHaptic(HapticCue::Warning);
                toast(L"请先进入目录", true);
            } else {
                std::wstring base = realSrc;
                if (base.back() != L'\\') base += L'\\';
                std::wstring createdName;
                for (int n = 1; n <= 99; ++n) {
                    std::wstring nm = (n == 1) ? L"新建文件夹" : (L"新建文件夹 " + std::to_wstring(n));
                    if (CreateDirectoryW((base + nm).c_str(), nullptr)) {
                        createdName = nm;
                        break;
                    }
                }
                if (!createdName.empty()) {
                    EmitHaptic(HapticCue::Confirm);
                    LoadPaneDir(src, src.path, createdName);
                    SyncPaneSprings(true);
                    toast(L"已新建文件夹");
                } else {
                    EmitHaptic(HapticCue::Warning);
                    toast(L"新建文件夹失败", true);
                }
            }
            break;
        }
        case PA_DRIVES:
            EmitHaptic(HapticCue::Tick);
            LoadPaneRoot(src);
            m_paneSlide[m_activePane].Snap(-1.0f);
            m_paneSlide[m_activePane].target = 0.0f;
            SyncPaneSprings(true);
            NotifyPathsChanged();
            break;
        case PA_REFRESH:
            EmitHaptic(HapticCue::Tick);
            ClearShellIconCache();
            if (src.path.empty()) LoadPaneRoot(src);
            else                  LoadPaneDir(src, src.path);
            if (dst.path.empty()) LoadPaneRoot(dst);
            else                  LoadPaneDir(dst, dst.path);
            SyncPaneSprings(true);
            break;
        case PA_CLOSE:
            EmitHaptic(HapticCue::Tick);
            Hide();
            return;
    }
    SetAnimating(true);
}

void PadCommanderWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible || m_closing) return;

    if (m_menuOpen) {
        switch (key) {
            case OVNAV_UP:
                m_menuSel = (m_menuSel - 1 + PA_COUNT) % PA_COUNT;
                m_menuSelSpring.target = static_cast<float>(m_menuSel);
                EmitHaptic(HapticCue::Tick);
                SetAnimating(true);
                break;
            case OVNAV_DOWN:
                m_menuSel = (m_menuSel + 1) % PA_COUNT;
                m_menuSelSpring.target = static_cast<float>(m_menuSel);
                EmitHaptic(HapticCue::Tick);
                SetAnimating(true);
                break;
            case OVNAV_A:
                ExecuteMenuAction(m_menuSel);
                break;
            case OVNAV_B:
            case OVNAV_Y:
                EmitHaptic(HapticCue::Tick);
                m_menuOpen          = false;
                m_menuSpring.target = 0.0f;
                SetAnimating(true);
                break;
            default: break;
        }
        return;
    }

    Pane& pane = m_panes[m_activePane];
    switch (key) {
        case OVNAV_UP:
            if (!pane.entries.empty()) {
                pane.selected = (pane.selected - 1 + static_cast<int>(pane.entries.size())) % static_cast<int>(pane.entries.size());
                EnsureVisible(pane);
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                TriggerActiveRowPulse();
            }
            break;
        case OVNAV_DOWN:
            if (!pane.entries.empty()) {
                pane.selected = (pane.selected + 1) % static_cast<int>(pane.entries.size());
                EnsureVisible(pane);
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                TriggerActiveRowPulse();
            }
            break;
        case OVNAV_LEFT:
            if (m_activePane != 0) {
                m_activePane = 0;
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                TriggerActiveRowPulse();
            }
            break;
        case OVNAV_RIGHT:
            if (m_activePane != 1) {
                m_activePane = 1;
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                TriggerActiveRowPulse();
            }
            break;
        case OVNAV_LB:
        case OVNAV_RB:
            m_activePane = 1 - m_activePane;
            EmitHaptic(HapticCue::Tick);
            SyncPaneSprings(false);
            TriggerActiveRowPulse();
            break;
        case OVNAV_A: OpenSelected(); break;
        case OVNAV_B: GoParentOrClose(); break;
        case OVNAV_X: ToggleMarkSelected(); break;
        case OVNAV_Y:
            EmitHaptic(HapticCue::Tick);
            m_menuOpen          = true;
            m_menuSel           = 0;
            m_menuSpring.target = 1.0f;
            m_menuSelSpring.Snap(0.0f);
            SetAnimating(true);
            break;
        default: break;
    }
}

PadCommanderWindow::HitTarget PadCommanderWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    if (m_menuOpen) {
        for (int i = 0; i < PA_COUNT; ++i) {
            if (PtInRect(&m_menuRects[i], pt)) return {2, 0, i};
        }
        return {-1, 0, -1};
    }
    if (PtInRect(&m_closeRect, pt)) return {0, 0, 0};
    for (int p = 0; p < 2; ++p) {
        if (!m_panes[p].path.empty() && PtInRect(&m_backRects[p], pt)) {
            return {3, p, 0};
        }
    }
    for (const auto& r : m_rowHits) {
        if (PtInRect(&r.rc, pt)) return {1, r.pane, r.idx};
    }
    return {-1, 0, -1};
}

LRESULT CALLBACK PadCommanderWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PadCommanderWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<PadCommanderWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<PadCommanderWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT PadCommanderWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCHITTEST: {
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &pt);
            const int px = Si(PC_PAD);
            const int py = Si(PC_PAD);
            if (pt.x < px || pt.x > px + Si(PC_PANEL_W) ||
                pt.y < py || pt.y > py + Si(PC_PANEL_H)) {
                return HTTRANSPARENT;
            }
            return HTCLIENT;
        }

        case WM_PAINT:
            ValidateRect(m_hwnd, nullptr);
            if (m_visible) Render();
            return 0;

        case WM_INPUT:
            if (m_hostWnd) {
                SendMessageW(m_hostWnd, msg, wParam, lParam);
            }
            return DefWindowProcW(m_hwnd, msg, wParam, lParam);

        case WM_INPUT_DEVICE_CHANGE:
            if (m_hostWnd) {
                return SendMessageW(m_hostWnd, msg, wParam, lParam);
            }
            break;

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && m_visible && !m_closing && !m_modalShellBusy) {
                HWND newWnd = reinterpret_cast<HWND>(lParam);
                DWORD newPid = 0;
                if (newWnd) GetWindowThreadProcessId(newWnd, &newPid);
                if (newPid == GetCurrentProcessId() && newWnd != nullptr) {
                    return 0;
                }

                const bool userKeySwitch =
                    ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) ||
                    ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                    ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

                bool userMouseOutside = false;
                if ((GetTickCount64() - m_showTickMs > 320) &&
                    (((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
                     ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0))) {
                    POINT pt{};
                    RECT  wr{};
                    if (GetCursorPos(&pt) && GetWindowRect(m_hwnd, &wr) && !PtInRect(&wr, pt)) {
                        userMouseOutside = true;
                    }
                }

                if (userKeySwitch || userMouseOutside) {
                    Hide();
                } else if (m_hostWnd) {
                    PostMessageW(m_hostWnd, WM_APP_ENFORCE_FOCUS, 0, 0);
                }
            }
            return 0;

        case WM_CAPTURECHANGED:
            return 0;

        case WM_MOUSEMOVE: {
            if (!m_tracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_tracking = true;
            }
            HitTarget h = HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (h.kind != m_hover.kind || h.pane != m_hover.pane || h.idx != m_hover.idx) {
                m_hover = h;
                if (h.kind == 2 && h.idx >= 0) {
                    m_menuSel              = h.idx;
                    m_menuSelSpring.target = static_cast<float>(h.idx);
                }
                SetAnimating(true);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hover.kind != -1) {
                m_hover = {-1, 0, -1};
                SetAnimating(true);
            }
            return 0;

        case WM_LBUTTONUP: {
            const int mx = GET_X_LPARAM(lParam);
            const int my = GET_Y_LPARAM(lParam);
            HitTarget h = HitTest(mx, my);
            if (m_menuOpen) {
                if (h.kind == 2 && h.idx >= 0) ExecuteMenuAction(h.idx);
                else {
                    m_menuOpen          = false;
                    m_menuSpring.target = 0.0f;
                    SetAnimating(true);
                }
                return 0;
            }
            if (h.kind == 0) {
                EmitHaptic(HapticCue::Tick);
                Hide();
                return 0;
            }
            if (h.kind == 3) {
                m_activePane = h.pane;
                GoParentInPane(h.pane);
                return 0;
            }
            if (h.kind == 1) {
                const bool alreadySelected = (m_activePane == h.pane && m_panes[h.pane].selected == h.idx);
                m_activePane = h.pane;
                m_panes[h.pane].selected = h.idx;
                EnsureVisible(m_panes[h.pane]);
                SyncPaneSprings(false);
                if (alreadySelected) {
                    OpenSelected();
                } else {
                    EmitHaptic(HapticCue::Tick);
                    TriggerCyberPulse(static_cast<float>(mx), static_cast<float>(my), Theme::CyberYellow, false);
                }
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            if (m_menuOpen) return 0;
            HitTarget h = HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (h.kind == 1) {
                m_activePane = h.pane;
                m_panes[h.pane].selected = h.idx;
                EnsureVisible(m_panes[h.pane]);
                SyncPaneSprings(false);
                OpenSelected();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            GoParentOrClose();
            return 0;

        case WM_MOUSEWHEEL: {
            if (m_menuOpen) return 0;
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &pt);
            int targetPane = m_activePane;
            if (PtInRect(&m_paneRects[0], pt))      targetPane = 0;
            else if (PtInRect(&m_paneRects[1], pt)) targetPane = 1;

            Pane& p = m_panes[targetPane];
            const int maxScroll = std::max(0, static_cast<int>(p.entries.size()) - PC_VISIBLE_ROWS);
            const short delta   = GET_WHEEL_DELTA_WPARAM(wParam);
            p.scrollTop = std::max(0, std::min(maxScroll, p.scrollTop + (delta > 0 ? -3 : 3)));
            SyncPaneSprings(false);
            SetAnimating(true);
            return 0;
        }

        case WM_KEYDOWN:
            if (m_cb.isGamepadActiveRecently && m_cb.isGamepadActiveRecently()) {
                return 0;
            }
            switch (wParam) {
                case VK_UP:     HandleNav(OVNAV_UP);    return 0;
                case VK_DOWN:   HandleNav(OVNAV_DOWN);  return 0;
                case VK_LEFT:   HandleNav(OVNAV_LEFT);  return 0;
                case VK_RIGHT:  HandleNav(OVNAV_RIGHT); return 0;
                case VK_TAB:    HandleNav(OVNAV_RB);    return 0;
                case VK_RETURN: HandleNav(OVNAV_A);     return 0;
                case VK_BACK:
                case VK_ESCAPE: HandleNav(OVNAV_B);     return 0;
                case VK_SPACE:  HandleNav(OVNAV_X);     return 0;
                case 'M':       HandleNav(OVNAV_Y);     return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void PadCommanderWindow::Render() {
    auto* dc = m_surf.BeginDraw();
    if (!dc) return;

    const int bufW    = m_surf.Width();
    const int bufH    = m_surf.Height();
    const float openP = m_openSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, openP * 1.18f));
    if (alpha <= 0.01f) {
        m_surf.EndDraw();
        return;
    }

    const float sc     = 0.945f + 0.055f * openP;
    const float slideY = (1.0f - openP) * S(18.0f);
    const float cx     = static_cast<float>(bufW) * 0.5f;
    const float cy     = static_cast<float>(bufH) * 0.5f;

    dc->SetTransform(
        D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(cx, cy)) *
        D2D1::Matrix3x2F::Translation(0.0f, slideY));

    const float px  = S(PC_PAD);
    const float py  = S(PC_PAD);
    const float pw  = S(PC_PANEL_W);
    const float ph  = S(PC_PANEL_H);
    const float cut = S(26.0f);

    Gfx::DrawCyberPanel(dc, m_surf, px, py, pw, ph, cut, m_scale, alpha,
                        Theme::CyberCyan, Theme::CyberRed,
                        L"DATA // DECK", m_fmtMicro, false, m_scanSpring.value);

    // Header
    const float hdrY = py + S(16.0f);
    const float hdrH = S(34.0f);
    if (auto* ico = m_surf.GetAppIcon(m_hInst, Si(24.0f))) {
        const float ix = px + S(22.0f);
        const float iy = hdrY + (hdrH - S(24.0f)) * 0.5f;
        dc->DrawBitmap(ico, D2D1::RectF(ix, iy, ix + S(24.0f), iy + S(24.0f)), alpha);
    }
    Gfx::DrawTextStr(dc, m_surf, L"PADCOMMANDER // DUAL-PANE", m_fmtTitle,
                     px + S(54.0f), hdrY, S(340.0f), hdrH, Theme::WithAlpha(Theme::TextPri, alpha));

    // Chamfered Close X Button
    const float cSz = S(32.0f);
    const float cX  = px + pw - S(26.0f) - cSz;
    const float cY  = hdrY + (hdrH - cSz) * 0.5f;
    m_closeRect = {
        static_cast<LONG>(cX), static_cast<LONG>(cY),
        static_cast<LONG>(cX + cSz), static_cast<LONG>(cY + cSz)
    };
    const bool closeHov = (m_hover.kind == 0);
    Gfx::FillChamfer(dc, m_surf, cX, cY, cSz, cSz, S(6), 0, S(6), 0,
                     closeHov ? Theme::WithAlpha(Theme::CyberRed, 0.85f * alpha)
                              : Theme::WithAlpha(Theme::SlotFill, alpha));
    Gfx::DrawChamfer(dc, m_surf, cX, cY, cSz, cSz, S(6), 0, S(6), 0,
                     Theme::WithAlpha(Theme::CyberRed, (closeHov ? 1.0f : 0.55f) * alpha), S(1.0f));
    Gfx::Icons::CloseX(dc, m_surf, cX + cSz * 0.5f, cY + cSz * 0.5f, S(13.0f),
                       Theme::WithAlpha(closeHov ? Theme::TextPri : Theme::CyberRed, alpha));

    const float divY = py + S(58.0f);
    dc->DrawLine(D2D1::Point2F(px + S(22.0f), divY), D2D1::Point2F(px + pw - S(22.0f), divY),
                 m_surf.Brush(Theme::WithAlpha(Theme::DividerCyan, alpha)), S(1.0f));
    dc->FillRectangle(D2D1::RectF(px + S(22.0f), divY - S(1.0f), px + S(128.0f), divY + S(1.5f)),
                      m_surf.Brush(Theme::WithAlpha(Theme::CyberCyan, alpha)));

    // Dual Chamfered Cyberdeck Panes
    m_rowHits.clear();
    const float gap   = S(16.0f);
    const float paneY = py + S(70.0f);
    const float paneH = ph - S(90.0f);
    const float paneW = (pw - S(44.0f) - gap) * 0.5f;
    const float pCut  = S(16.0f);

    for (int p = 0; p < 2; ++p) {
        const Pane& pane = m_panes[p];
        const float foc  = std::max(0.0f, std::min(1.0f, m_paneFocus[p].value));
        const float lx   = px + S(22.0f) + p * (paneW + gap);
        m_paneRects[p] = {
            static_cast<LONG>(lx), static_cast<LONG>(paneY),
            static_cast<LONG>(lx + paneW), static_cast<LONG>(paneY + paneH)
        };

        const D2D1_COLOR_F pBorder = Theme::Lerp(Theme::WithAlpha(Theme::CyberRed, 0.35f),
                                                 Theme::WithAlpha(Theme::CyberCyan, 0.90f), foc);
        Gfx::DrawCyberCard(dc, m_surf, lx, paneY, paneW, paneH, pCut,
                           Theme::WithAlpha(Theme::CardDark, alpha),
                           Theme::WithAlpha(pBorder, pBorder.a * alpha),
                           foc > 0.5f ? S(1.4f) : S(1.0f));

        // Pane Header
        const float pHdrH = S(42.0f);
        float textLeft = lx + S(16.0f);
        if (!pane.path.empty()) {
            const float bSz = S(26.0f);
            const float bX  = lx + S(10.0f);
            const float bY  = paneY + (pHdrH - bSz) * 0.5f;
            m_backRects[p] = {
                static_cast<LONG>(bX), static_cast<LONG>(bY),
                static_cast<LONG>(bX + bSz), static_cast<LONG>(bY + bSz)
            };
            const bool bHov = (m_hover.kind == 3 && m_hover.pane == p);
            Gfx::FillChamfer(dc, m_surf, bX, bY, bSz, bSz, S(5), 0, S(5), 0,
                             bHov ? Theme::WithAlpha(Theme::CyberYellow, alpha)
                                  : Theme::WithAlpha(Theme::CyberCyan, 0.14f * alpha));
            Gfx::Icons::ChevronLeft(dc, m_surf, bX + bSz * 0.5f, bY + bSz * 0.5f, S(13.0f),
                                    Theme::WithAlpha(bHov ? Theme::CyberInk : Theme::CyberCyan, alpha));
            textLeft = bX + bSz + S(10.0f);
        } else {
            m_backRects[p] = {};
        }

        const float badgeReserve = pane.marked.empty() ? S(14.0f) : S(82.0f);
        std::wstring headerTxt;
        if (pane.path.empty())                headerTxt = L"此电脑 // ROOT";
        else if (pane.path == VPATH_STARTMENU) headerTxt = L"开始菜单 // START MENU";
        else if (pane.path == VPATH_DESKTOP)   headerTxt = L"桌面 // DESKTOP";
        else                                   headerTxt = pane.path;

        Gfx::DrawTextStr(dc, m_surf, headerTxt, m_fmtPath,
                         textLeft, paneY, (lx + paneW - badgeReserve) - textLeft, pHdrH,
                         Theme::WithAlpha(Theme::Lerp(Theme::TextSec, Theme::CyberCyan, foc), alpha));

        if (!pane.marked.empty()) {
            const float bw = S(66.0f);
            const float bh = S(22.0f);
            const float bx = lx + paneW - bw - S(12.0f);
            const float by = paneY + (pHdrH - bh) * 0.5f;
            Gfx::FillChamfer(dc, m_surf, bx, by, bw, bh, S(5), 0, S(5), 0, Theme::WithAlpha(Theme::CyberYellow, 0.22f * alpha));
            Gfx::DrawChamfer(dc, m_surf, bx, by, bw, bh, S(5), 0, S(5), 0, Theme::WithAlpha(Theme::CyberYellow, 0.85f * alpha), S(1.0f));
            Gfx::DrawTextStr(dc, m_surf, L"已选 " + std::to_wstring(pane.marked.size()), m_fmtBadge,
                             bx, by, bw, bh, Theme::WithAlpha(Theme::CyberYellow, alpha));
        }

        dc->DrawLine(D2D1::Point2F(lx + S(10.0f), paneY + pHdrH),
                     D2D1::Point2F(lx + paneW - S(10.0f), paneY + pHdrH),
                     m_surf.Brush(Theme::WithAlpha(foc > 0.5f ? Theme::DividerCyan : Theme::Divider, alpha)), S(1.0f));

        // List viewport
        const float listY   = paneY + pHdrH + S(6.0f);
        const float listH   = paneH - pHdrH - S(14.0f);
        const float rowH    = listH / static_cast<float>(PC_VISIBLE_ROWS);
        const float slideDx = m_paneSlide[p].value * S(48.0f);
        const float slideAl = std::max(0.0f, 1.0f - std::fabs(m_paneSlide[p].value) * 0.65f) * alpha;

        dc->PushAxisAlignedClip(D2D1::RectF(lx + S(4.0f), listY, lx + paneW - S(4.0f), listY + listH),
                                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        if (!pane.errorMsg.empty()) {
            Gfx::DrawTextStr(dc, m_surf, pane.errorMsg, m_fmtRow,
                             lx + S(20.0f), listY + S(20.0f), paneW - S(40.0f), S(32.0f),
                             Theme::WithAlpha(Theme::CyberRed, slideAl));
        } else if (pane.entries.empty()) {
            Gfx::DrawTextStr(dc, m_surf, L"空文件夹 // EMPTY", m_fmtRow,
                             lx + S(20.0f), listY + S(20.0f), paneW - S(40.0f), S(32.0f),
                             Theme::WithAlpha(Theme::TextMuted, slideAl));
        } else {
            const float scrVal = m_scrollSpring[p].value;
            const float selVal = m_selSpring[p].value;

            // Gliding ELECTRIC CYBER YELLOW (#FCEE0A) Row Highlight (active pane) / Muted Crimson (inactive)
            {
                const float sy  = listY + (selVal - scrVal) * rowH + S(2.0f);
                const float sh  = rowH - S(4.0f);
                const float sx  = lx + S(8.0f) + slideDx;
                const float sw  = paneW - S(16.0f);
                const float rCut = S(9.0f);

                if (foc > 0.05f) {
                    Gfx::FillVertGradChamfer(dc, sx, sy, sw, sh, 0, rCut, 0, rCut,
                                             Theme::WithAlpha(Theme::CyberYellow, foc * slideAl),
                                             Theme::WithAlpha(Theme::CyberYelDeep, foc * slideAl));
                    dc->FillRectangle(D2D1::RectF(sx, sy, sx + S(4.0f), sy + sh - rCut),
                                      m_surf.Brush(Theme::WithAlpha(Theme::CyberCyan, foc * slideAl)));
                }
                if (foc < 0.95f) {
                    Gfx::FillChamfer(dc, m_surf, sx, sy, sw, sh, 0, rCut, 0, rCut,
                                     Theme::WithAlpha(Theme::CyberRed, 0.14f * (1.0f - foc) * slideAl));
                    Gfx::DrawChamfer(dc, m_surf, sx, sy, sw, sh, 0, rCut, 0, rCut,
                                     Theme::WithAlpha(Theme::CyberRed, 0.45f * (1.0f - foc) * slideAl), S(1.0f));
                }
            }

            const int firstVis = std::max(0, static_cast<int>(std::floor(scrVal)) - 1);
            const int lastVis  = std::min(static_cast<int>(pane.entries.size()) - 1, firstVis + PC_VISIBLE_ROWS + 2);

            for (int idx = firstVis; idx <= lastVis; ++idx) {
                const Entry& e   = pane.entries[idx];
                const float ry   = listY + (static_cast<float>(idx) - scrVal) * rowH;
                const float rx   = lx + S(8.0f) + slideDx;
                const float rw   = paneW - S(16.0f);
                const bool isSel = (idx == pane.selected);
                const bool isYel = (isSel && foc > 0.55f);
                const bool isHov = (m_hover.kind == 1 && m_hover.pane == p && m_hover.idx == idx);
                const bool isMrk = (pane.marked.count(e.fullPath) > 0);

                if (ry + rowH > listY && ry < listY + listH) {
                    m_rowHits.push_back({
                        { static_cast<LONG>(lx + S(8.0f)), static_cast<LONG>(std::max(listY, ry)),
                          static_cast<LONG>(lx + paneW - S(8.0f)), static_cast<LONG>(std::min(listY + listH, ry + rowH)) },
                        p, idx
                    });
                }

                if (isHov && !isSel) {
                    Gfx::FillChamfer(dc, m_surf, rx, ry + S(2.0f), rw, rowH - S(4.0f), 0, S(9), 0, S(9),
                                     Theme::WithAlpha(Theme::CyberCyan, 0.10f * slideAl));
                }

                if (isMrk) {
                    dc->FillRectangle(D2D1::RectF(rx + S(7.0f), ry + S(10.0f), rx + S(11.0f), ry + rowH - S(10.0f)),
                                      m_surf.Brush(Theme::WithAlpha(isYel ? Theme::CyberRed : Theme::CyberYellow, slideAl)));
                }

                // Icon: REAL Full-Color Windows Shell Icon for .lnk / .exe / .url!!
                const float icX = rx + S(26.0f);
                const float icY = ry + rowH * 0.5f;
                ID2D1Bitmap* shellBmp = (e.kind == EntryKind::Executable) ? GetShellIconBitmap(e.fullPath) : nullptr;
                if (shellBmp) {
                    const float iSz = S(24.0f);
                    const float ix  = icX - iSz * 0.5f;
                    const float iy  = icY - iSz * 0.5f;
                    // Sleek dark chamfered well when sitting on Cyber Yellow so colorful icons stay razor crisp!
                    if (isYel) {
                        Gfx::FillChamfer(dc, m_surf, ix - S(2.5f), iy - S(2.5f), iSz + S(5.0f), iSz + S(5.0f),
                                         S(4), 0, S(4), 0, Theme::WithAlpha(Theme::CyberInk, 0.88f * slideAl));
                    }
                    dc->DrawBitmap(shellBmp, D2D1::RectF(ix, iy, ix + iSz, iy + iSz),
                                   slideAl, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    D2D1_COLOR_F icCol = isYel                              ? Theme::CyberInk
                                       : (e.kind == EntryKind::StartMenu)   ? Theme::CyberYellow
                                       : (e.kind == EntryKind::Executable)  ? Theme::CyberYellow
                                       : (e.kind == EntryKind::Drive)       ? Theme::CyberCyan
                                       : (e.kind == EntryKind::Folder)      ? Theme::CyberCyan
                                                                            : Theme::TextSec;
                    icCol.a *= slideAl;
                    const float icS = S(19.0f);
                    switch (e.kind) {
                        case EntryKind::Drive:      Gfx::Icons::Drive    (dc, m_surf, icX, icY, icS, icCol); break;
                        case EntryKind::StartMenu:  Gfx::Icons::StartMenu(dc, m_surf, icX, icY, icS, icCol); break;
                        case EntryKind::Folder:     Gfx::Icons::Folder   (dc, m_surf, icX, icY, icS, icCol); break;
                        case EntryKind::Executable: Gfx::Icons::PlayExe  (dc, m_surf, icX, icY, icS, icCol); break;
                        case EntryKind::File:       Gfx::Icons::FileDoc  (dc, m_surf, icX, icY, icS, icCol); break;
                    }
                }

                const bool hasMeta = !e.meta.empty();
                const float metaW  = hasMeta ? S(92.0f) : S(8.0f);
                const float nameX  = rx + S(48.0f);
                const float nameW  = rw - S(54.0f) - metaW;

                D2D1_COLOR_F nmCol = isYel ? Theme::CyberInk
                                   : (e.kind == EntryKind::Executable ? Theme::TextPri : Theme::TextPri);
                nmCol.a *= slideAl;

                if (e.usedFraction >= 0.0f) {
                    Gfx::DrawTextStr(dc, m_surf, e.name, m_fmtRow, nameX, ry + S(4.0f), nameW, rowH * 0.56f, nmCol);
                    const float barX = nameX;
                    const float barY = ry + rowH - S(10.5f);
                    const float barW = std::min(S(168.0f), nameW);
                    const float barH = S(4.0f);
                    dc->FillRectangle(D2D1::RectF(barX, barY, barX + barW, barY + barH),
                                      m_surf.Brush(isYel ? Theme::WithAlpha(Theme::CyberInk, 0.28f * slideAl)
                                                         : Theme::Rgba(255, 255, 255, 0.12f * slideAl)));
                    const D2D1_COLOR_F barCol = isYel ? Theme::CyberInk
                                              : (e.usedFraction > 0.85f ? Theme::CyberRed : Theme::CyberCyan);
                    dc->FillRectangle(D2D1::RectF(barX, barY, barX + std::max(barH, barW * e.usedFraction), barY + barH),
                                      m_surf.Brush(Theme::WithAlpha(barCol, 0.95f * slideAl)));
                } else {
                    Gfx::DrawTextStr(dc, m_surf, e.name, m_fmtRow, nameX, ry, nameW, rowH, nmCol);
                }

                if (hasMeta) {
                    D2D1_COLOR_F mCol = isYel ? Theme::WithAlpha(Theme::CyberInk, 0.80f * slideAl)
                                              : Theme::WithAlpha(Theme::CyberCyan, 0.78f * slideAl);
                    Gfx::DrawTextStr(dc, m_surf, e.meta, m_fmtMeta,
                                     rx + rw - metaW - S(10.0f), ry, metaW, rowH, mCol);
                }
            }

            // Razor-sharp 2077 Scrollbar Rail
            const int total = static_cast<int>(pane.entries.size());
            if (total > PC_VISIBLE_ROWS) {
                const float thumbH = std::max(S(26.0f), listH * (static_cast<float>(PC_VISIBLE_ROWS) / static_cast<float>(total)));
                const float ratio  = std::max(0.0f, std::min(1.0f, scrVal / static_cast<float>(total - PC_VISIBLE_ROWS)));
                const float thumbY = listY + ratio * (listH - thumbH);
                dc->FillRectangle(D2D1::RectF(lx + paneW - S(5.0f), thumbY, lx + paneW - S(2.0f), thumbY + thumbH),
                                  m_surf.Brush(Theme::WithAlpha(foc > 0.5f ? Theme::CyberCyan : Theme::CyberRed, 0.72f * slideAl)));
            }
        }

        dc->PopAxisAlignedClip();
    }

    // Kinetic "神力" Shockwave Ripple clipped cleanly inside Data Deck
    const float fp = m_fxSpring.value;
    if (fp > 0.01f && fp < 0.98f && m_fxX > 0.0f) {
        const float fa = (1.0f - fp) * 0.55f * alpha;
        const float rw = S(36.0f) + fp * S(170.0f);
        const float rh = S(24.0f) + fp * S(88.0f);
        const float rc = S(10.0f) + fp * S(8.0f);
        if (auto* pGeo = m_surf.GetPanelGeo(px, py, pw, ph, cut)) {
            dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pGeo), nullptr);
            Gfx::DrawChamfer(dc, m_surf, m_fxX - rw * 0.5f, m_fxY - rh * 0.5f, rw, rh, 0, rc, 0, rc,
                             Theme::WithAlpha(m_fxCol, fa), S(1.8f));
            dc->PopLayer();
        }
    }

    // Y-Button Tactical Command Modal Sheet
    const float mp = m_menuSpring.value;
    if (mp > 0.015f) {
        const float ma = std::max(0.0f, std::min(1.0f, mp)) * alpha;
        Gfx::FillChamfer(dc, m_surf, px, py, pw, ph, 0, cut, 0, cut, Theme::Rgba(6, 4, 9, 0.68f * ma));

        const float mw  = S(296.0f);
        const float rH  = S(44.0f);
        const float mh  = S(28.0f) + rH * static_cast<float>(PA_COUNT);
        const float mx  = px + (pw - mw) * 0.5f;
        const float my  = py + (ph - mh) * 0.5f + (1.0f - mp) * S(14.0f);

        Gfx::DrawCyberCard(dc, m_surf, mx, my, mw, mh, S(18.0f),
                           Theme::WithAlpha(Theme::CyberBgTop, 0.98f * ma),
                           Theme::WithAlpha(Theme::CyberRed, 0.90f * ma), S(1.5f));

        const float sy   = my + S(14.0f) + m_menuSelSpring.value * rH;
        const bool isDel = (m_menuSelSpring.value > 1.5f && m_menuSelSpring.value < 2.5f);
        Gfx::FillChamfer(dc, m_surf, mx + S(12.0f), sy + S(2.0f), mw - S(24.0f), rH - S(4.0f), 0, S(9), 0, S(9),
                         Theme::WithAlpha(isDel ? Theme::CyberRed : Theme::CyberYellow, ma));

        const wchar_t* menuLabels[PA_COUNT] = {
            L"复制到另一侧",
            L"移动到另一侧",
            L"删除到回收站",
            L"新建文件夹",
            L"返回此电脑",
            L"刷新列表",
            L"关闭"
        };
        for (int i = 0; i < PA_COUNT; ++i) {
            const float iy = my + S(14.0f) + i * rH;
            m_menuRects[i] = {
                static_cast<LONG>(mx + S(12.0f)), static_cast<LONG>(iy),
                static_cast<LONG>(mx + mw - S(12.0f)), static_cast<LONG>(iy + rH)
            };
            const bool active = (m_menuSel == i);
            D2D1_COLOR_F tc = active ? (i == PA_DELETE ? Theme::TextPri : Theme::CyberInk)
                                     : (i == PA_DELETE ? Theme::CyberRed : Theme::TextPri);
            tc.a *= ma;
            Gfx::DrawTextStr(dc, m_surf, menuLabels[i], m_fmtMenu, mx + S(28.0f), iy, mw - S(44.0f), rH, tc);
        }
    }

    m_surf.EndDraw();
}

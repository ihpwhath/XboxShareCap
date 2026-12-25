#include "pad_commander.h"

#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>

namespace {

constexpr wchar_t PC_WND_CLASS[]  = L"XboxShareCap_PadCommanderWnd";
constexpr float   PC_PAD          = 20.0f;
constexpr float   PC_PANEL_W      = 1000.0f;
constexpr float   PC_PANEL_H      = 620.0f;
constexpr float   PC_LOGICAL_W    = PC_PANEL_W + PC_PAD * 2.0f;
constexpr float   PC_LOGICAL_H    = PC_PANEL_H + PC_PAD * 2.0f;
constexpr int     PC_VISIBLE_ROWS = 9;

// Restrained Neutral Dark Grey + Xbox Green Palette
const Gdiplus::Color PC_BG          (248,  17,  18,  20); // #111214
const Gdiplus::Color PC_PANE_BG     (255,  24,  26,  29); // #181A1D
const Gdiplus::Color PC_ROW_HOV     (255,  34,  37,  42); // #22252A
const Gdiplus::Color PC_ROW_SEL     (255,  26,  42,  31); // subtle green-tinted graphite
const Gdiplus::Color PC_BORDER      (255,  44,  48,  54); // #2C3036
const Gdiplus::Color PC_DIVIDER     (255,  36,  39,  44);

const Gdiplus::Color PC_TEXT_PRI    (255, 244, 245, 247); // #F4F5F7
const Gdiplus::Color PC_TEXT_SEC    (255, 148, 154, 164); // #949AA4
const Gdiplus::Color PC_TEXT_MUTED  (255, 104, 110, 120);

const Gdiplus::Color PC_GREEN       (255,  34, 197,  94); // #22C55E
const Gdiplus::Color PC_GREEN_XBOX  (255,  16, 124,  16); // #107C10
const Gdiplus::Color PC_GREEN_BG    ( 42,  34, 197,  94);

void PcAddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = std::min(r * 2.0f, std::min(w, h));
    if (d <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x,         y,         d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y,         d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d,   0.0f, 90.0f);
    path.AddArc(x,         y + h - d, d, d,  90.0f, 90.0f);
    path.CloseFigure();
}

void PcFillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& b,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    PcAddRoundRect(p, x, y, w, h, r);
    g.FillPath(&b, &p);
}

void PcDrawRoundRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    PcAddRoundRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

UINT QueryPcMonitorDpi(HMONITOR mon) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    HMODULE hShcore = LoadLibraryW(L"shcore.dll");
    if (hShcore) {
        auto fn = reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(hShcore, "GetDpiForMonitor"));
        UINT dx = 96, dy = 96;
        if (fn && SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx >= 72) {
            FreeLibrary(hShcore);
            return dx;
        }
        FreeLibrary(hShcore);
    }
    HDC hdc = GetDC(nullptr);
    UINT d = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return d >= 72 ? d : 96;
}

std::wstring GetDesktopPath() {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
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
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return L"";
    std::wstring ext = name.substr(dot + 1);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext;
}

bool IsLaunchableExt(const std::wstring& ext) {
    return ext == L"exe" || ext == L"lnk" || ext == L"bat" || ext == L"cmd" || ext == L"url";
}

std::wstring ParentOf(const std::wstring& path) {
    if (path.empty()) return L"";
    std::wstring p = path;
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') return L"";
    size_t pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    if (pos <= 2 && p.size() >= 2 && p[1] == L':') return p.substr(0, pos + 1);
    return p.substr(0, pos);
}

std::wstring LeafOf(const std::wstring& path) {
    if (path.empty()) return L"";
    std::wstring p = path;
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') return p;
    size_t pos = p.find_last_of(L"\\/");
    return (pos != std::wstring::npos && pos + 1 < p.size()) ? p.substr(pos + 1) : p;
}

// SHFileOperation helper ported from PadCommander src/platform/windows.rs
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

void DrawAppIconFromResource(Gdiplus::Graphics& g, HINSTANCE hInst, float x, float y, float s) {
    int pxSize = std::max(16, static_cast<int>(s + 0.5f));
    HICON hIcon = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, pxSize, pxSize, LR_DEFAULTCOLOR));
    if (hIcon) {
        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromHICON(hIcon);
        if (bmp) {
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(bmp, x, y, s, s);
            delete bmp;
        }
        DestroyIcon(hIcon);
    }
}

void DrawDriveGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.08f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.88f, h = s * 0.60f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f;
    PcDrawRoundRect(g, pen, x, y, w, h, s * 0.12f);
    g.DrawLine(&pen, x, y + h * 0.58f, x + w, y + h * 0.58f);
    Gdiplus::SolidBrush dot(col);
    float dr = s * 0.06f;
    g.FillEllipse(&dot, x + w * 0.76f - dr, y + h * 0.79f - dr, dr * 2, dr * 2);
}

void DrawFolderGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    const float w = s * 0.88f, h = s * 0.68f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f;
    Gdiplus::GraphicsPath p;
    p.AddLine(x, y + h * 0.22f, x, y + h * 0.90f);
    p.AddLine(x, y + h * 0.90f, x + w, y + h * 0.90f);
    p.AddLine(x + w, y + h * 0.90f, x + w, y + h * 0.22f);
    p.AddLine(x + w, y + h * 0.22f, x + w * 0.46f, y + h * 0.22f);
    p.AddLine(x + w * 0.46f, y + h * 0.22f, x + w * 0.36f, y + h * 0.05f);
    p.AddLine(x + w * 0.36f, y + h * 0.05f, x, y + h * 0.05f);
    p.CloseFigure();
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.08f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawPath(&pen, &p);
}

void DrawExeGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.08f));
    float r = s * 0.40f;
    g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
    Gdiplus::SolidBrush fill(col);
    Gdiplus::PointF tri[3] = {
        { cx - s * 0.10f, cy - s * 0.16f },
        { cx - s * 0.10f, cy + s * 0.16f },
        { cx + s * 0.18f, cy             },
    };
    g.FillPolygon(&fill, tri, 3);
}

void DrawFileGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.08f));
    const float w = s * 0.66f, h = s * 0.82f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f;
    PcDrawRoundRect(g, pen, x, y, w, h, s * 0.10f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.38f, x + w * 0.78f, y + h * 0.38f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.60f, x + w * 0.64f, y + h * 0.60f);
}

} // namespace

PadCommanderWindow::~PadCommanderWindow() {
    Destroy();
}

bool PadCommanderWindow::Create(HINSTANCE hInst, PadCommanderCallbacks cb) {
    m_hInst = hInst;
    m_cb    = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = PC_WND_CLASS;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        PC_WND_CLASS,
        L"PadCommander",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);
    return m_hwnd != nullptr;
}

void PadCommanderWindow::Destroy() {
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_COMMANDER_ANIM);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_visible = false;
}

void PadCommanderWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi = QueryPcMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) area = mi.rcMonitor;

    const float monW = static_cast<float>(area.right - area.left);
    const float monH = static_cast<float>(area.bottom - area.top);
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;

    float maxScaleW = (monW * 0.94f) / PC_LOGICAL_W;
    float maxScaleH = (monH * 0.92f) / PC_LOGICAL_H;
    m_scale = std::min(dpiScale, std::min(maxScaleW, maxScaleH));
    if (m_scale < 0.65f) m_scale = 0.65f;

    const int w = Si(PC_LOGICAL_W);
    const int h = Si(PC_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + ((area.bottom - area.top) - h) / 2;
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void PadCommanderWindow::Show() {
    if (!m_hwnd) return;
    PositionOnActiveMonitor();

    if (!m_initialized) {
        LoadPaneRoot(m_panes[0]);
        std::wstring desk = GetDesktopPath();
        if (!desk.empty()) LoadPaneDir(m_panes[1], desk);
        else LoadPaneRoot(m_panes[1]);
        m_activePane  = 0;
        m_initialized = true;
    } else {
        for (int i = 0; i < 2; ++i) {
            if (m_panes[i].path.empty()) LoadPaneRoot(m_panes[i]);
            else {
                int s = m_panes[i].selected;
                int t = m_panes[i].scrollTop;
                LoadPaneDir(m_panes[i], m_panes[i].path);
                m_panes[i].selected  = s;
                m_panes[i].scrollTop = t;
                EnsureVisible(m_panes[i]);
            }
        }
    }

    m_menuOpen  = false;
    m_menuSel   = 0;
    m_visible   = true;
    m_hover     = {-1, 0, -1};
    m_fadeAlpha = 0.18f;

    RenderLayered();
    ShowWindow(m_hwnd, SW_SHOW);
    SetForegroundWindow(m_hwnd);
    SetFocus(m_hwnd);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetTimer(m_hwnd, TIMER_COMMANDER_ANIM, 16, nullptr);
}

void PadCommanderWindow::Hide() {
    if (!m_hwnd || !m_visible) return;
    m_visible  = false;
    m_menuOpen = false;
    KillTimer(m_hwnd, TIMER_COMMANDER_ANIM);
    ShowWindow(m_hwnd, SW_HIDE);
    if (m_cb.onClosed) m_cb.onClosed();
}

void PadCommanderWindow::LoadPaneRoot(Pane& pane, const std::wstring& selectPath) {
    pane.path.clear();
    pane.entries.clear();
    pane.marked.clear();
    pane.errorMsg.clear();
    pane.selected  = 0;
    pane.scrollTop = 0;

    // Desktop shortcut at top
    std::wstring desk = GetDesktopPath();
    if (!desk.empty()) {
        Entry e{};
        e.kind     = EntryKind::Folder;
        e.name     = L"桌面";
        e.fullPath = desk;
        pane.entries.push_back(std::move(e));
    }

    // Logical drives (matching PadCommander windows.rs)
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
        UINT dt = GetDriveTypeW(root);
        if (dt != DRIVE_FIXED && dt != DRIVE_REMOVABLE && dt != DRIVE_REMOTE) continue;

        wchar_t vol[128]{};
        GetVolumeInformationW(root, vol, static_cast<DWORD>(std::size(vol)),
                              nullptr, nullptr, nullptr, nullptr, 0);
        ULARGE_INTEGER freeAvail{}, totalBytes{}, totalFree{};
        bool hasSpace = (GetDiskFreeSpaceExW(root, &freeAvail, &totalBytes, &totalFree) != FALSE);

        Entry e{};
        e.kind     = EntryKind::Drive;
        e.fullPath = root;
        e.name     = (vol[0] != L'\0')
                   ? (std::wstring(vol) + L" (" + root[0] + L":)")
                   : (L"本地磁盘 (" + std::wstring(1, root[0]) + L":)");
        if (hasSpace && totalBytes.QuadPart > 0) {
            e.meta = FormatSizeShort(freeAvail.QuadPart);
        }
        pane.entries.push_back(std::move(e));
    }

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

void PadCommanderWindow::LoadPaneDir(Pane& pane, const std::wstring& dirPath, const std::wstring& selectName) {
    pane.path = dirPath;
    pane.entries.clear();
    pane.marked.clear();
    pane.errorMsg.clear();
    pane.selected  = 0;
    pane.scrollTop = 0;

    std::wstring base = dirPath;
    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') base += L'\\';
    std::wstring pattern = base + L'*';

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (hFind == INVALID_HANDLE_VALUE) {
        pane.errorMsg = (GetLastError() == ERROR_ACCESS_DENIED) ? L"无访问权限" : L"空文件夹";
        return;
    }

    do {
        const wchar_t* fn = fd.cFileName;
        if (wcscmp(fn, L".") == 0 || wcscmp(fn, L"..") == 0) continue;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) && (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM)) {
            continue;
        }

        Entry e{};
        e.name     = fn;
        e.fullPath = base + fn;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            e.kind = EntryKind::Folder;
        } else {
            uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            std::wstring ext = LowerExt(e.name);
            e.kind = IsLaunchableExt(ext) ? EntryKind::Executable : EntryKind::File;
            e.meta = FormatSizeShort(sz);
        }
        pane.entries.push_back(std::move(e));
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    // Folders -> Executables -> Files (alphabetical)
    std::sort(pane.entries.begin(), pane.entries.end(), [](const Entry& a, const Entry& b) {
        if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });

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
    if (n <= 0) {
        pane.selected  = 0;
        pane.scrollTop = 0;
        return;
    }
    pane.selected = std::max(0, std::min(n - 1, pane.selected));
    const int maxScroll = std::max(0, n - PC_VISIBLE_ROWS);
    if (pane.selected < pane.scrollTop) pane.scrollTop = pane.selected;
    else if (pane.selected >= pane.scrollTop + PC_VISIBLE_ROWS) pane.scrollTop = pane.selected - PC_VISIBLE_ROWS + 1;
    pane.scrollTop = std::max(0, std::min(maxScroll, pane.scrollTop));
}

void PadCommanderWindow::OpenSelected() {
    Pane& pane = m_panes[m_activePane];
    if (pane.entries.empty()) return;
    const Entry item = pane.entries[pane.selected];

    if (item.kind == EntryKind::Drive || item.kind == EntryKind::Folder) {
        LoadPaneDir(pane, item.fullPath);
        RenderLayered();
        return;
    }

    const bool isExe = (item.kind == EntryKind::Executable);
    std::wstring workDir = ParentOf(item.fullPath);
    HINSTANCE res = ShellExecuteW(
        nullptr, L"open",
        item.fullPath.c_str(),
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        SW_SHOWNORMAL);
    const bool ok = (reinterpret_cast<INT_PTR>(res) > 32);

    Hide();
    if (m_cb.onLaunched) m_cb.onLaunched(item.name, item.fullPath, isExe, ok);
}

void PadCommanderWindow::GoParentOrClose() {
    Pane& pane = m_panes[m_activePane];
    if (pane.path.empty()) {
        Hide();
        return;
    }
    std::wstring prev   = pane.path;
    std::wstring leaf   = LeafOf(pane.path);
    std::wstring parent = ParentOf(pane.path);
    if (parent.empty()) LoadPaneRoot(pane, prev);
    else LoadPaneDir(pane, parent, leaf);
    RenderLayered();
}

void PadCommanderWindow::ToggleMarkSelected() {
    Pane& pane = m_panes[m_activePane];
    if (pane.entries.empty()) return;
    const Entry& item = pane.entries[pane.selected];
    if (item.kind == EntryKind::Drive) return;

    auto it = pane.marked.find(item.fullPath);
    if (it != pane.marked.end()) pane.marked.erase(it);
    else pane.marked.insert(item.fullPath);

    if (pane.selected + 1 < static_cast<int>(pane.entries.size())) {
        pane.selected++;
        EnsureVisible(pane);
    }
    RenderLayered();
}

std::vector<std::wstring> PadCommanderWindow::GatherTargetPaths(const Pane& pane) const {
    if (!pane.marked.empty()) {
        return std::vector<std::wstring>(pane.marked.begin(), pane.marked.end());
    }
    if (!pane.entries.empty() && pane.selected >= 0 && pane.selected < static_cast<int>(pane.entries.size())) {
        const Entry& e = pane.entries[pane.selected];
        if (e.kind != EntryKind::Drive) return { e.fullPath };
    }
    return {};
}

void PadCommanderWindow::ExecuteMenuAction(int idx) {
    m_menuOpen = false;
    Pane& src  = m_panes[m_activePane];
    Pane& dst  = m_panes[1 - m_activePane];

    switch (idx) {
        case PA_COPY:
        case PA_MOVE: {
            auto paths = GatherTargetPaths(src);
            if (paths.empty() || dst.path.empty()) {
                if (m_cb.onStatusToast) m_cb.onStatusToast(L"请先在另一侧打开目标文件夹", true);
                break;
            }
            bool ok = RunShellFileOp(idx == PA_COPY ? FO_COPY : FO_MOVE, paths, dst.path, false);
            if (ok) {
                if (!src.path.empty()) LoadPaneDir(src, src.path);
                if (!dst.path.empty()) LoadPaneDir(dst, dst.path);
                if (m_cb.onStatusToast) m_cb.onStatusToast(idx == PA_COPY ? L"复制完成" : L"移动完成", false);
            } else if (m_cb.onStatusToast) {
                m_cb.onStatusToast(idx == PA_COPY ? L"复制失败" : L"移动失败", true);
            }
            break;
        }
        case PA_DELETE: {
            auto paths = GatherTargetPaths(src);
            if (paths.empty()) break;
            bool ok = RunShellFileOp(FO_DELETE, paths, L"", true);
            if (ok) {
                if (!src.path.empty()) LoadPaneDir(src, src.path);
                if (m_cb.onStatusToast) m_cb.onStatusToast(L"已移至回收站", false);
            } else if (m_cb.onStatusToast) {
                m_cb.onStatusToast(L"删除失败", true);
            }
            break;
        }
        case PA_MKDIR: {
            if (src.path.empty()) break;
            std::wstring base = src.path;
            if (base.back() != L'\\' && base.back() != L'/') base += L'\\';
            std::wstring name = L"新建文件夹";
            std::wstring full = base + name;
            for (int n = 2; GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES && n < 100; ++n) {
                name = L"新建文件夹 (" + std::to_wstring(n) + L")";
                full = base + name;
            }
            if (CreateDirectoryW(full.c_str(), nullptr)) {
                LoadPaneDir(src, src.path, name);
                if (m_cb.onStatusToast) m_cb.onStatusToast(L"已创建：" + name, false);
            }
            break;
        }
        case PA_DRIVES:
            LoadPaneRoot(src);
            break;
        case PA_REFRESH:
            for (int i = 0; i < 2; ++i) {
                if (m_panes[i].path.empty()) LoadPaneRoot(m_panes[i]);
                else LoadPaneDir(m_panes[i], m_panes[i].path);
            }
            break;
        case PA_CLOSE:
            Hide();
            return;
        default:
            break;
    }
    RenderLayered();
}

void PadCommanderWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible) return;

    if (m_menuOpen) {
        switch (key) {
            case OVNAV_UP:
                m_menuSel = (m_menuSel - 1 + PA_COUNT) % PA_COUNT;
                RenderLayered();
                break;
            case OVNAV_DOWN:
                m_menuSel = (m_menuSel + 1) % PA_COUNT;
                RenderLayered();
                break;
            case OVNAV_A:
                ExecuteMenuAction(m_menuSel);
                break;
            case OVNAV_B:
            case OVNAV_Y:
                m_menuOpen = false;
                RenderLayered();
                break;
            default:
                break;
        }
        return;
    }

    Pane& pane = m_panes[m_activePane];
    switch (key) {
        case OVNAV_UP:
            if (!pane.entries.empty() && pane.selected > 0) {
                pane.selected--;
                EnsureVisible(pane);
                RenderLayered();
            }
            break;
        case OVNAV_DOWN:
            if (!pane.entries.empty() && pane.selected + 1 < static_cast<int>(pane.entries.size())) {
                pane.selected++;
                EnsureVisible(pane);
                RenderLayered();
            }
            break;
        case OVNAV_LEFT:
            if (m_activePane != 0) { m_activePane = 0; RenderLayered(); }
            break;
        case OVNAV_RIGHT:
            if (m_activePane != 1) { m_activePane = 1; RenderLayered(); }
            break;
        case OVNAV_LB:
            if (!pane.entries.empty()) {
                pane.selected = std::max(0, pane.selected - PC_VISIBLE_ROWS);
                EnsureVisible(pane);
                RenderLayered();
            }
            break;
        case OVNAV_RB:
            if (!pane.entries.empty()) {
                pane.selected = std::min(static_cast<int>(pane.entries.size()) - 1, pane.selected + PC_VISIBLE_ROWS);
                EnsureVisible(pane);
                RenderLayered();
            }
            break;
        case OVNAV_A:
            OpenSelected();
            break;
        case OVNAV_B:
            GoParentOrClose();
            break;
        case OVNAV_X:
            ToggleMarkSelected();
            break;
        case OVNAV_Y:
            m_menuOpen = true;
            m_menuSel  = 0;
            RenderLayered();
            break;
        default:
            break;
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
    for (const auto& rh : m_rowHits) {
        if (PtInRect(&rh.rc, pt)) return {1, rh.pane, rh.idx};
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
        case WM_KEYDOWN:
            switch (wParam) {
                case VK_UP:     HandleNav(OVNAV_UP);    return 0;
                case VK_DOWN:   HandleNav(OVNAV_DOWN);  return 0;
                case VK_LEFT:   HandleNav(OVNAV_LEFT);  return 0;
                case VK_RIGHT:  HandleNav(OVNAV_RIGHT); return 0;
                case VK_TAB:    m_activePane = 1 - m_activePane; RenderLayered(); return 0;
                case VK_PRIOR:  HandleNav(OVNAV_LB);    return 0;
                case VK_NEXT:   HandleNav(OVNAV_RB);    return 0;
                case VK_RETURN: HandleNav(OVNAV_A);     return 0;
                case VK_BACK:   HandleNav(OVNAV_B);     return 0;
                case VK_ESCAPE:
                    if (m_menuOpen) { m_menuOpen = false; RenderLayered(); }
                    else Hide();
                    return 0;
                case VK_SPACE:  HandleNav(OVNAV_X);     return 0;
                case VK_F9:     HandleNav(OVNAV_Y);     return 0;
            }
            break;

        case WM_MOUSEMOVE: {
            if (!m_tracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_tracking = true;
            }
            HitTarget h = HitTest(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (h.kind != m_hover.kind || h.pane != m_hover.pane || h.idx != m_hover.idx) {
                m_hover = h;
                if (h.kind == 2) m_menuSel = h.idx;
                RenderLayered();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hover.kind != -1) {
                m_hover = {-1, 0, -1};
                RenderLayered();
            }
            return 0;

        case WM_LBUTTONUP: {
            HitTarget h = HitTest(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (h.kind == 0) {
                Hide();
            } else if (h.kind == 2) {
                ExecuteMenuAction(h.idx);
            } else if (h.kind == 1) {
                if (m_activePane == h.pane && m_panes[h.pane].selected == h.idx) {
                    OpenSelected();
                } else {
                    m_activePane = h.pane;
                    m_panes[h.pane].selected = h.idx;
                    EnsureVisible(m_panes[h.pane]);
                    RenderLayered();
                }
            } else if (m_menuOpen) {
                m_menuOpen = false;
                RenderLayered();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            if (m_menuOpen) { m_menuOpen = false; RenderLayered(); }
            else GoParentOrClose();
            return 0;

        case WM_MOUSEWHEEL: {
            if (!m_menuOpen) {
                short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                Pane& pane  = m_panes[m_activePane];
                int maxScr  = std::max(0, static_cast<int>(pane.entries.size()) - PC_VISIBLE_ROWS);
                int next    = std::max(0, std::min(maxScr, pane.scrollTop + (delta > 0 ? -2 : 2)));
                if (next != pane.scrollTop) {
                    pane.scrollTop = next;
                    RenderLayered();
                }
            }
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(m_hwnd, &pt);
                SetCursor(LoadCursorW(nullptr, HitTest(pt.x, pt.y).kind >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_TIMER:
            if (wParam == TIMER_COMMANDER_ANIM) {
                m_fadeAlpha += 0.16f;
                if (m_fadeAlpha >= 1.0f) {
                    m_fadeAlpha = 1.0f;
                    KillTimer(m_hwnd, TIMER_COMMANDER_ANIM);
                }
                if (m_visible) RenderLayered();
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void PadCommanderWindow::RenderLayered() {
    if (!m_hwnd) return;

    const int W = Si(PC_LOGICAL_W);
    const int H = Si(PC_LOGICAL_H);
    if (W <= 0 || H <= 0) return;

    HDC hScreen = GetDC(nullptr);
    HDC memDC   = CreateCompatibleDC(hScreen);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = W;
    bmi.bmiHeader.biHeight      = -H;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp   = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    m_rowHits.clear();

    {
        Gdiplus::Graphics g(memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float px = S(PC_PAD);
        const float py = S(PC_PAD);
        const float pw = S(PC_PANEL_W);
        const float ph = S(PC_PANEL_H);
        const float pr = S(22);

        // Ambient shadow
        for (int i = 4; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 3.4f);
            float yOff   = S(static_cast<float>(i) * 1.5f);
            BYTE  alpha  = static_cast<BYTE>(14 + (5 - i) * 7);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            PcFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.25f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.35f);
        }

        // Clean neutral dark grey frame
        Gdiplus::SolidBrush bgBrush(PC_BG);
        PcFillRoundRect(g, bgBrush, px, py, pw, ph, pr);
        Gdiplus::Pen outerPen(PC_BORDER, S(1.1f));
        PcDrawRoundRect(g, outerPen, px, py, pw, ph, pr);

        // Crisp large typography
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle   (&ff, S(19.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fPaneHdr (&ff, S(14.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fItem    (&ff, S(16.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fItemBold(&ff, S(16.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fMeta    (&ff, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fMenu    (&ff, S(16.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        Gdiplus::StringFormat sfPath;
        sfPath.SetAlignment(Gdiplus::StringAlignmentNear);
        sfPath.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfPath.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfPath.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);

        Gdiplus::StringFormat sfRight;
        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
        sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::SolidBrush priBrush(PC_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(PC_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(PC_TEXT_MUTED);
        Gdiplus::SolidBrush greenBrush(PC_GREEN);

        // ====================================================================
        // Minimal Clean Header (Title + Close Button only, ZERO clutter text)
        // ====================================================================
        const float padX = S(24);
        const float hdrY = py + S(18);
        DrawAppIconFromResource(g, m_hInst, px + padX, hdrY, S(28));
        g.DrawString(L"PadCommander", -1, &fTitle,
                     Gdiplus::RectF(px + padX + S(40), hdrY - S(2), S(260), S(32)), &sfLeft, &priBrush);

        const float clsS = S(34);
        const float clsX = px + pw - padX - clsS;
        const float clsY = hdrY - S(3);
        m_closeRect = { static_cast<LONG>(clsX), static_cast<LONG>(clsY),
                        static_cast<LONG>(clsX + clsS), static_cast<LONG>(clsY + clsS) };
        if (m_hover.kind == 0) {
            Gdiplus::SolidBrush hb(PC_ROW_HOV);
            PcFillRoundRect(g, hb, clsX, clsY, clsS, clsS, S(10));
        }
        Gdiplus::Pen clsPen(m_hover.kind == 0 ? PC_TEXT_PRI : PC_TEXT_SEC, S(1.8f));
        clsPen.SetStartCap(Gdiplus::LineCapRound);
        clsPen.SetEndCap(Gdiplus::LineCapRound);
        float ccx = clsX + clsS * 0.5f, ccy = clsY + clsS * 0.5f, crd = S(5.5f);
        g.DrawLine(&clsPen, ccx - crd, ccy - crd, ccx + crd, ccy + crd);
        g.DrawLine(&clsPen, ccx + crd, ccy - crd, ccx - crd, ccy + crd);

        // ====================================================================
        // Dual Panes (Left & Right)
        // ====================================================================
        const float panesTop = py + S(66);
        const float panesH   = ph - S(90);
        const float paneGap  = S(16);
        const float paneW    = (pw - padX * 2.0f - paneGap) * 0.5f;
        const float paneR    = S(16);

        for (int p = 0; p < 2; ++p) {
            const float x = px + padX + p * (paneW + paneGap);
            const Pane& pane = m_panes[p];
            const bool active = (p == m_activePane);

            Gdiplus::SolidBrush pb(PC_PANE_BG);
            PcFillRoundRect(g, pb, x, panesTop, paneW, panesH, paneR);

            Gdiplus::Pen pp(active ? PC_GREEN : PC_BORDER, active ? S(1.6f) : S(1.0f));
            PcDrawRoundRect(g, pp, x, panesTop, paneW, panesH, paneR);

            // Pane Path Header (46px)
            const float hdrH = S(46);
            std::wstring hdrText = pane.path.empty() ? L"此电脑" : pane.path;
            g.DrawString(hdrText.c_str(), -1, &fPaneHdr,
                         Gdiplus::RectF(x + S(16), panesTop, paneW - S(74), hdrH),
                         &sfPath, active ? &priBrush : &secBrush);

            if (!pane.marked.empty()) {
                wchar_t mk[24]{};
                swprintf(mk, std::size(mk), L"已选 %d", static_cast<int>(pane.marked.size()));
                g.DrawString(mk, -1, &fMeta,
                             Gdiplus::RectF(x + paneW - S(72), panesTop, S(56), hdrH), &sfRight, &greenBrush);
            }

            Gdiplus::Pen dp(PC_DIVIDER, S(1.0f));
            g.DrawLine(&dp, x + S(14), panesTop + hdrH, x + paneW - S(14), panesTop + hdrH);

            // Entries list (9 spacious rows)
            const float listTop = panesTop + hdrH + S(8);
            const float listH   = panesH - hdrH - S(16);
            const float rowH    = listH / static_cast<float>(PC_VISIBLE_ROWS);

            if (pane.entries.empty()) {
                std::wstring em = pane.errorMsg.empty() ? L"空文件夹" : pane.errorMsg;
                g.DrawString(em.c_str(), -1, &fItem,
                             Gdiplus::RectF(x, listTop + listH * 0.38f, paneW, S(34)), &sfCenter, &mutedBrush);
            } else {
                const int n = static_cast<int>(pane.entries.size());
                for (int vis = 0; vis < PC_VISIBLE_ROWS; ++vis) {
                    const int idx = pane.scrollTop + vis;
                    if (idx >= n) break;

                    const Entry& e  = pane.entries[idx];
                    const float ry  = listTop + vis * rowH;
                    const float rx  = x + S(8);
                    const float rw  = paneW - S(22);
                    const float rh  = rowH - S(4);

                    m_rowHits.push_back({
                        { static_cast<LONG>(rx), static_cast<LONG>(ry),
                          static_cast<LONG>(rx + rw), static_cast<LONG>(ry + rh) },
                        p, idx
                    });

                    const bool sel    = (active && idx == pane.selected);
                    const bool hov    = (!m_menuOpen && m_hover.kind == 1 && m_hover.pane == p && m_hover.idx == idx);
                    const bool marked = (pane.marked.find(e.fullPath) != pane.marked.end());

                    if (sel) {
                        Gdiplus::SolidBrush sb(PC_ROW_SEL);
                        PcFillRoundRect(g, sb, rx, ry, rw, rh, S(10));
                        Gdiplus::Pen sp(PC_GREEN, S(1.5f));
                        PcDrawRoundRect(g, sp, rx, ry, rw, rh, S(10));
                    } else if (hov) {
                        Gdiplus::SolidBrush hb(PC_ROW_HOV);
                        PcFillRoundRect(g, hb, rx, ry, rw, rh, S(10));
                    }

                    // Mark indicator bar on far left
                    if (marked) {
                        Gdiplus::SolidBrush mb(PC_GREEN);
                        PcFillRoundRect(g, mb, rx + S(4), ry + S(8), S(3.5f), rh - S(16), S(2));
                    }

                    // Crisp monochrome / Xbox-green vector glyph
                    const float icx = rx + S(24);
                    const float icy = ry + rh * 0.5f;
                    const float ics = S(20);
                    Gdiplus::Color icCol = (e.kind == EntryKind::Executable || sel || marked) ? PC_GREEN : PC_TEXT_SEC;
                    switch (e.kind) {
                        case EntryKind::Drive:      DrawDriveGlyph (g, icx, icy, ics, icCol); break;
                        case EntryKind::Folder:     DrawFolderGlyph(g, icx, icy, ics, icCol); break;
                        case EntryKind::Executable: DrawExeGlyph   (g, icx, icy, ics, icCol); break;
                        case EntryKind::File:       DrawFileGlyph  (g, icx, icy, ics, icCol); break;
                    }

                    const float metaW = e.meta.empty() ? 0.0f : S(78);
                    const float tx    = rx + S(44);
                    const float tw    = rw - S(52) - metaW;

                    g.DrawString(e.name.c_str(), -1, sel ? &fItemBold : &fItem,
                                 Gdiplus::RectF(tx, ry, tw, rh), &sfLeft,
                                 (sel || marked) ? &priBrush : &secBrush);

                    if (!e.meta.empty()) {
                        g.DrawString(e.meta.c_str(), -1, &fMeta,
                                     Gdiplus::RectF(rx + rw - metaW - S(8), ry, metaW, rh),
                                     &sfRight, &mutedBrush);
                    }
                }

                // Slim scrollbar when pane scrolls
                if (n > PC_VISIBLE_ROWS) {
                    const float sbx = x + paneW - S(9);
                    const float sbw = S(3.5f);
                    Gdiplus::SolidBrush track(PC_DIVIDER);
                    PcFillRoundRect(g, track, sbx, listTop, sbw, listH, sbw * 0.5f);
                    float ratio = static_cast<float>(PC_VISIBLE_ROWS) / static_cast<float>(n);
                    float th    = std::max(S(26), listH * ratio);
                    float frac  = static_cast<float>(pane.scrollTop) / static_cast<float>(n - PC_VISIBLE_ROWS);
                    Gdiplus::SolidBrush thumb(active ? PC_GREEN : PC_TEXT_MUTED);
                    PcFillRoundRect(g, thumb, sbx, listTop + (listH - th) * frac, sbw, th, sbw * 0.5f);
                }
            }
        }

        // ====================================================================
        // PadCommander Actions Modal (triggered by Y / F9)
        // ====================================================================
        if (m_menuOpen) {
            Gdiplus::SolidBrush dim(Gdiplus::Color(150, 10, 11, 13));
            PcFillRoundRect(g, dim, px, py, pw, ph, pr);

            const float mw   = S(320);
            const float rowH = S(46);
            const float mh   = S(58) + rowH * static_cast<float>(PA_COUNT) + S(14);
            const float mx   = px + (pw - mw) * 0.5f;
            const float my   = py + (ph - mh) * 0.5f;

            Gdiplus::SolidBrush mbg(PC_PANE_BG);
            PcFillRoundRect(g, mbg, mx, my, mw, mh, S(18));
            Gdiplus::Pen mbdr(PC_GREEN, S(1.4f));
            PcDrawRoundRect(g, mbdr, mx, my, mw, mh, S(18));

            g.DrawString(L"操作", -1, &fTitle,
                         Gdiplus::RectF(mx + S(20), my + S(12), mw - S(40), S(34)), &sfLeft, &priBrush);

            const wchar_t* menuLabels[PA_COUNT] = {
                L"复制到另一侧",
                L"移动到另一侧",
                L"删除到回收站",
                L"新建文件夹",
                L"此电脑",
                L"刷新",
                L"关闭"
            };
            for (int i = 0; i < PA_COUNT; ++i) {
                const float ry = my + S(54) + i * rowH;
                const float rx = mx + S(12);
                const float rw = mw - S(24);
                const float rh = rowH - S(6);
                m_menuRects[i] = { static_cast<LONG>(rx), static_cast<LONG>(ry),
                                   static_cast<LONG>(rx + rw), static_cast<LONG>(ry + rh) };
                const bool sel = (i == m_menuSel);
                if (sel) {
                    Gdiplus::SolidBrush sb(PC_GREEN_XBOX);
                    PcFillRoundRect(g, sb, rx, ry, rw, rh, S(11));
                }
                g.DrawString(menuLabels[i], -1, &fMenu,
                             Gdiplus::RectF(rx + S(14), ry, rw - S(28), rh), &sfLeft,
                             sel ? &priBrush : &secBrush);
            }
        }
    }

    POINT ptSrc{0, 0};
    SIZE  szWnd{W, H};
    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.BlendFlags          = 0;
    bf.SourceConstantAlpha = static_cast<BYTE>(std::max(0.0f, std::min(1.0f, m_fadeAlpha)) * 255.0f);
    bf.AlphaFormat         = AC_SRC_ALPHA;

    UpdateLayeredWindow(m_hwnd, hScreen, nullptr, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(memDC, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDC);
    ReleaseDC(nullptr, hScreen);
}

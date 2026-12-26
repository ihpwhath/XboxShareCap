#include "pad_commander.h"
#include "gfx_cache.h"

#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>

namespace {

constexpr wchar_t PC_WND_CLASS[]  = L"XboxShareCap_PadCommanderWnd";
constexpr float   PC_PAD          = 30.0f; // Headroom for spring shadow & sheet bounce
constexpr float   PC_PANEL_W      = 1000.0f;
constexpr float   PC_PANEL_H      = 620.0f;
constexpr float   PC_LOGICAL_W    = PC_PANEL_W + PC_PAD * 2.0f;
constexpr float   PC_LOGICAL_H    = PC_PANEL_H + PC_PAD * 2.0f;
constexpr int     PC_VISIBLE_ROWS = 9;

// Apple-grade Neutral Dark Material + Xbox Green Palette
const Gdiplus::Color PC_BG_TOP      (248,  24,  26,  30);
const Gdiplus::Color PC_BG_BOT      (248,  15,  16,  19);
const Gdiplus::Color PC_RIM_TOP     ( 38, 255, 255, 255);
const Gdiplus::Color PC_RIM_BOT     (  8, 255, 255, 255);
const Gdiplus::Color PC_PANE_BG     (255,  23,  25,  29);
const Gdiplus::Color PC_ROW_HOV     (255,  34,  37,  43);
const Gdiplus::Color PC_BORDER      (255,  46,  50,  57);
const Gdiplus::Color PC_DIVIDER     ( 24, 255, 255, 255);

const Gdiplus::Color PC_TEXT_PRI    (255, 246, 247, 250);
const Gdiplus::Color PC_TEXT_SEC    (255, 152, 158, 168);
const Gdiplus::Color PC_TEXT_MUTED  (255, 104, 110, 120);

const Gdiplus::Color PC_GREEN       (255,  34, 197,  94);
const Gdiplus::Color PC_GREEN_XBOX  (255,  16, 124,  16);

Gdiplus::Color PcLerpColor(const Gdiplus::Color& a, const Gdiplus::Color& b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    auto mix = [&](BYTE c1, BYTE c2) -> BYTE {
        return static_cast<BYTE>(c1 + (c2 - c1) * t + 0.5f);
    };
    return Gdiplus::Color(mix(a.GetA(), b.GetA()),
                          mix(a.GetR(), b.GetR()),
                          mix(a.GetG(), b.GetG()),
                          mix(a.GetB(), b.GetB()));
}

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

std::wstring GetKnownFolderStr(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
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
    ReleaseBackbuffer();
    if (m_iconBmp) {
        delete static_cast<Gdiplus::Bitmap*>(m_iconBmp);
        m_iconBmp = nullptr;
        m_iconPx  = 0;
    }
    m_visible    = false;
    m_closing    = false;
    m_animActive = false;
}

void PadCommanderWindow::EnsureBackbuffer(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (m_memDC && m_hBmp && m_bufW == w && m_bufH == h) return;
    ReleaseBackbuffer();

    HDC hScreen = GetDC(nullptr);
    m_memDC = CreateCompatibleDC(hScreen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    m_hBmp = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (m_hBmp) {
        m_oldBmp = SelectObject(m_memDC, m_hBmp);
        m_bufW   = w;
        m_bufH   = h;
    }
    ReleaseDC(nullptr, hScreen);
}

void PadCommanderWindow::ReleaseBackbuffer() {
    if (m_memDC) {
        if (m_oldBmp) {
            SelectObject(m_memDC, m_oldBmp);
            m_oldBmp = nullptr;
        }
        if (m_hBmp) {
            DeleteObject(m_hBmp);
            m_hBmp = nullptr;
        }
        DeleteDC(m_memDC);
        m_memDC = nullptr;
    }
    m_bufW = 0;
    m_bufH = 0;
}

void PadCommanderWindow::EnsureCachedIcon(int pxSize) {
    if (m_iconBmp && m_iconPx == pxSize) return;
    if (m_iconBmp) {
        delete static_cast<Gdiplus::Bitmap*>(m_iconBmp);
        m_iconBmp = nullptr;
    }
    m_iconPx = pxSize;
    HICON hIcon = static_cast<HICON>(LoadImageW(
        m_hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, pxSize, pxSize, LR_DEFAULTCOLOR));
    if (hIcon) {
        m_iconBmp = Gdiplus::Bitmap::FromHICON(hIcon);
        DestroyIcon(hIcon);
    }
}

void PadCommanderWindow::StartAnimTimer() {
    if (!m_hwnd) return;
    if (!m_animActive) {
        m_animActive = true;
        m_clock.Reset();
        SetTimer(m_hwnd, TIMER_COMMANDER_ANIM, 8, nullptr);
    }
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

void PadCommanderWindow::OnAnimTick() {
    if (!m_hwnd || !m_visible) return;
    const float dt = m_clock.Tick();

    bool moving = false;
    if (m_closing) {
        moving |= m_openSpring.Step(dt, 0.19f, 0.96f);
        if (m_openSpring.value <= 0.025f) {
            FinishHide();
            return;
        }
    } else {
        moving |= m_openSpring.Step(dt, 0.34f, 0.82f);
    }

    for (int i = 0; i < 2; ++i) {
        moving |= m_scrollSpring[i].Step(dt, 0.25f, 0.88f);
        moving |= m_selSpring[i].Step(dt, 0.20f, 0.82f);
        moving |= m_paneFocus[i].Step(dt, 0.24f, 0.88f);
        moving |= m_paneSlide[i].Step(dt, 0.23f, 0.86f);
    }
    moving |= m_menuSpring.Step(dt, 0.26f, 0.82f);
    moving |= m_menuSelSpring.Step(dt, 0.20f, 0.82f);

    RenderLayered();

    if (!moving && !m_closing) {
        KillTimer(m_hwnd, TIMER_COMMANDER_ANIM);
        m_animActive = false;
    }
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

void PadCommanderWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi = GfxUtil::GetMonitorDpiCached(mon);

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

    const bool wasClosing = m_closing;
    if (!m_visible) {
        PositionOnActiveMonitor();
        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.6f;
    }

    auto dirExists = [](const std::wstring& d) -> bool {
        if (d.empty()) return false;
        DWORD attr = GetFileAttributesW(d.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
    };

    if (!m_initialized) {
        if (dirExists(m_initLeftDir)) LoadPaneDir(m_panes[0], m_initLeftDir);
        else                          LoadPaneRoot(m_panes[0]);

        if (dirExists(m_initRightDir)) {
            LoadPaneDir(m_panes[1], m_initRightDir);
        } else {
            std::wstring desk = GetKnownFolderStr(FOLDERID_Desktop);
            if (!desk.empty()) LoadPaneDir(m_panes[1], desk);
            else               LoadPaneRoot(m_panes[1]);
        }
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
    m_closing   = false;
    m_hover     = {-1, 0, -1};

    m_openSpring.target = 1.0f;
    m_menuSpring.Snap(0.0f);
    m_menuSelSpring.Snap(0.0f);
    m_paneSlide[0].Snap(0.0f);
    m_paneSlide[1].Snap(0.0f);
    SyncPaneSprings(true);

    RenderLayered();
    if (!wasClosing) {
        ShowWindow(m_hwnd, SW_SHOW);
    }
    ForceForegroundWindow(m_hwnd);
    StartAnimTimer();
}

void PadCommanderWindow::Hide() {
    if (!m_hwnd || !m_visible || m_closing) return;
    m_closing           = true;
    m_menuOpen          = false;
    m_menuSpring.target = 0.0f;
    m_openSpring.target = 0.0f;
    StartAnimTimer();
}

void PadCommanderWindow::HideImmediate() {
    if (!m_hwnd || !m_visible) return;
    FinishHide();
}

void PadCommanderWindow::FinishHide() {
    if (!m_hwnd) return;
    const bool wasVisible = m_visible;
    m_visible    = false;
    m_closing    = false;
    m_animActive = false;
    m_menuOpen   = false;
    KillTimer(m_hwnd, TIMER_COMMANDER_ANIM);
    ShowWindow(m_hwnd, SW_HIDE);
    if (wasVisible && m_cb.onClosed) {
        m_cb.onClosed();
    }
}

void PadCommanderWindow::LoadPaneRoot(Pane& pane, const std::wstring& selectPath) {
    pane.path.clear();
    pane.entries.clear();
    pane.marked.clear();
    pane.errorMsg.clear();
    pane.selected  = 0;
    pane.scrollTop = 0;

    auto addKnown = [&](REFKNOWNFOLDERID id, const wchar_t* label) {
        std::wstring p = GetKnownFolderStr(id);
        if (!p.empty()) {
            Entry e{};
            e.kind     = EntryKind::Folder;
            e.name     = label;
            e.fullPath = p;
            pane.entries.push_back(std::move(e));
        }
    };
    addKnown(FOLDERID_Desktop,   L"桌面");
    addKnown(FOLDERID_Downloads, L"下载");
    addKnown(FOLDERID_Documents, L"文档");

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
            double used = static_cast<double>(totalBytes.QuadPart - freeAvail.QuadPart)
                        / static_cast<double>(totalBytes.QuadPart);
            e.usedFraction = static_cast<float>(std::max(0.0, std::min(1.0, used)));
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

    // Folders -> Executables -> Files (natural numeric Explorer/Finder sorting)
    std::sort(pane.entries.begin(), pane.entries.end(), [](const Entry& a, const Entry& b) {
        if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        return GfxUtil::NaturalCompareW(a.name.c_str(), b.name.c_str()) < 0;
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
        m_scrollSpring[m_activePane].Snap(static_cast<float>(pane.scrollTop));
        m_selSpring[m_activePane].Snap(static_cast<float>(pane.selected));
        // iOS UINavigationController push slide from right
        m_paneSlide[m_activePane].Snap(26.0f);
        m_paneSlide[m_activePane].target = 0.0f;
        NotifyPathsChanged();
        EmitHaptic(HapticCue::Confirm);
        StartAnimTimer();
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

    EmitHaptic(ok ? HapticCue::Confirm : HapticCue::Warning);
    if (m_cb.onLaunched) m_cb.onLaunched(item.name, item.fullPath, isExe, ok);
    HideImmediate();
}

void PadCommanderWindow::GoParentOrClose() {
    Pane& pane = m_panes[m_activePane];
    if (pane.path.empty()) {
        EmitHaptic(HapticCue::Tick);
        Hide();
        return;
    }
    std::wstring prev   = pane.path;
    std::wstring leaf   = LeafOf(pane.path);
    std::wstring parent = ParentOf(pane.path);
    if (parent.empty()) LoadPaneRoot(pane, prev);
    else LoadPaneDir(pane, parent, leaf);
    m_scrollSpring[m_activePane].Snap(static_cast<float>(pane.scrollTop));
    m_selSpring[m_activePane].Snap(static_cast<float>(pane.selected));
    // iOS UINavigationController pop slide from left
    m_paneSlide[m_activePane].Snap(-26.0f);
    m_paneSlide[m_activePane].target = 0.0f;
    NotifyPathsChanged();
    EmitHaptic(HapticCue::Tick);
    StartAnimTimer();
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
    EmitHaptic(HapticCue::Tick);
    SyncPaneSprings(false);
    StartAnimTimer();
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
    m_menuOpen          = false;
    m_menuSpring.target = 0.0f;
    Pane& src           = m_panes[m_activePane];
    Pane& dst           = m_panes[1 - m_activePane];

    switch (idx) {
        case PA_COPY:
        case PA_MOVE: {
            auto paths = GatherTargetPaths(src);
            if (paths.empty() || dst.path.empty()) {
                EmitHaptic(HapticCue::Warning);
                if (m_cb.onStatusToast) m_cb.onStatusToast(L"请先在另一侧打开目标文件夹", true);
                break;
            }
            bool ok = RunShellFileOp(idx == PA_COPY ? FO_COPY : FO_MOVE, paths, dst.path, false);
            EmitHaptic(ok ? HapticCue::Confirm : HapticCue::Warning);
            if (ok) {
                if (!src.path.empty()) LoadPaneDir(src, src.path);
                if (!dst.path.empty()) LoadPaneDir(dst, dst.path);
                SyncPaneSprings(true);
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
            EmitHaptic(HapticCue::Warning);
            if (ok) {
                if (!src.path.empty()) LoadPaneDir(src, src.path);
                SyncPaneSprings(true);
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
                SyncPaneSprings(true);
                EmitHaptic(HapticCue::Confirm);
                if (m_cb.onStatusToast) m_cb.onStatusToast(L"已创建：" + name, false);
            }
            break;
        }
        case PA_DRIVES:
            LoadPaneRoot(src);
            SyncPaneSprings(true);
            m_paneSlide[m_activePane].Snap(-22.0f);
            m_paneSlide[m_activePane].target = 0.0f;
            NotifyPathsChanged();
            EmitHaptic(HapticCue::Tick);
            break;
        case PA_REFRESH:
            for (int i = 0; i < 2; ++i) {
                if (m_panes[i].path.empty()) LoadPaneRoot(m_panes[i]);
                else LoadPaneDir(m_panes[i], m_panes[i].path);
            }
            SyncPaneSprings(true);
            EmitHaptic(HapticCue::Tick);
            break;
        case PA_CLOSE:
            EmitHaptic(HapticCue::Tick);
            Hide();
            return;
        default:
            break;
    }
    StartAnimTimer();
}

void PadCommanderWindow::HandleNav(OverlayNavKey key) {
    if (!IsVisible()) return;

    if (m_menuOpen) {
        switch (key) {
            case OVNAV_UP:
                m_menuSel = (m_menuSel - 1 + PA_COUNT) % PA_COUNT;
                m_menuSelSpring.target = static_cast<float>(m_menuSel);
                EmitHaptic(HapticCue::Tick);
                StartAnimTimer();
                break;
            case OVNAV_DOWN:
                m_menuSel = (m_menuSel + 1) % PA_COUNT;
                m_menuSelSpring.target = static_cast<float>(m_menuSel);
                EmitHaptic(HapticCue::Tick);
                StartAnimTimer();
                break;
            case OVNAV_A:
                ExecuteMenuAction(m_menuSel);
                break;
            case OVNAV_B:
            case OVNAV_Y:
                m_menuOpen = false;
                m_menuSpring.target = 0.0f;
                EmitHaptic(HapticCue::Tick);
                StartAnimTimer();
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
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                StartAnimTimer();
            }
            break;
        case OVNAV_DOWN:
            if (!pane.entries.empty() && pane.selected + 1 < static_cast<int>(pane.entries.size())) {
                pane.selected++;
                EnsureVisible(pane);
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                StartAnimTimer();
            }
            break;
        case OVNAV_LEFT:
            if (m_activePane != 0) {
                m_activePane = 0;
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                StartAnimTimer();
            }
            break;
        case OVNAV_RIGHT:
            if (m_activePane != 1) {
                m_activePane = 1;
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                StartAnimTimer();
            }
            break;
        case OVNAV_LB:
            if (!pane.entries.empty()) {
                pane.selected = std::max(0, pane.selected - PC_VISIBLE_ROWS);
                EnsureVisible(pane);
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                StartAnimTimer();
            }
            break;
        case OVNAV_RB:
            if (!pane.entries.empty()) {
                pane.selected = std::min(static_cast<int>(pane.entries.size()) - 1, pane.selected + PC_VISIBLE_ROWS);
                EnsureVisible(pane);
                EmitHaptic(HapticCue::Tick);
                SyncPaneSprings(false);
                StartAnimTimer();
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
            m_menuSelSpring.Snap(0.0f);
            m_menuSpring.target = 1.0f;
            EmitHaptic(HapticCue::Confirm);
            StartAnimTimer();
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
                case VK_TAB:
                    m_activePane = 1 - m_activePane;
                    SyncPaneSprings(false);
                    StartAnimTimer();
                    return 0;
                case VK_PRIOR:  HandleNav(OVNAV_LB);    return 0;
                case VK_NEXT:   HandleNav(OVNAV_RB);    return 0;
                case VK_RETURN: HandleNav(OVNAV_A);     return 0;
                case VK_BACK:   HandleNav(OVNAV_B);     return 0;
                case VK_ESCAPE:
                    if (m_menuOpen) { m_menuOpen = false; m_menuSpring.target = 0.0f; StartAnimTimer(); }
                    else Hide();
                    return 0;
                case VK_SPACE:  HandleNav(OVNAV_X);     return 0;
                case VK_F9:     HandleNav(OVNAV_Y);     return 0;
            }
            break;

        case WM_MOUSEMOVE: {
            if (!IsVisible()) return 0;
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
                if (h.kind == 2) {
                    m_menuSel = h.idx;
                    m_menuSelSpring.target = static_cast<float>(h.idx);
                    StartAnimTimer();
                } else {
                    RenderLayered();
                }
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hover.kind != -1) {
                m_hover = {-1, 0, -1};
                if (IsVisible()) RenderLayered();
            }
            return 0;

        case WM_LBUTTONUP: {
            if (!IsVisible()) return 0;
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
                    SyncPaneSprings(false);
                    StartAnimTimer();
                }
            } else if (m_menuOpen) {
                m_menuOpen = false;
                m_menuSpring.target = 0.0f;
                StartAnimTimer();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            if (!IsVisible()) return 0;
            if (m_menuOpen) { m_menuOpen = false; m_menuSpring.target = 0.0f; StartAnimTimer(); }
            else GoParentOrClose();
            return 0;

        case WM_MOUSEWHEEL: {
            if (IsVisible() && !m_menuOpen) {
                short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                Pane& pane  = m_panes[m_activePane];
                int maxScr  = std::max(0, static_cast<int>(pane.entries.size()) - PC_VISIBLE_ROWS);
                int next    = std::max(0, std::min(maxScr, pane.scrollTop + (delta > 0 ? -3 : 3)));
                if (next != pane.scrollTop) {
                    pane.scrollTop = next;
                    SyncPaneSprings(false);
                    StartAnimTimer();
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
                OnAnimTick();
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

    EnsureBackbuffer(W, H);
    if (!m_memDC || !m_hBmp) return;

    HDC hScreen = GetDC(nullptr);
    m_rowHits.clear();

    const float openP = m_openSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, openP * 1.18f));
    const auto& sh    = GfxUtil::Shared();

    {
        Gdiplus::Graphics g(m_memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float px = S(PC_PAD);
        const float py = S(PC_PAD);
        const float pw = S(PC_PANEL_W);
        const float ph = S(PC_PANEL_H);
        const float pr = S(24);

        const float sheetScale = 0.92f + 0.08f * openP;
        const float slideY     = (1.0f - openP) * S(22.0f);
        const float pivotX     = px + pw * 0.5f;
        const float pivotY     = py + ph * 0.5f;
        g.TranslateTransform(pivotX, pivotY + slideY);
        g.ScaleTransform(sheetScale, sheetScale);
        g.TranslateTransform(-pivotX, -pivotY);

        // Crisp 3-pass ambient + contact drop shadow
        for (int i = 3; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 4.8f);
            float yOff   = S(static_cast<float>(i) * 2.1f);
            BYTE  sa     = static_cast<BYTE>(15 + (4 - i) * 11);
            Gdiplus::SolidBrush shB(Gdiplus::Color(sa, 0, 0, 0));
            PcFillRoundRect(g, shB, px - spread * 0.5f, py - spread * 0.15f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.35f);
        }

        Gdiplus::LinearGradientBrush bgGrad(
            Gdiplus::PointF(px, py), Gdiplus::PointF(px, py + ph), PC_BG_TOP, PC_BG_BOT);
        PcFillRoundRect(g, bgGrad, px, py, pw, ph, pr);
        Gdiplus::Pen outerPen(PC_BORDER, S(1.1f));
        PcDrawRoundRect(g, outerPen, px, py, pw, ph, pr);

        Gdiplus::LinearGradientBrush rimGrad(
            Gdiplus::PointF(px, py), Gdiplus::PointF(px, py + ph * 0.35f), PC_RIM_TOP, PC_RIM_BOT);
        Gdiplus::Pen rimPen(&rimGrad, S(1.0f));
        PcDrawRoundRect(g, rimPen, px + S(1.0f), py + S(1.0f), pw - S(2.0f), ph - S(2.0f), pr - S(1.0f));

        Gdiplus::Font fTitle   (&sh.uiFamily, S(19.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fPaneHdr (&sh.uiFamily, S(14.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fItem    (&sh.uiFamily, S(16.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fItemBold(&sh.uiFamily, S(16.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fMeta    (&sh.uiFamily, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fMenu    (&sh.uiFamily, S(16.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

        Gdiplus::SolidBrush priBrush(PC_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(PC_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(PC_TEXT_MUTED);
        Gdiplus::SolidBrush greenBrush(PC_GREEN);

        const float padX  = S(24);
        const float hdrY  = py + S(18);
        const float iconS = S(28);
        EnsureCachedIcon(std::max(16, static_cast<int>(iconS + 0.5f)));
        if (m_iconBmp) {
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(static_cast<Gdiplus::Bitmap*>(m_iconBmp), px + padX, hdrY, iconS, iconS);
        }
        g.DrawString(L"PadCommander", -1, &fTitle,
                     Gdiplus::RectF(px + padX + S(40), hdrY - S(2), S(260), S(32)), &sh.sfLeft, &priBrush);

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

        const float panesTop = py + S(66);
        const float panesH   = ph - S(90);
        const float paneGap  = S(16);
        const float paneW    = (pw - padX * 2.0f - paneGap) * 0.5f;
        const float paneR    = S(18);

        for (int p = 0; p < 2; ++p) {
            const float x     = px + padX + p * (paneW + paneGap);
            const Pane& pane  = m_panes[p];
            const float focus = std::max(0.0f, std::min(1.0f, m_paneFocus[p].value));
            const bool active = (p == m_activePane);

            Gdiplus::SolidBrush pb(PC_PANE_BG);
            PcFillRoundRect(g, pb, x, panesTop, paneW, panesH, paneR);

            Gdiplus::Color paneBorderCol = PcLerpColor(PC_BORDER, PC_GREEN, focus);
            Gdiplus::Pen pp(paneBorderCol, S(1.0f + 0.65f * focus));
            PcDrawRoundRect(g, pp, x, panesTop, paneW, panesH, paneR);

            const float hdrH = S(46);
            std::wstring hdrText = pane.path.empty() ? L"此电脑" : pane.path;
            Gdiplus::SolidBrush hdrBrush(PcLerpColor(PC_TEXT_SEC, PC_TEXT_PRI, focus));
            g.DrawString(hdrText.c_str(), -1, &fPaneHdr,
                         Gdiplus::RectF(x + S(16), panesTop, paneW - S(74), hdrH),
                         &sh.sfPath, &hdrBrush);

            if (!pane.marked.empty()) {
                wchar_t mk[24]{};
                swprintf(mk, std::size(mk), L"已选 %d", static_cast<int>(pane.marked.size()));
                g.DrawString(mk, -1, &fMeta,
                             Gdiplus::RectF(x + paneW - S(72), panesTop, S(56), hdrH), &sh.sfRight, &greenBrush);
            }

            Gdiplus::Pen dp(PC_DIVIDER, S(1.0f));
            g.DrawLine(&dp, x + S(14), panesTop + hdrH, x + paneW - S(14), panesTop + hdrH);

            const float listTop = panesTop + hdrH + S(8);
            const float listH   = panesH - hdrH - S(16);
            const float rowH    = listH / static_cast<float>(PC_VISIBLE_ROWS);

            if (pane.entries.empty()) {
                std::wstring em = pane.errorMsg.empty() ? L"空文件夹" : pane.errorMsg;
                g.DrawString(em.c_str(), -1, &fItem,
                             Gdiplus::RectF(x, listTop + listH * 0.38f, paneW, S(34)), &sh.sfCenter, &mutedBrush);
            } else {
                const int   n       = static_cast<int>(pane.entries.size());
                const float scrollF = m_scrollSpring[p].value;
                const float slideX  = S(m_paneSlide[p].value);
                const float rx      = x + S(8);
                const float rw      = paneW - S(22);
                const float rh      = rowH - S(4);

                Gdiplus::GraphicsState clipState = g.Save();
                g.SetClip(Gdiplus::RectF(x + S(4), listTop - S(2), paneW - S(16), listH + S(4)));
                if (std::fabs(slideX) > 0.1f) {
                    g.TranslateTransform(slideX, 0.0f);
                }

                // Smooth gliding Xbox-green row selection highlight behind rows
                if (focus > 0.02f) {
                    const float pillY = listTop + (m_selSpring[p].value - scrollF) * rowH;
                    if (pillY + rh >= listTop - S(6) && pillY <= listTop + listH + S(6)) {
                        BYTE fillA = static_cast<BYTE>(255.0f * focus);
                        BYTE edgeA = static_cast<BYTE>(255.0f * focus);
                        Gdiplus::SolidBrush sb(Gdiplus::Color(fillA, 26, 46, 33));
                        PcFillRoundRect(g, sb, rx, pillY, rw, rh, S(11));
                        Gdiplus::Pen sp(Gdiplus::Color(edgeA, 34, 197, 94), S(1.55f));
                        PcDrawRoundRect(g, sp, rx, pillY, rw, rh, S(11));
                    }
                }

                const int firstIdx = std::max(0, static_cast<int>(std::floor(scrollF)) - 1);
                const int lastIdx  = std::min(n - 1, static_cast<int>(std::ceil(scrollF)) + PC_VISIBLE_ROWS);

                for (int idx = firstIdx; idx <= lastIdx; ++idx) {
                    const Entry& e  = pane.entries[idx];
                    const float ry  = listTop + (static_cast<float>(idx) - scrollF) * rowH;

                    if (ry + rh > listTop && ry < listTop + listH) {
                        m_rowHits.push_back({
                            { static_cast<LONG>(rx), static_cast<LONG>(std::max(listTop, ry)),
                              static_cast<LONG>(rx + rw), static_cast<LONG>(std::min(listTop + listH, ry + rh)) },
                            p, idx
                        });
                    }

                    const bool sel    = (active && idx == pane.selected);
                    const bool hov    = (!m_menuOpen && m_hover.kind == 1 && m_hover.pane == p && m_hover.idx == idx);
                    const bool marked = (pane.marked.find(e.fullPath) != pane.marked.end());

                    if (hov && !sel) {
                        Gdiplus::SolidBrush hb(PC_ROW_HOV);
                        PcFillRoundRect(g, hb, rx, ry, rw, rh, S(11));
                    }

                    if (marked) {
                        Gdiplus::SolidBrush mb(PC_GREEN);
                        PcFillRoundRect(g, mb, rx + S(4), ry + S(8), S(3.5f), rh - S(16), S(2));
                    }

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

                    const float metaW = e.meta.empty() ? 0.0f : S(82);
                    const float tx    = rx + S(44);
                    const float tw    = rw - S(52) - metaW;

                    if (e.kind == EntryKind::Drive && e.usedFraction >= 0.0f) {
                        // Drive label slightly raised + razor-thin Apple-style storage bar beneath
                        g.DrawString(e.name.c_str(), -1, sel ? &fItemBold : &fItem,
                                     Gdiplus::RectF(tx, ry + S(2), tw, rh - S(12)), &sh.sfLeft,
                                     (sel || marked) ? &priBrush : &secBrush);
                        const float barY = ry + rh - S(8);
                        const float barH = S(3.0f);
                        const float barW = std::min(tw, S(180));
                        Gdiplus::SolidBrush trB(Gdiplus::Color(255, 44, 48, 56));
                        PcFillRoundRect(g, trB, tx, barY, barW, barH, barH * 0.5f);
                        const float uf = std::max(0.02f, std::min(1.0f, e.usedFraction));
                        Gdiplus::Color fillC = (uf >= 0.90f) ? Gdiplus::Color(255, 224, 76, 76) : PC_GREEN;
                        Gdiplus::SolidBrush flB(fillC);
                        PcFillRoundRect(g, flB, tx, barY, std::max(barH, barW * uf), barH, barH * 0.5f);
                    } else {
                        g.DrawString(e.name.c_str(), -1, sel ? &fItemBold : &fItem,
                                     Gdiplus::RectF(tx, ry, tw, rh), &sh.sfLeft,
                                     (sel || marked) ? &priBrush : &secBrush);
                    }

                    if (!e.meta.empty()) {
                        g.DrawString(e.meta.c_str(), -1, &fMeta,
                                     Gdiplus::RectF(rx + rw - metaW - S(8), ry, metaW, rh),
                                     &sh.sfRight, &mutedBrush);
                    }
                }

                g.Restore(clipState);

                if (n > PC_VISIBLE_ROWS) {
                    const float sbx = x + paneW - S(9);
                    const float sbw = S(3.5f);
                    Gdiplus::SolidBrush track(PC_DIVIDER);
                    PcFillRoundRect(g, track, sbx, listTop, sbw, listH, sbw * 0.5f);
                    float ratio = static_cast<float>(PC_VISIBLE_ROWS) / static_cast<float>(n);
                    float th    = std::max(S(26), listH * ratio);
                    float frac  = std::max(0.0f, std::min(1.0f, scrollF / static_cast<float>(n - PC_VISIBLE_ROWS)));
                    Gdiplus::SolidBrush thumb(PcLerpColor(PC_TEXT_MUTED, PC_GREEN, focus));
                    PcFillRoundRect(g, thumb, sbx, listTop + (listH - th) * frac, sbw, th, sbw * 0.5f);
                }
            }
        }

        const float mp = std::max(0.0f, std::min(1.2f, m_menuSpring.value));
        if (mp > 0.015f) {
            const float mpClamped = std::min(1.0f, mp);
            Gdiplus::SolidBrush dim(Gdiplus::Color(static_cast<BYTE>(155.0f * mpClamped), 8, 9, 11));
            PcFillRoundRect(g, dim, px, py, pw, ph, pr);

            const float mw   = S(320);
            const float rowH = S(46);
            const float mh   = S(58) + rowH * static_cast<float>(PA_COUNT) + S(14);
            const float mx   = px + (pw - mw) * 0.5f;
            const float my   = py + (ph - mh) * 0.5f;

            Gdiplus::GraphicsState ms = g.Save();
            const float mScale = 0.88f + 0.12f * mp;
            const float mcx    = mx + mw * 0.5f;
            const float mcy    = my + mh * 0.5f;
            g.TranslateTransform(mcx, mcy);
            g.ScaleTransform(mScale, mScale);
            g.TranslateTransform(-mcx, -mcy);

            Gdiplus::LinearGradientBrush mbg(
                Gdiplus::PointF(mx, my), Gdiplus::PointF(mx, my + mh), PC_BG_TOP, PC_BG_BOT);
            PcFillRoundRect(g, mbg, mx, my, mw, mh, S(20));
            Gdiplus::Pen mbdr(PC_GREEN, S(1.4f));
            PcDrawRoundRect(g, mbdr, mx, my, mw, mh, S(20));

            g.DrawString(L"操作", -1, &fTitle,
                         Gdiplus::RectF(mx + S(20), my + S(12), mw - S(40), S(34)), &sh.sfLeft, &priBrush);

            const wchar_t* menuLabels[PA_COUNT] = {
                L"复制到另一侧",
                L"移动到另一侧",
                L"删除到回收站",
                L"新建文件夹",
                L"此电脑",
                L"刷新",
                L"关闭"
            };

            {
                const float rx = mx + S(12);
                const float rw = mw - S(24);
                const float rh = rowH - S(6);
                const float ry = my + S(54) + m_menuSelSpring.value * rowH;
                Gdiplus::SolidBrush sb(PC_GREEN_XBOX);
                PcFillRoundRect(g, sb, rx, ry, rw, rh, S(11));
            }

            for (int i = 0; i < PA_COUNT; ++i) {
                const float ry = my + S(54) + i * rowH;
                const float rx = mx + S(12);
                const float rw = mw - S(24);
                const float rh = rowH - S(6);
                m_menuRects[i] = { static_cast<LONG>(rx), static_cast<LONG>(ry),
                                   static_cast<LONG>(rx + rw), static_cast<LONG>(ry + rh) };
                const bool sel = (i == m_menuSel);
                g.DrawString(menuLabels[i], -1, &fMenu,
                             Gdiplus::RectF(rx + S(14), ry, rw - S(28), rh), &sh.sfLeft,
                             sel ? &priBrush : &secBrush);
            }

            g.Restore(ms);
        }
    }

    POINT ptSrc{0, 0};
    SIZE  szWnd{W, H};
    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.BlendFlags          = 0;
    bf.SourceConstantAlpha = static_cast<BYTE>(alpha * 255.0f);
    bf.AlphaFormat         = AC_SRC_ALPHA;

    UpdateLayeredWindow(m_hwnd, hScreen, nullptr, &szWnd, m_memDC, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, hScreen);
}

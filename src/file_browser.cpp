#include "file_browser.h"

#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>

namespace {

constexpr wchar_t FB_WND_CLASS[] = L"XboxShareCap_GamepadFileBrowserWnd";
constexpr float   FB_PAD         = 22.0f;
constexpr float   FB_PANEL_W     = 920.0f;
constexpr float   FB_PANEL_H     = 620.0f;
constexpr float   FB_LOGICAL_W   = FB_PANEL_W + FB_PAD * 2.0f;
constexpr float   FB_LOGICAL_H   = FB_PANEL_H + FB_PAD * 2.0f;
constexpr int     FB_COLS        = 2;
constexpr int     FB_VISIBLE_ROWS = 5;

// Palette (Deep Obsidian Glass + Xbox Emerald)
const Gdiplus::Color FB_BG           (246,  13,  17,  23);
const Gdiplus::Color FB_BORDER       (220,  48,  58,  74);
const Gdiplus::Color FB_CARD_BG      (228,  23,  29,  39);
const Gdiplus::Color FB_CARD_SEL     (248,  28,  43,  42);
const Gdiplus::Color FB_CARD_HOV     (238,  30,  38,  50);
const Gdiplus::Color FB_PILL_BG      (210,  20,  26,  35);

const Gdiplus::Color FB_TEXT_PRI     (255, 246, 249, 253);
const Gdiplus::Color FB_TEXT_SEC     (255, 152, 166, 186);
const Gdiplus::Color FB_TEXT_MUTED   (255, 108, 123, 146);

const Gdiplus::Color FB_GREEN        (255,  34, 197,  94);
const Gdiplus::Color FB_GREEN_DARK   (255,  22, 163,  74);
const Gdiplus::Color FB_GREEN_GLOW   ( 46,  34, 197,  94);
const Gdiplus::Color FB_GREEN_BG     ( 44,  34, 197,  94);

const Gdiplus::Color FB_AMBER        (255, 245, 158,  11);
const Gdiplus::Color FB_AMBER_BG     ( 38, 245, 158,  11);
const Gdiplus::Color FB_CYAN         (255,  56, 189, 248);
const Gdiplus::Color FB_CYAN_BG      ( 36,  56, 189, 248);
const Gdiplus::Color FB_VIOLET       (255, 168,  85, 247);
const Gdiplus::Color FB_VIOLET_BG    ( 38, 168,  85, 247);
const Gdiplus::Color FB_BLUE         (255,  59, 130, 246);
const Gdiplus::Color FB_RED          (255, 239,  68,  68);

void FbAddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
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

void FbFillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& b,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    FbAddRoundRect(p, x, y, w, h, r);
    g.FillPath(&b, &p);
}

void FbDrawRoundRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    FbAddRoundRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

UINT QueryFbMonitorDpi(HMONITOR mon) {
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

std::wstring GetKnownFolderStr(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        out = p;
        CoTaskMemFree(p);
    }
    return out;
}

std::wstring FormatBytes(uint64_t bytes) {
    wchar_t buf[64]{};
    const double b = static_cast<double>(bytes);
    if (bytes >= (1ULL << 40)) {
        swprintf(buf, std::size(buf), L"%.2f TB", b / static_cast<double>(1ULL << 40));
    } else if (bytes >= (1ULL << 30)) {
        swprintf(buf, std::size(buf), L"%.1f GB", b / static_cast<double>(1ULL << 30));
    } else if (bytes >= (1ULL << 20)) {
        swprintf(buf, std::size(buf), L"%.1f MB", b / static_cast<double>(1ULL << 20));
    } else if (bytes >= (1ULL << 10)) {
        swprintf(buf, std::size(buf), L"%.0f KB", b / static_cast<double>(1ULL << 10));
    } else {
        swprintf(buf, std::size(buf), L"%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

std::wstring LowerExt(const std::wstring& name) {
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) return L"";
    std::wstring ext = name.substr(dot + 1);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext;
}

bool IsExecutableExt(const std::wstring& ext) {
    return ext == L"exe" || ext == L"lnk" || ext == L"bat" || ext == L"cmd" || ext == L"url";
}

bool IsImageExt(const std::wstring& ext) {
    return ext == L"png" || ext == L"jpg" || ext == L"jpeg" || ext == L"bmp" || ext == L"webp" || ext == L"gif";
}

bool IsVideoExt(const std::wstring& ext) {
    return ext == L"mp4" || ext == L"mkv" || ext == L"avi" || ext == L"mov" || ext == L"webm" || ext == L"wmv";
}

std::wstring ParentDirOf(const std::wstring& path) {
    if (path.empty()) return L"";
    std::wstring p = path;
    // Strip trailing backslash except drive root like "C:\"
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
        p.pop_back();
    }
    // If drive root like "C:\", parent is "" ("此电脑")
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') {
        return L"";
    }
    size_t pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    if (pos <= 2 && p.size() >= 2 && p[1] == L':') {
        return p.substr(0, pos + 1); // Keep "C:\"
    }
    return p.substr(0, pos);
}

std::wstring LeafNameOf(const std::wstring& path) {
    if (path.empty()) return L"";
    std::wstring p = path;
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
        p.pop_back();
    }
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') {
        return p;
    }
    size_t pos = p.find_last_of(L"\\/");
    return (pos != std::wstring::npos && pos + 1 < p.size()) ? p.substr(pos + 1) : p;
}

// Vector icons for the big couch cards
void DrawFbXboxOrb(Gdiplus::Graphics& g, float x, float y, float s) {
    const float cx = x + s * 0.5f;
    const float cy = y + s * 0.5f;
    const float r  = s * 0.5f;

    Gdiplus::GraphicsPath circle;
    circle.AddEllipse(x, y, s, s);
    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(x, y), Gdiplus::PointF(x + s, y + s),
        Gdiplus::Color(255, 44, 224, 107), Gdiplus::Color(255, 13, 108, 19));
    g.FillPath(&bg, &circle);

    g.SetClip(&circle);
    Gdiplus::SolidBrush sheen(Gdiplus::Color(46, 255, 255, 255));
    g.FillEllipse(&sheen, x + s * 0.08f, y - s * 0.08f, s * 0.62f, s * 0.44f);

    Gdiplus::GraphicsPath innerClip;
    float rim = s * 0.03f;
    innerClip.AddEllipse(x + rim, y + rim, s - rim * 2.0f, s - rim * 2.0f);
    g.SetClip(&innerClip);

    Gdiplus::Pen p(Gdiplus::Color(252, 255, 255, 255), std::max(1.8f, s * 0.145f));
    p.SetStartCap(Gdiplus::LineCapRound);
    p.SetEndCap(Gdiplus::LineCapRound);
    g.DrawBezier(&p,
                 cx - r * 0.66f, cy - r * 0.78f,
                 cx - r * 0.10f, cy - r * 0.42f,
                 cx + r * 0.36f, cy + r * 0.06f,
                 cx + r * 0.78f, cy + r * 0.72f);
    g.DrawBezier(&p,
                 cx + r * 0.66f, cy - r * 0.78f,
                 cx + r * 0.10f, cy - r * 0.42f,
                 cx - r * 0.36f, cy + r * 0.06f,
                 cx - r * 0.78f, cy + r * 0.72f);
    g.ResetClip();
}

void DrawDriveIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.7f, s * 0.075f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.88f;
    const float h = s * 0.62f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    FbDrawRoundRect(g, pen, x, y, w, h, s * 0.13f);
    g.DrawLine(&pen, x, y + h * 0.58f, x + w, y + h * 0.58f);
    Gdiplus::SolidBrush dot(col);
    float dr = s * 0.06f;
    g.FillEllipse(&dot, x + w * 0.76f - dr, y + h * 0.79f - dr, dr * 2, dr * 2);
}

void DrawFolderGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col, bool filled) {
    const float w = s * 0.88f;
    const float h = s * 0.70f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    Gdiplus::GraphicsPath p;
    p.AddLine(x, y + h * 0.22f, x, y + h * 0.90f);
    p.AddLine(x, y + h * 0.90f, x + w, y + h * 0.90f);
    p.AddLine(x + w, y + h * 0.90f, x + w, y + h * 0.22f);
    p.AddLine(x + w, y + h * 0.22f, x + w * 0.46f, y + h * 0.22f);
    p.AddLine(x + w * 0.46f, y + h * 0.22f, x + w * 0.36f, y + h * 0.05f);
    p.AddLine(x + w * 0.36f, y + h * 0.05f, x, y + h * 0.05f);
    p.CloseFigure();

    if (filled) {
        Gdiplus::SolidBrush fb(Gdiplus::Color(48, col.GetR(), col.GetG(), col.GetB()));
        g.FillPath(&fb, &p);
    }
    Gdiplus::Pen pen(col, std::max(1.7f, s * 0.075f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawPath(&pen, &p);
}

void DrawExeGameIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    // Sleek play-in-circle launch icon
    Gdiplus::Pen pen(col, std::max(1.8f, s * 0.075f));
    float r = s * 0.41f;
    g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);

    Gdiplus::SolidBrush fill(col);
    Gdiplus::PointF tri[3] = {
        { cx - s * 0.11f, cy - s * 0.17f },
        { cx - s * 0.11f, cy + s * 0.17f },
        { cx + s * 0.19f, cy             },
    };
    g.FillPolygon(&fill, tri, 3);
}

void DrawImageGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.072f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.86f;
    const float h = s * 0.68f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    FbDrawRoundRect(g, pen, x, y, w, h, s * 0.12f);
    Gdiplus::SolidBrush sun(col);
    float sr = s * 0.07f;
    g.FillEllipse(&sun, x + w * 0.28f - sr, y + h * 0.32f - sr, sr * 2, sr * 2);
    Gdiplus::PointF mtn[4] = {
        { x + w * 0.12f, y + h * 0.82f },
        { x + w * 0.42f, y + h * 0.48f },
        { x + w * 0.62f, y + h * 0.68f },
        { x + w * 0.88f, y + h * 0.42f },
    };
    g.DrawLines(&pen, mtn, 4);
}

void DrawVideoGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.072f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.88f;
    const float h = s * 0.64f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    FbDrawRoundRect(g, pen, x, y, w, h, s * 0.13f);
    Gdiplus::SolidBrush fill(col);
    Gdiplus::PointF tri[3] = {
        { cx - s * 0.09f, cy - s * 0.13f },
        { cx - s * 0.09f, cy + s * 0.13f },
        { cx + s * 0.15f, cy             },
    };
    g.FillPolygon(&fill, tri, 3);
}

void DrawDocGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.072f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.68f;
    const float h = s * 0.84f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    FbDrawRoundRect(g, pen, x, y, w, h, s * 0.10f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.36f, x + w * 0.78f, y + h * 0.36f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.56f, x + w * 0.78f, y + h * 0.56f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.76f, x + w * 0.58f, y + h * 0.76f);
}

// Draw Xbox-colored face button badge + label in bottom legend, returning total width consumed
float DrawFaceButtonHint(Gdiplus::Graphics& g,
                         const Gdiplus::Font& fBadge,
                         const Gdiplus::Font& fLabel,
                         float x, float cy, float scale,
                         const wchar_t* btnText,
                         const Gdiplus::Color& badgeCol,
                         bool widePill,
                         const wchar_t* labelText) {
    Gdiplus::StringFormat sfC;
    sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfC.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sfL;
    sfL.SetAlignment(Gdiplus::StringAlignmentNear);
    sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfL.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    const float bh = 24.0f * scale;
    const float bw = widePill ? (46.0f * scale) : bh;
    const float by = cy - bh * 0.5f;

    Gdiplus::SolidBrush bb(badgeCol);
    if (widePill) {
        FbFillRoundRect(g, bb, x, by, bw, bh, bh * 0.45f);
    } else {
        g.FillEllipse(&bb, x, by, bw, bh);
    }

    Gdiplus::SolidBrush bTxt(Gdiplus::Color(255, 255, 255, 255));
    g.DrawString(btnText, -1, &fBadge, Gdiplus::RectF(x, by, bw, bh), &sfC, &bTxt);

    const float lx = x + bw + 8.0f * scale;
    Gdiplus::RectF lb;
    g.MeasureString(labelText, -1, &fLabel, Gdiplus::PointF(0, 0), &lb);
    Gdiplus::SolidBrush lBrush(FB_TEXT_SEC);
    g.DrawString(labelText, -1, &fLabel, Gdiplus::RectF(lx, by, lb.Width + 6.0f * scale, bh), &sfL, &lBrush);

    return bw + 8.0f * scale + lb.Width + 22.0f * scale;
}

} // namespace

FileBrowserWindow::~FileBrowserWindow() {
    Destroy();
}

bool FileBrowserWindow::Create(HINSTANCE hInst, FileBrowserCallbacks cb) {
    m_cb = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = FB_WND_CLASS;
    RegisterClassExW(&wc);

    // Activate cleanly when shown so keyboard/mouse wheel work and underlying games pause stray input
    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        FB_WND_CLASS,
        L"XboxShareCap File Browser",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);
    return m_hwnd != nullptr;
}

void FileBrowserWindow::Destroy() {
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_BROWSER_ANIM);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_visible = false;
}

void FileBrowserWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi = QueryFbMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) {
        area = mi.rcMonitor;
    }

    const float monW = static_cast<float>(area.right - area.left);
    const float monH = static_cast<float>(area.bottom - area.top);
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;

    // Fit comfortably within 92% of monitor bounds while keeping large couch-friendly sizing
    float maxScaleW = (monW * 0.94f) / FB_LOGICAL_W;
    float maxScaleH = (monH * 0.92f) / FB_LOGICAL_H;
    m_scale = std::min(dpiScale, std::min(maxScaleW, maxScaleH));
    if (m_scale < 0.65f) m_scale = 0.65f;

    const int w = Si(FB_LOGICAL_W);
    const int h = Si(FB_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + ((area.bottom - area.top) - h) / 2;

    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void FileBrowserWindow::Show(const std::wstring& capturesDir) {
    if (!m_hwnd) return;
    m_capturesDir = capturesDir;
    PositionOnActiveMonitor();

    // Refresh current view (if first open or invalid, load "此电脑")
    if (m_currentPath.empty()) {
        LoadRoot();
    } else {
        DWORD attr = GetFileAttributesW(m_currentPath.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            m_history.clear();
            LoadRoot();
        } else {
            LoadDirectory(m_currentPath);
        }
    }

    m_visible   = true;
    m_hoverIdx  = -1;
    m_fadeAlpha = 0.18f;

    RenderLayered();
    ShowWindow(m_hwnd, SW_SHOW);
    SetForegroundWindow(m_hwnd);
    SetFocus(m_hwnd);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetTimer(m_hwnd, TIMER_BROWSER_ANIM, 16, nullptr);
}

void FileBrowserWindow::Hide() {
    if (!m_hwnd || !m_visible) return;
    m_visible = false;
    KillTimer(m_hwnd, TIMER_BROWSER_ANIM);
    ShowWindow(m_hwnd, SW_HIDE);
    if (m_cb.onClosed) m_cb.onClosed();
}

void FileBrowserWindow::LoadRoot() {
    m_currentPath.clear();
    m_errorMsg.clear();
    m_items.clear();
    m_selected  = 0;
    m_scrollRow = 0;

    // 1. Couch Quick Access shortcuts (Desktop for game .lnk, Captures, Downloads)
    auto addQuick = [&](const std::wstring& label, const std::wstring& path, const std::wstring& sub) {
        if (path.empty()) return;
        DWORD attr = GetFileAttributesW(path.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            Entry e{};
            e.kind     = EntryKind::QuickFolder;
            e.name     = label;
            e.fullPath = path;
            e.subtitle = sub;
            m_items.push_back(std::move(e));
        }
    };

    addQuick(L"桌面",       GetKnownFolderStr(FOLDERID_Desktop),   L"快捷方式与桌面游戏");
    addQuick(L"截图与录屏", m_capturesDir,                         L"已保存的 PNG 与 MP4");
    addQuick(L"下载",       GetKnownFolderStr(FOLDERID_Downloads), L"下载文件夹");

    // 2. Logical Drives (C:\, D:\, E:\, ...)
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
        UINT dtype = GetDriveTypeW(root);
        if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE && dtype != DRIVE_REMOTE) {
            continue;
        }

        wchar_t volName[128]{};
        GetVolumeInformationW(root, volName, static_cast<DWORD>(std::size(volName)),
                              nullptr, nullptr, nullptr, nullptr, 0);

        ULARGE_INTEGER freeAvail{}, totalBytes{}, totalFree{};
        bool hasSpace = (GetDiskFreeSpaceExW(root, &freeAvail, &totalBytes, &totalFree) != FALSE);

        Entry e{};
        e.kind     = EntryKind::Drive;
        e.fullPath = root;
        if (volName[0] != L'\0') {
            e.name = std::wstring(volName) + L" (" + root[0] + L":)";
        } else {
            e.name = (dtype == DRIVE_REMOVABLE ? L"可移动磁盘 (" : L"本地磁盘 (") + std::wstring(1, root[0]) + L":)";
        }
        if (hasSpace && totalBytes.QuadPart > 0) {
            e.freeBytes  = freeAvail.QuadPart;
            e.totalBytes = totalBytes.QuadPart;
            e.usedRatio  = static_cast<float>(totalBytes.QuadPart - freeAvail.QuadPart)
                         / static_cast<float>(totalBytes.QuadPart);
            e.subtitle   = L"可用 " + FormatBytes(e.freeBytes) + L" / 共 " + FormatBytes(e.totalBytes);
        } else {
            e.subtitle   = L"点击浏览此磁盘";
        }
        m_items.push_back(std::move(e));
    }
}

void FileBrowserWindow::LoadDirectory(const std::wstring& dirPath, const std::wstring& selectName) {
    m_currentPath = dirPath;
    m_errorMsg.clear();
    m_items.clear();
    m_selected  = 0;
    m_scrollRow = 0;

    std::wstring search = dirPath;
    if (!search.empty() && search.back() != L'\\' && search.back() != L'/') {
        search += L'\\';
    }
    std::wstring basePrefix = search;
    search += L'*';

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileExW(search.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (hFind == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            m_errorMsg = L"无法访问此文件夹（权限不足）";
        } else {
            m_errorMsg = L"此文件夹为空或无法读取";
        }
        return;
    }

    do {
        const wchar_t* fn = fd.cFileName;
        if (wcscmp(fn, L".") == 0 || wcscmp(fn, L"..") == 0) continue;

        // Skip noisy OS hidden+system entries ($RECYCLE.BIN, System Volume Information, pagefile.sys, etc.)
        const bool isHiddenSys = ((fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) &&
                                  (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM));
        if (isHiddenSys) continue;

        Entry e{};
        e.name     = fn;
        e.fullPath = basePrefix + fn;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            e.kind     = EntryKind::Folder;
            e.subtitle = L"文件夹";
        } else {
            e.sizeBytes = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            std::wstring ext = LowerExt(e.name);
            if (IsExecutableExt(ext)) {
                e.kind = EntryKind::Executable;
                if (ext == L"lnk" || ext == L"url") {
                    e.subtitle = L"快捷方式 · 按 A 启动";
                } else {
                    e.subtitle = L"游戏 / 程序 · " + FormatBytes(e.sizeBytes);
                }
            } else if (IsImageExt(ext)) {
                e.kind     = EntryKind::Image;
                e.subtitle = L"图片 · " + FormatBytes(e.sizeBytes);
            } else if (IsVideoExt(ext)) {
                e.kind     = EntryKind::Video;
                e.subtitle = L"视频 · " + FormatBytes(e.sizeBytes);
            } else {
                e.kind     = EntryKind::File;
                e.subtitle = ext.empty() ? FormatBytes(e.sizeBytes)
                                         : (ext + L" · " + FormatBytes(e.sizeBytes));
            }
        }
        m_items.push_back(std::move(e));
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    // Sort: Folders first -> Launchable games/exes next -> Media -> Other files (alphabetical within each)
    auto tierOf = [](EntryKind k) -> int {
        switch (k) {
            case EntryKind::Folder:     return 0;
            case EntryKind::Executable: return 1;
            case EntryKind::Video:      return 2;
            case EntryKind::Image:      return 3;
            default:                    return 4;
        }
    };
    std::sort(m_items.begin(), m_items.end(), [&](const Entry& a, const Entry& b) {
        int ta = tierOf(a.kind);
        int tb = tierOf(b.kind);
        if (ta != tb) return ta < tb;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });

    if (!selectName.empty()) {
        for (int i = 0; i < static_cast<int>(m_items.size()); ++i) {
            if (_wcsicmp(m_items[i].name.c_str(), selectName.c_str()) == 0 ||
                _wcsicmp(m_items[i].fullPath.c_str(), selectName.c_str()) == 0) {
                m_selected = i;
                EnsureSelectionVisible();
                break;
            }
        }
    }
}

void FileBrowserWindow::EnsureSelectionVisible() {
    if (m_items.empty()) {
        m_selected  = 0;
        m_scrollRow = 0;
        return;
    }
    const int count = static_cast<int>(m_items.size());
    m_selected = std::max(0, std::min(count - 1, m_selected));
    const int selRow = m_selected / FB_COLS;
    const int totalRows = (count + FB_COLS - 1) / FB_COLS;
    const int maxScroll = std::max(0, totalRows - FB_VISIBLE_ROWS);

    if (selRow < m_scrollRow) {
        m_scrollRow = selRow;
    } else if (selRow >= m_scrollRow + FB_VISIBLE_ROWS) {
        m_scrollRow = selRow - FB_VISIBLE_ROWS + 1;
    }
    m_scrollRow = std::max(0, std::min(maxScroll, m_scrollRow));
}

void FileBrowserWindow::MoveGrid(int dCol, int dRow) {
    if (m_items.empty()) return;
    const int count = static_cast<int>(m_items.size());
    int cur = m_selected;

    if (dCol != 0) {
        int next = cur + dCol;
        if (next >= 0 && next < count) {
            m_selected = next;
        }
    }
    if (dRow != 0) {
        int next = cur + dRow * FB_COLS;
        if (next >= 0 && next < count) {
            m_selected = next;
        } else if (dRow > 0 && (cur / FB_COLS) < ((count - 1) / FB_COLS)) {
            // Last row has only 1 item -> snap cleanly to it
            m_selected = count - 1;
        }
    }
    EnsureSelectionVisible();
    RenderLayered();
}

void FileBrowserWindow::PageJump(int dRows) {
    if (m_items.empty()) return;
    const int count = static_cast<int>(m_items.size());
    int next = m_selected + dRows * FB_COLS;
    m_selected = std::max(0, std::min(count - 1, next));
    EnsureSelectionVisible();
    RenderLayered();
}

void FileBrowserWindow::OpenSelected() {
    if (m_items.empty() || m_selected < 0 || m_selected >= static_cast<int>(m_items.size())) return;
    const Entry item = m_items[m_selected];

    if (item.kind == EntryKind::Drive ||
        item.kind == EntryKind::QuickFolder ||
        item.kind == EntryKind::Folder) {
        m_history.push_back({ m_currentPath, m_selected, m_scrollRow });
        LoadDirectory(item.fullPath);
        RenderLayered();
        return;
    }

    // Launch game .exe / shortcut / file with its own parent folder as working directory!
    const bool isExe = (item.kind == EntryKind::Executable);
    std::wstring workDir = ParentDirOf(item.fullPath);
    HINSTANCE res = ShellExecuteW(
        nullptr, L"open",
        item.fullPath.c_str(),
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        SW_SHOWNORMAL);
    const bool ok = (reinterpret_cast<INT_PTR>(res) > 32);

    Hide();
    if (m_cb.onLaunched) {
        m_cb.onLaunched(item.name, item.fullPath, isExe, ok);
    }
}

void FileBrowserWindow::GoUpOneLevel() {
    if (m_currentPath.empty()) return; // Already at "此电脑"
    std::wstring prevLeaf = LeafNameOf(m_currentPath);
    std::wstring parent   = ParentDirOf(m_currentPath);

    // Clear history entries if user jumps manually upward to keep back-navigation predictable
    if (!m_history.empty() && _wcsicmp(m_history.back().path.c_str(), parent.c_str()) == 0) {
        HistoryState h = m_history.back();
        m_history.pop_back();
        if (h.path.empty()) LoadRoot();
        else LoadDirectory(h.path);
        m_selected  = h.selected;
        m_scrollRow = h.scrollRow;
        EnsureSelectionVisible();
    } else if (parent.empty()) {
        LoadRoot();
        // Try to re-highlight the drive we came up from
        for (int i = 0; i < static_cast<int>(m_items.size()); ++i) {
            if (_wcsicmp(m_items[i].fullPath.c_str(), m_currentPath.c_str()) == 0) {
                m_selected = i;
                break;
            }
        }
        EnsureSelectionVisible();
    } else {
        LoadDirectory(parent, prevLeaf);
    }
    RenderLayered();
}

void FileBrowserWindow::GoBack() {
    if (!m_history.empty()) {
        HistoryState h = m_history.back();
        m_history.pop_back();
        if (h.path.empty()) LoadRoot();
        else LoadDirectory(h.path);
        m_selected  = h.selected;
        m_scrollRow = h.scrollRow;
        EnsureSelectionVisible();
        RenderLayered();
        return;
    }
    if (!m_currentPath.empty()) {
        GoUpOneLevel();
        return;
    }
    Hide();
}

void FileBrowserWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible) return;
    switch (key) {
        case OVNAV_LEFT:  MoveGrid(-1, 0); break;
        case OVNAV_RIGHT: MoveGrid(+1, 0); break;
        case OVNAV_UP:    MoveGrid(0, -1); break;
        case OVNAV_DOWN:  MoveGrid(0, +1); break;
        case OVNAV_LB:    PageJump(-FB_VISIBLE_ROWS); break;
        case OVNAV_RB:    PageJump(+FB_VISIBLE_ROWS); break;
        case OVNAV_A:     OpenSelected(); break;
        case OVNAV_B:     GoBack(); break;
        case OVNAV_X:     GoUpOneLevel(); break;
        case OVNAV_Y:
            if (!m_currentPath.empty()) {
                m_history.clear();
                LoadRoot();
                RenderLayered();
            }
            break;
        default: break;
    }
}

int FileBrowserWindow::HitTestItem(int x, int y) const {
    POINT pt{x, y};
    for (size_t i = 0; i < m_itemRects.size(); ++i) {
        if (PtInRect(&m_itemRects[i], pt)) {
            return m_itemSlotIds[i];
        }
    }
    return -1;
}

LRESULT CALLBACK FileBrowserWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FileBrowserWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<FileBrowserWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<FileBrowserWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FileBrowserWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_KEYDOWN:
            switch (wParam) {
                case VK_LEFT:   MoveGrid(-1, 0); return 0;
                case VK_RIGHT:  MoveGrid(+1, 0); return 0;
                case VK_UP:     MoveGrid(0, -1); return 0;
                case VK_DOWN:   MoveGrid(0, +1); return 0;
                case VK_PRIOR:  PageJump(-FB_VISIBLE_ROWS); return 0;
                case VK_NEXT:   PageJump(+FB_VISIBLE_ROWS); return 0;
                case VK_RETURN: OpenSelected(); return 0;
                case VK_BACK:   GoUpOneLevel(); return 0;
                case VK_ESCAPE: GoBack(); return 0;
                case VK_HOME:
                    if (!m_currentPath.empty()) {
                        m_history.clear();
                        LoadRoot();
                        RenderLayered();
                    }
                    return 0;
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
            int idx = HitTestItem(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (idx != m_hoverIdx) {
                m_hoverIdx = idx;
                if (idx >= 0) m_selected = idx;
                RenderLayered();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hoverIdx != -1) {
                m_hoverIdx = -1;
                RenderLayered();
            }
            return 0;

        case WM_LBUTTONUP: {
            int idx = HitTestItem(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (idx >= 0) {
                m_selected = idx;
                OpenSelected();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            GoBack();
            return 0;

        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int totalRows = (static_cast<int>(m_items.size()) + FB_COLS - 1) / FB_COLS;
            const int maxScroll = std::max(0, totalRows - FB_VISIBLE_ROWS);
            int nextScroll = m_scrollRow + (delta > 0 ? -1 : 1);
            nextScroll = std::max(0, std::min(maxScroll, nextScroll));
            if (nextScroll != m_scrollRow) {
                m_scrollRow = nextScroll;
                RenderLayered();
            }
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(m_hwnd, &pt);
                SetCursor(LoadCursorW(nullptr, HitTestItem(pt.x, pt.y) >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_TIMER:
            if (wParam == TIMER_BROWSER_ANIM) {
                m_fadeAlpha += 0.16f;
                if (m_fadeAlpha >= 1.0f) {
                    m_fadeAlpha = 1.0f;
                    KillTimer(m_hwnd, TIMER_BROWSER_ANIM);
                }
                if (m_visible) RenderLayered();
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void FileBrowserWindow::RenderLayered() {
    if (!m_hwnd) return;

    const int W = Si(FB_LOGICAL_W);
    const int H = Si(FB_LOGICAL_H);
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

    m_itemRects.clear();
    m_itemSlotIds.clear();

    {
        Gdiplus::Graphics g(memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float px = S(FB_PAD);
        const float py = S(FB_PAD);
        const float pw = S(FB_PANEL_W);
        const float ph = S(FB_PANEL_H);
        const float pr = S(24);

        // Ambient multi-layer drop shadow
        for (int i = 5; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 3.4f);
            float yOff   = S(static_cast<float>(i) * 1.6f);
            BYTE  alpha  = static_cast<BYTE>(12 + (6 - i) * 6);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            FbFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.25f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.35f);
        }

        // Main obsidian panel
        Gdiplus::SolidBrush panelBrush(FB_BG);
        FbFillRoundRect(g, panelBrush, px, py, pw, ph, pr);

        // Subtle emerald top-left ambient glow
        {
            Gdiplus::GraphicsPath clip;
            FbAddRoundRect(clip, px, py, pw, ph, pr);
            g.SetClip(&clip);

            Gdiplus::GraphicsPath glow;
            glow.AddEllipse(px - S(80), py - S(110), S(480), S(280));
            Gdiplus::PathGradientBrush pgb(&glow);
            pgb.SetCenterColor(FB_GREEN_GLOW);
            Gdiplus::Color edge[1] = { Gdiplus::Color(0, 13, 17, 23) };
            INT cnt = 1;
            pgb.SetSurroundColors(edge, &cnt);
            g.FillPath(&pgb, &glow);
            g.ResetClip();
        }

        // Crisp 1.2px outer glass border
        Gdiplus::Pen borderPen(FB_BORDER, S(1.2f));
        FbDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        // Couch-sized Big Typography
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle   (&ff, S(20.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fPath    (&ff, S(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fClock   (&ff, S(20.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fCount   (&ff, S(12.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fItemName(&ff, S(16.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fItemSub (&ff, S(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fLaunch  (&ff, S(12.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBadge   (&ff, S(12.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fLegend  (&ff, S(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fEmpty   (&ff, S(18.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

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

        Gdiplus::SolidBrush priBrush(FB_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(FB_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(FB_TEXT_MUTED);
        Gdiplus::SolidBrush greenBrush(FB_GREEN);

        // ====================================================================
        // 1. Big Couch Header (y = py .. py + 76)
        // ====================================================================
        const float padX = S(24);
        const float hdrY = py + S(16);
        DrawFbXboxOrb(g, px + padX, hdrY + S(6), S(32));

        g.DrawString(L"手柄文件管理器", -1, &fTitle,
                     Gdiplus::RectF(px + padX + S(44), hdrY - S(2), S(240), S(28)), &sfLeft, &priBrush);

        // Path breadcrumb bar
        std::wstring pathText = m_currentPath.empty() ? L"此电脑 · 快捷入口与磁盘" : m_currentPath;
        g.DrawString(pathText.c_str(), -1, &fPath,
                     Gdiplus::RectF(px + padX + S(44), hdrY + S(26), pw - S(260), S(20)), &sfPath, &secBrush);

        // Live clock + item position on top-right
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t timeStr[16]{};
        swprintf(timeStr, std::size(timeStr), L"%02u:%02u", st.wHour, st.wMinute);
        g.DrawString(timeStr, -1, &fClock,
                     Gdiplus::RectF(px + pw - padX - S(150), hdrY - S(2), S(150), S(26)), &sfRight, &priBrush);

        wchar_t cntStr[48]{};
        if (m_items.empty()) {
            wcscpy(cntStr, L"0 项");
        } else {
            swprintf(cntStr, std::size(cntStr), L"第 %d / %d 项", m_selected + 1, static_cast<int>(m_items.size()));
        }
        g.DrawString(cntStr, -1, &fCount,
                     Gdiplus::RectF(px + pw - padX - S(150), hdrY + S(26), S(150), S(20)), &sfRight, &mutedBrush);

        // Divider under header
        Gdiplus::Pen divPen(Gdiplus::Color(115, 52, 63, 82), S(1.0f));
        const float gridTopY = py + S(78);
        g.DrawLine(&divPen, px + padX, gridTopY - S(6), px + pw - padX, gridTopY - S(6));

        // ====================================================================
        // 2. 2-Column Big Card Grid (5 visible rows, big icons & big text)
        // ====================================================================
        const float footerH  = S(54);
        const float gridH    = ph - S(78) - footerH - S(8);
        const float gapX     = S(14);
        const float gapY     = S(10);
        const float sbSpace  = S(12);
        const float gridX    = px + padX;
        const float gridW    = pw - padX * 2.0f - sbSpace;
        const float cardW    = (gridW - gapX * (FB_COLS - 1)) / static_cast<float>(FB_COLS);
        const float cardH    = (gridH - gapY * (FB_VISIBLE_ROWS - 1)) / static_cast<float>(FB_VISIBLE_ROWS);
        const float cardR    = S(16);

        if (m_items.empty()) {
            std::wstring msg = m_errorMsg.empty() ? L"此文件夹为空" : m_errorMsg;
            g.DrawString(msg.c_str(), -1, &fEmpty,
                         Gdiplus::RectF(gridX, gridTopY + gridH * 0.36f, gridW, S(34)), &sfCenter, &secBrush);
            g.DrawString(L"按 B 返回 · 按 X 回到上一级 · 按 Y 回到此电脑", -1, &fPath,
                         Gdiplus::RectF(gridX, gridTopY + gridH * 0.36f + S(38), gridW, S(26)), &sfCenter, &mutedBrush);
        } else {
            const int totalItems = static_cast<int>(m_items.size());
            const int startIdx   = m_scrollRow * FB_COLS;
            const int maxVisible = FB_VISIBLE_ROWS * FB_COLS;

            for (int slot = 0; slot < maxVisible; ++slot) {
                const int idx = startIdx + slot;
                if (idx >= totalItems) break;

                const int r = slot / FB_COLS;
                const int c = slot % FB_COLS;
                const float cx = gridX + c * (cardW + gapX);
                const float cy = gridTopY + r * (cardH + gapY);

                m_itemRects.push_back({
                    static_cast<LONG>(cx),
                    static_cast<LONG>(cy),
                    static_cast<LONG>(cx + cardW),
                    static_cast<LONG>(cy + cardH)
                });
                m_itemSlotIds.push_back(idx);

                const Entry& item = m_items[idx];
                const bool sel    = (idx == m_selected);
                const bool hov    = (idx == m_hoverIdx);

                // Card surface
                Gdiplus::Color fillCol = sel ? FB_CARD_SEL : (hov ? FB_CARD_HOV : FB_CARD_BG);
                Gdiplus::SolidBrush cb(fillCol);
                FbFillRoundRect(g, cb, cx, cy, cardW, cardH, cardR);

                // Luminous emerald focus ring for unmistakable couch visibility
                if (sel) {
                    Gdiplus::Pen glowPen(Gdiplus::Color(85, 34, 197, 94), S(4.2f));
                    FbDrawRoundRect(g, glowPen, cx - S(1), cy - S(1), cardW + S(2), cardH + S(2), cardR + S(1));
                    Gdiplus::Pen selPen(FB_GREEN, S(2.2f));
                    FbDrawRoundRect(g, selPen, cx, cy, cardW, cardH, cardR);
                } else {
                    Gdiplus::Pen normPen(Gdiplus::Color(110, 48, 58, 74), S(1.0f));
                    FbDrawRoundRect(g, normPen, cx, cy, cardW, cardH, cardR);
                }

                // Big left icon tile (52 x 52)
                const float iconBox = S(52);
                const float ix      = cx + S(14);
                const float iy      = cy + (cardH - iconBox) * 0.5f;

                Gdiplus::Color iconBg = FB_PILL_BG;
                Gdiplus::Color iconFg = FB_TEXT_SEC;
                switch (item.kind) {
                    case EntryKind::QuickFolder: iconBg = FB_GREEN_BG;  iconFg = FB_GREEN;  break;
                    case EntryKind::Drive:       iconBg = FB_CYAN_BG;   iconFg = FB_CYAN;   break;
                    case EntryKind::Folder:      iconBg = FB_AMBER_BG;  iconFg = FB_AMBER;  break;
                    case EntryKind::Executable:  iconBg = FB_GREEN_BG;  iconFg = FB_GREEN;  break;
                    case EntryKind::Image:       iconBg = FB_CYAN_BG;   iconFg = FB_CYAN;   break;
                    case EntryKind::Video:       iconBg = FB_VIOLET_BG; iconFg = FB_VIOLET; break;
                    case EntryKind::File:        iconBg = FB_PILL_BG;   iconFg = FB_TEXT_SEC; break;
                }
                Gdiplus::SolidBrush ib(iconBg);
                FbFillRoundRect(g, ib, ix, iy, iconBox, iconBox, S(13));

                const float gcx = ix + iconBox * 0.5f;
                const float gcy = iy + iconBox * 0.5f;
                const float gs  = S(28);
                switch (item.kind) {
                    case EntryKind::Drive:       DrawDriveIcon  (g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::QuickFolder: DrawFolderGlyph(g, gcx, gcy, gs, iconFg, true); break;
                    case EntryKind::Folder:      DrawFolderGlyph(g, gcx, gcy, gs, iconFg, true); break;
                    case EntryKind::Executable:  DrawExeGameIcon(g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::Image:       DrawImageGlyph (g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::Video:       DrawVideoGlyph (g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::File:        DrawDocGlyph   (g, gcx, gcy, gs, iconFg); break;
                }

                // Right text area
                const bool showLaunchPill = (sel && item.kind == EntryKind::Executable);
                const float pillReserve   = showLaunchPill ? S(64) : S(0);
                const float tx            = ix + iconBox + S(14);
                const float tw            = cx + cardW - tx - S(14) - pillReserve;

                const float titleY = (item.usedRatio >= 0.0f) ? (cy + S(11)) : (cy + S(16));
                const float subY   = (item.usedRatio >= 0.0f) ? (cy + S(38)) : (cy + S(45));

                g.DrawString(item.name.c_str(), -1, &fItemName,
                             Gdiplus::RectF(tx, titleY, tw, S(24)), &sfLeft, &priBrush);
                g.DrawString(item.subtitle.c_str(), -1, &fItemSub,
                             Gdiplus::RectF(tx, subY, tw, S(20)), &sfLeft,
                             (sel && item.kind == EntryKind::Executable) ? &greenBrush : &secBrush);

                // Drive storage bar
                if (item.usedRatio >= 0.0f) {
                    const float barX = tx;
                    const float barY = cy + S(63);
                    const float barW = std::max(S(60), tw);
                    const float barH = S(5.5f);
                    Gdiplus::SolidBrush track(Gdiplus::Color(150, 42, 52, 68));
                    FbFillRoundRect(g, track, barX, barY, barW, barH, barH * 0.5f);
                    float ratio = std::max(0.03f, std::min(1.0f, item.usedRatio));
                    Gdiplus::SolidBrush fill(ratio > 0.88f ? FB_RED : (sel ? FB_GREEN : FB_CYAN));
                    FbFillRoundRect(g, fill, barX, barY, barW * ratio, barH, barH * 0.5f);
                }

                // Launch pill badge on focused game .exe
                if (showLaunchPill) {
                    const float lw = S(54);
                    const float lh = S(28);
                    const float lx = cx + cardW - S(14) - lw;
                    const float ly = cy + (cardH - lh) * 0.5f;
                    Gdiplus::SolidBrush lb(FB_GREEN_DARK);
                    FbFillRoundRect(g, lb, lx, ly, lw, lh, S(9));
                    Gdiplus::SolidBrush lfg(Gdiplus::Color(255, 255, 255, 255));
                    g.DrawString(L"启动", -1, &fLaunch, Gdiplus::RectF(lx, ly, lw, lh), &sfCenter, &lfg);
                }
            }

            // Slim right-edge scrollbar when list exceeds 1 page
            const int totalRows = (totalItems + FB_COLS - 1) / FB_COLS;
            if (totalRows > FB_VISIBLE_ROWS) {
                const float sbX = px + pw - padX - S(4);
                const float sbW = S(4.5f);
                Gdiplus::SolidBrush sbTrack(Gdiplus::Color(70, 80, 95, 118));
                FbFillRoundRect(g, sbTrack, sbX, gridTopY, sbW, gridH, sbW * 0.5f);

                const float thumbRatio = static_cast<float>(FB_VISIBLE_ROWS) / static_cast<float>(totalRows);
                const float thumbH     = std::max(S(32), gridH * thumbRatio);
                const float maxScroll  = static_cast<float>(totalRows - FB_VISIBLE_ROWS);
                const float scrollFrac = (maxScroll > 0.0f) ? (static_cast<float>(m_scrollRow) / maxScroll) : 0.0f;
                const float thumbY     = gridTopY + (gridH - thumbH) * scrollFrac;

                Gdiplus::SolidBrush sbThumb(FB_GREEN);
                FbFillRoundRect(g, sbThumb, sbX, thumbY, sbW, thumbH, sbW * 0.5f);
            }
        }

        // ====================================================================
        // 3. Bottom Xbox Controller Legend Bar
        // ====================================================================
        const float footY = py + ph - footerH;
        g.DrawLine(&divPen, px + padX, footY, px + pw - padX, footY);

        const float legCy = footY + footerH * 0.5f;
        float lx = px + padX;
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"A",  FB_GREEN_DARK, false, L"打开 / 启动");
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"B",  FB_RED,        false,
                                 m_currentPath.empty() ? L"关闭" : L"返回");
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"X",  FB_BLUE,       false, L"上一级");
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"Y",  FB_AMBER,      false, L"此电脑");
        DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"LB/RB", Gdiplus::Color(255, 62, 74, 94), true, L"翻页");

        g.DrawString(L"方向键 / 左摇杆选择 · Xbox 键关闭", -1, &fCount,
                     Gdiplus::RectF(px + pw - padX - S(260), footY, S(260), footerH), &sfRight, &mutedBrush);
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

#include "overlay.h"

#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>

namespace {

constexpr wchar_t OVERLAY_WND_CLASS[] = L"XboxShareCap_UnifiedOverlayWnd";
constexpr float   OV_PAD              = 20.0f;
constexpr float   OV_PANEL_W          = 880.0f;
constexpr float   OV_PANEL_H          = 604.0f;
constexpr float   OV_LOGICAL_W        = OV_PANEL_W + OV_PAD * 2.0f;
constexpr float   OV_LOGICAL_H        = OV_PANEL_H + OV_PAD * 2.0f;
constexpr int     OV_GRID_COLS        = 2;
constexpr int     OV_GRID_ROWS        = 4;

// Palette (Deep Obsidian Glass + Xbox Emerald)
const Gdiplus::Color OV_BG             (244,  13,  17,  23);
const Gdiplus::Color OV_BORDER         (220,  48,  58,  74);
const Gdiplus::Color OV_CARD_BG        (228,  23,  29,  39);
const Gdiplus::Color OV_CARD_SEL       (248,  27,  43,  41);
const Gdiplus::Color OV_CARD_HOV       (238,  30,  38,  50);
const Gdiplus::Color OV_PILL_BG        (224,  24,  31,  42);
const Gdiplus::Color OV_PILL_SEL       (248,  33,  44,  58);
const Gdiplus::Color OV_TILE_REC_BG    ( 76, 239,  68,  68);
const Gdiplus::Color OV_TILE_KILL_BG   ( 70, 245, 158,  11);
const Gdiplus::Color OV_TILE_EXIT_BG   ( 68, 239,  68,  68);
const Gdiplus::Color OV_DANGER_SEL     (218, 220,  38,  38);
const Gdiplus::Color OV_DANGER_BG      ( 76, 239,  68,  68);

const Gdiplus::Color OV_TEXT_PRI       (255, 246, 249, 253);
const Gdiplus::Color OV_TEXT_SEC       (255, 152, 166, 186);
const Gdiplus::Color OV_TEXT_MUTED     (255, 108, 123, 146);

const Gdiplus::Color OV_GREEN          (255,  34, 197,  94);
const Gdiplus::Color OV_GREEN_DARK     (255,  22, 163,  74);
const Gdiplus::Color OV_GREEN_GLOW     ( 46,  34, 197,  94);
const Gdiplus::Color OV_GREEN_BG       ( 44,  34, 197,  94);

const Gdiplus::Color OV_AMBER          (255, 245, 158,  11);
const Gdiplus::Color OV_AMBER_DARK     (255, 217, 119,   6);
const Gdiplus::Color OV_AMBER_GLOW     ( 48, 245, 158,  11);
const Gdiplus::Color OV_AMBER_BG       ( 38, 245, 158,  11);

const Gdiplus::Color OV_CYAN           (255,  56, 189, 248);
const Gdiplus::Color OV_CYAN_BG        ( 36,  56, 189, 248);
const Gdiplus::Color OV_VIOLET         (255, 168,  85, 247);
const Gdiplus::Color OV_VIOLET_BG      ( 38, 168,  85, 247);
const Gdiplus::Color OV_BLUE           (255,  59, 130, 246);

const Gdiplus::Color OV_RED            (255, 239,  68,  68);
const Gdiplus::Color OV_RED_GLOW       ( 56, 239,  68,  68);

void OvAddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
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

void OvFillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& b,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    OvAddRoundRect(p, x, y, w, h, r);
    g.FillPath(&b, &p);
}

void OvDrawRoundRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    OvAddRoundRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

UINT QueryMonitorDpi(HMONITOR mon) {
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

const wchar_t* WeekdayNameZh(WORD wDayOfWeek) {
    static const wchar_t* kDays[7] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    return (wDayOfWeek < 7) ? kDays[wDayOfWeek] : L"";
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
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
        p.pop_back();
    }
    if (p.size() <= 3 && p.size() >= 2 && p[1] == L':') {
        return L"";
    }
    size_t pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    if (pos <= 2 && p.size() >= 2 && p[1] == L':') {
        return p.substr(0, pos + 1);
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

// ============================================================================
// Vector Icons (Header Badge + Top Quick Actions + Big File Manager Glyphs)
// ============================================================================
void DrawMiniXboxBadge(Gdiplus::Graphics& g, float x, float y, float s, bool recording) {
    const float cx = x + s * 0.5f;
    const float cy = y + s * 0.5f;
    const float r  = s * 0.5f;

    Gdiplus::GraphicsPath circle;
    circle.AddEllipse(x, y, s, s);
    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(x, y), Gdiplus::PointF(x + s, y + s),
        recording ? Gdiplus::Color(255, 248, 86, 86) : Gdiplus::Color(255, 44, 224, 107),
        recording ? Gdiplus::Color(255, 175, 24, 24) : Gdiplus::Color(255, 13, 108, 19));
    g.FillPath(&bg, &circle);

    g.SetClip(&circle);
    Gdiplus::SolidBrush sheen(Gdiplus::Color(46, 255, 255, 255));
    g.FillEllipse(&sheen, x + s * 0.08f, y - s * 0.08f, s * 0.62f, s * 0.44f);

    Gdiplus::GraphicsPath innerClip;
    float rim = s * 0.03f;
    innerClip.AddEllipse(x + rim, y + rim, s - rim * 2.0f, s - rim * 2.0f);
    g.SetClip(&innerClip);

    Gdiplus::Pen p(Gdiplus::Color(252, 255, 255, 255), std::max(1.6f, s * 0.145f));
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

void DrawAlertBadge(Gdiplus::Graphics& g, float x, float y, float s, bool dangerRed) {
    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(x, y), Gdiplus::PointF(x, y + s),
        dangerRed ? OV_RED : OV_AMBER,
        dangerRed ? Gdiplus::Color(255, 185, 28, 28) : OV_AMBER_DARK);
    OvFillRoundRect(g, bg, x, y, s, s, s * 0.32f);

    Gdiplus::Pen p(Gdiplus::Color(255, 255, 255, 255), std::max(1.8f, s * 0.105f));
    p.SetStartCap(Gdiplus::LineCapRound);
    p.SetEndCap(Gdiplus::LineCapRound);
    float cx = x + s * 0.5f;
    g.DrawLine(&p, cx, y + s * 0.24f, cx, y + s * 0.57f);
    Gdiplus::SolidBrush dot(Gdiplus::Color(255, 255, 255, 255));
    float dr = s * 0.075f;
    g.FillEllipse(&dot, cx - dr, y + s * 0.72f - dr, dr * 2, dr * 2);
}

void DrawActionCameraIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.4f, s * 0.09f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.92f;
    const float h = s * 0.64f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f + s * 0.06f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.14f);
    Gdiplus::PointF bump[4] = {
        { cx - w * 0.24f, y },
        { cx - w * 0.14f, y - h * 0.24f },
        { cx + w * 0.14f, y - h * 0.24f },
        { cx + w * 0.24f, y }
    };
    g.DrawLines(&pen, bump, 4);
    float lr = h * 0.25f;
    g.DrawEllipse(&pen, cx - lr, y + h * 0.5f - lr, lr * 2, lr * 2);
}

void DrawActionRecordIcon(Gdiplus::Graphics& g, float cx, float cy, float s, bool recording, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.4f, s * 0.09f));
    float outerR = s * 0.42f;
    g.DrawEllipse(&pen, cx - outerR, cy - outerR, outerR * 2, outerR * 2);
    Gdiplus::SolidBrush fill(recording ? OV_RED : col);
    if (recording) {
        float sq = s * 0.34f;
        OvFillRoundRect(g, fill, cx - sq * 0.5f, cy - sq * 0.5f, sq, sq, s * 0.06f);
    } else {
        float ir = s * 0.21f;
        g.FillEllipse(&fill, cx - ir, cy - ir, ir * 2, ir * 2);
    }
}

void DrawActionKillIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.4f, s * 0.09f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.88f;
    const float h = s * 0.72f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.14f);
    g.DrawLine(&pen, x, y + h * 0.27f, x + w, y + h * 0.27f);
    float xcy = y + h * 0.64f;
    float xr  = s * 0.13f;
    g.DrawLine(&pen, cx - xr, xcy - xr, cx + xr, xcy + xr);
    g.DrawLine(&pen, cx + xr, xcy - xr, cx - xr, xcy + xr);
}

void DrawActionExitIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.095f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    float r = s * 0.36f;
    g.DrawArc(&pen, cx - r, cy - r + s * 0.03f, r * 2, r * 2, -52.0f, 284.0f);
    g.DrawLine(&pen, cx, cy - r - s * 0.08f, cx, cy - s * 0.04f);
}

void DrawDriveGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.7f, s * 0.075f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.88f;
    const float h = s * 0.62f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.13f);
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
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.08f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawPath(&pen, &p);
}

void DrawExeLaunchGlyph(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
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
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.12f);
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
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.13f);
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
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.10f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.36f, x + w * 0.78f, y + h * 0.36f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.56f, x + w * 0.78f, y + h * 0.56f);
    g.DrawLine(&pen, x + w * 0.22f, y + h * 0.76f, x + w * 0.58f, y + h * 0.76f);
}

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

    const float bh = 22.0f * scale;
    const float bw = widePill ? (44.0f * scale) : bh;
    const float by = cy - bh * 0.5f;

    Gdiplus::SolidBrush bb(badgeCol);
    if (widePill) {
        OvFillRoundRect(g, bb, x, by, bw, bh, bh * 0.45f);
    } else {
        g.FillEllipse(&bb, x, by, bw, bh);
    }

    Gdiplus::SolidBrush bTxt(Gdiplus::Color(255, 255, 255, 255));
    g.DrawString(btnText, -1, &fBadge, Gdiplus::RectF(x, by, bw, bh), &sfC, &bTxt);

    const float lx = x + bw + 7.0f * scale;
    Gdiplus::RectF lb;
    g.MeasureString(labelText, -1, &fLabel, Gdiplus::PointF(0, 0), &lb);
    Gdiplus::SolidBrush lBrush(OV_TEXT_SEC);
    g.DrawString(labelText, -1, &fLabel, Gdiplus::RectF(lx, by, lb.Width + 6.0f * scale, bh), &sfL, &lBrush);

    return bw + 7.0f * scale + lb.Width + 18.0f * scale;
}

} // namespace

OverlayWindow::~OverlayWindow() {
    Destroy();
}

bool OverlayWindow::Create(HINSTANCE hInst, OverlayCallbacks cb) {
    m_cb = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = OVERLAY_WND_CLASS;
    RegisterClassExW(&wc);

    // WS_EX_NOACTIVATE keeps fullscreen/borderless games untouched while HUD floats on top
    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE,
        OVERLAY_WND_CLASS,
        L"XboxShareCap Overlay",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);

    return m_hwnd != nullptr;
}

void OverlayWindow::Destroy() {
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_OVERLAY_CLOCK);
        KillTimer(m_hwnd, TIMER_OVERLAY_ANIM);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_visible = false;
}

void OverlayWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi = QueryMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) {
        area = mi.rcMonitor;
    }

    const float monW = static_cast<float>(area.right - area.left);
    const float monH = static_cast<float>(area.bottom - area.top);
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;

    float maxScaleW = (monW * 0.94f) / OV_LOGICAL_W;
    float maxScaleH = (monH * 0.92f) / OV_LOGICAL_H;
    m_scale = std::min(dpiScale, std::min(maxScaleW, maxScaleH));
    if (m_scale < 0.65f) m_scale = 0.65f;

    const int w = Si(OV_LOGICAL_W);
    const int h = Si(OV_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + ((area.bottom - area.top) - h) / 2;

    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void OverlayWindow::Show(const std::wstring& capturesDir) {
    if (!m_hwnd) return;
    m_capturesDir = capturesDir;
    PositionOnActiveMonitor();

    // Refresh current folder (or load "此电脑" drives/shortcuts on first open; never scans game lists)
    if (m_currentPath.empty()) {
        LoadRoot();
    } else {
        DWORD attr = GetFileAttributesW(m_currentPath.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            m_history.clear();
            LoadRoot();
        } else {
            int prevSel = m_fileSel;
            int prevScr = m_scrollRow;
            LoadDirectory(m_currentPath);
            m_fileSel   = prevSel;
            m_scrollRow = prevScr;
            EnsureSelectionVisible();
        }
    }

    m_visible    = true;
    m_mode       = Mode::Normal;
    m_zone       = FocusZone::FileGrid; // Start directly in the File Browser for instant couch browsing!
    m_actionSel  = 0;
    m_confirmSel = 0;
    m_hover      = {-1, -1};
    m_down       = {-1, -1};
    m_fadeAlpha  = 0.16f;

    RenderLayered();
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    SetTimer(m_hwnd, TIMER_OVERLAY_CLOCK, 1000, nullptr);
    SetTimer(m_hwnd, TIMER_OVERLAY_ANIM,  16,   nullptr);
}

void OverlayWindow::Hide() {
    if (!m_hwnd || !m_visible) return;
    m_visible = false;
    m_mode    = Mode::Normal;
    m_down    = {-1, -1};
    KillTimer(m_hwnd, TIMER_OVERLAY_CLOCK);
    KillTimer(m_hwnd, TIMER_OVERLAY_ANIM);
    ShowWindow(m_hwnd, SW_HIDE);
    if (m_cb.onClosed) m_cb.onClosed();
}

void OverlayWindow::SetRecordingState(bool isRecording, uint64_t recSeconds) {
    m_recording = isRecording;
    m_recSecs   = recSeconds;
    if (m_visible) {
        RenderLayered();
    }
}

void OverlayWindow::SetForegroundTarget(const ForegroundTargetInfo& target) {
    m_target = target;
}

void OverlayWindow::LoadRoot() {
    m_currentPath.clear();
    m_errorMsg.clear();
    m_items.clear();
    m_fileSel   = 0;
    m_scrollRow = 0;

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

    addQuick(L"桌面",       GetKnownFolderStr(FOLDERID_Desktop),   L"快捷方式与桌面文件");
    addQuick(L"截图与录屏", m_capturesDir,                         L"已保存的 PNG 与 MP4");
    addQuick(L"下载",       GetKnownFolderStr(FOLDERID_Downloads), L"下载文件夹");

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
            e.subtitle   = L"打开浏览磁盘";
        }
        m_items.push_back(std::move(e));
    }
}

void OverlayWindow::LoadDirectory(const std::wstring& dirPath, const std::wstring& selectName) {
    m_currentPath = dirPath;
    m_errorMsg.clear();
    m_items.clear();
    m_fileSel   = 0;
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
        m_errorMsg = (err == ERROR_ACCESS_DENIED) ? L"无法访问此文件夹（权限不足）" : L"此文件夹为空或无法读取";
        return;
    }

    do {
        const wchar_t* fn = fd.cFileName;
        if (wcscmp(fn, L".") == 0 || wcscmp(fn, L"..") == 0) continue;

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
                e.kind     = EntryKind::Executable;
                e.subtitle = (ext == L"lnk" || ext == L"url")
                           ? L"快捷方式 · 按 A 启动"
                           : (L"应用程序 · " + FormatBytes(e.sizeBytes));
            } else if (IsImageExt(ext)) {
                e.kind     = EntryKind::Image;
                e.subtitle = L"图片 · " + FormatBytes(e.sizeBytes);
            } else if (IsVideoExt(ext)) {
                e.kind     = EntryKind::Video;
                e.subtitle = L"视频 · " + FormatBytes(e.sizeBytes);
            } else {
                e.kind     = EntryKind::File;
                e.subtitle = ext.empty() ? FormatBytes(e.sizeBytes) : (ext + L" · " + FormatBytes(e.sizeBytes));
            }
        }
        m_items.push_back(std::move(e));
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    // Folders first -> Executables/Shortcuts -> Media -> Other files (alphabetical)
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
                m_fileSel = i;
                EnsureSelectionVisible();
                break;
            }
        }
    }
}

void OverlayWindow::EnsureSelectionVisible() {
    if (m_items.empty()) {
        m_fileSel   = 0;
        m_scrollRow = 0;
        return;
    }
    const int count     = static_cast<int>(m_items.size());
    m_fileSel           = std::max(0, std::min(count - 1, m_fileSel));
    const int selRow    = m_fileSel / OV_GRID_COLS;
    const int totalRows = (count + OV_GRID_COLS - 1) / OV_GRID_COLS;
    const int maxScroll = std::max(0, totalRows - OV_GRID_ROWS);

    if (selRow < m_scrollRow) {
        m_scrollRow = selRow;
    } else if (selRow >= m_scrollRow + OV_GRID_ROWS) {
        m_scrollRow = selRow - OV_GRID_ROWS + 1;
    }
    m_scrollRow = std::max(0, std::min(maxScroll, m_scrollRow));
}

void OverlayWindow::OpenSelectedEntry() {
    if (m_items.empty() || m_fileSel < 0 || m_fileSel >= static_cast<int>(m_items.size())) return;
    const Entry item = m_items[m_fileSel];

    if (item.kind == EntryKind::Drive ||
        item.kind == EntryKind::QuickFolder ||
        item.kind == EntryKind::Folder) {
        m_history.push_back({ m_currentPath, m_fileSel, m_scrollRow });
        LoadDirectory(item.fullPath);
        RenderLayered();
        return;
    }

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

void OverlayWindow::GoUpOneLevel() {
    if (m_currentPath.empty()) return;
    std::wstring prevPath = m_currentPath;
    std::wstring prevLeaf = LeafNameOf(m_currentPath);
    std::wstring parent   = ParentDirOf(m_currentPath);

    if (!m_history.empty() && _wcsicmp(m_history.back().path.c_str(), parent.c_str()) == 0) {
        HistoryState h = m_history.back();
        m_history.pop_back();
        if (h.path.empty()) LoadRoot();
        else LoadDirectory(h.path);
        m_fileSel   = h.selected;
        m_scrollRow = h.scrollRow;
        EnsureSelectionVisible();
    } else if (parent.empty()) {
        LoadRoot();
        for (int i = 0; i < static_cast<int>(m_items.size()); ++i) {
            if (_wcsicmp(m_items[i].fullPath.c_str(), prevPath.c_str()) == 0) {
                m_fileSel = i;
                break;
            }
        }
        EnsureSelectionVisible();
    } else {
        LoadDirectory(parent, prevLeaf);
    }
    m_zone = FocusZone::FileGrid;
    RenderLayered();
}

void OverlayWindow::GoBackInBrowser() {
    if (!m_history.empty()) {
        HistoryState h = m_history.back();
        m_history.pop_back();
        if (h.path.empty()) LoadRoot();
        else LoadDirectory(h.path);
        m_fileSel   = h.selected;
        m_scrollRow = h.scrollRow;
        EnsureSelectionVisible();
        m_zone = FocusZone::FileGrid;
        RenderLayered();
        return;
    }
    if (!m_currentPath.empty()) {
        GoUpOneLevel();
        return;
    }
    Hide();
}

void OverlayWindow::HandleBack() {
    if (!m_visible) return;
    if (m_mode != Mode::Normal) {
        m_mode  = Mode::Normal;
        m_hover = {-1, -1};
        m_down  = {-1, -1};
        RenderLayered();
        return;
    }
    if (m_zone == FocusZone::TopActions) {
        Hide();
        return;
    }
    GoBackInBrowser();
}

void OverlayWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible) return;

    if (m_mode == Mode::ConfirmKill) {
        switch (key) {
            case OVNAV_LEFT:
            case OVNAV_RIGHT:
                m_confirmSel = 1 - m_confirmSel;
                RenderLayered();
                break;
            case OVNAV_A:
                ExecuteConfirmAction(m_confirmSel);
                break;
            case OVNAV_B:
                HandleBack();
                break;
            default:
                break;
        }
        return;
    }

    if (m_mode == Mode::KillUnavailable) {
        if (key == OVNAV_A || key == OVNAV_B) {
            HandleBack();
        }
        return;
    }

    // Normal mode: seamless navigation between Top Quick-Action Strip & File Browser Grid
    if (key == OVNAV_B) {
        HandleBack();
        return;
    }
    if (key == OVNAV_X) {
        GoUpOneLevel();
        return;
    }
    if (key == OVNAV_Y) {
        if (!m_currentPath.empty()) {
            m_history.clear();
            LoadRoot();
        }
        m_zone = FocusZone::FileGrid;
        RenderLayered();
        return;
    }
    if (key == OVNAV_LB || key == OVNAV_RB) {
        if (!m_items.empty()) {
            m_zone = FocusZone::FileGrid;
            const int delta = (key == OVNAV_LB ? -OV_GRID_ROWS : OV_GRID_ROWS) * OV_GRID_COLS;
            m_fileSel = std::max(0, std::min(static_cast<int>(m_items.size()) - 1, m_fileSel + delta));
            EnsureSelectionVisible();
            RenderLayered();
        }
        return;
    }

    if (m_zone == FocusZone::TopActions) {
        switch (key) {
            case OVNAV_LEFT:
                m_actionSel = (m_actionSel - 1 + ACT_COUNT) % ACT_COUNT;
                RenderLayered();
                break;
            case OVNAV_RIGHT:
                m_actionSel = (m_actionSel + 1) % ACT_COUNT;
                RenderLayered();
                break;
            case OVNAV_DOWN:
                m_zone = FocusZone::FileGrid;
                RenderLayered();
                break;
            case OVNAV_A:
                ExecuteTopAction(m_actionSel);
                break;
            default:
                break;
        }
        return;
    }

    // FocusZone::FileGrid
    const int count = static_cast<int>(m_items.size());
    switch (key) {
        case OVNAV_UP:
            if (count == 0 || m_fileSel < OV_GRID_COLS) {
                // Smoothly jump up to the Top Quick-Action Bar!
                m_zone = FocusZone::TopActions;
            } else {
                m_fileSel -= OV_GRID_COLS;
                EnsureSelectionVisible();
            }
            RenderLayered();
            break;

        case OVNAV_DOWN:
            if (count > 0) {
                int next = m_fileSel + OV_GRID_COLS;
                if (next < count) {
                    m_fileSel = next;
                } else if ((m_fileSel / OV_GRID_COLS) < ((count - 1) / OV_GRID_COLS)) {
                    m_fileSel = count - 1;
                }
                EnsureSelectionVisible();
                RenderLayered();
            }
            break;

        case OVNAV_LEFT:
            if (count > 0 && m_fileSel > 0) {
                m_fileSel--;
                EnsureSelectionVisible();
                RenderLayered();
            }
            break;

        case OVNAV_RIGHT:
            if (count > 0 && m_fileSel + 1 < count) {
                m_fileSel++;
                EnsureSelectionVisible();
                RenderLayered();
            }
            break;

        case OVNAV_A:
            OpenSelectedEntry();
            break;

        default:
            break;
    }
}

void OverlayWindow::ExecuteTopAction(int idx) {
    switch (idx) {
        case ACT_SCREENSHOT:
            Hide();
            if (m_cb.onScreenshot) m_cb.onScreenshot();
            break;
        case ACT_RECORD:
            Hide();
            if (m_cb.onToggleRecording) m_cb.onToggleRecording();
            break;
        case ACT_FOLDER:
            Hide();
            if (m_cb.onOpenFolder) m_cb.onOpenFolder();
            break;
        case ACT_KILL_GAME:
            m_hover = {-1, -1};
            m_down  = {-1, -1};
            if (m_target.killable && m_target.pid != 0) {
                m_mode       = Mode::ConfirmKill;
                m_confirmSel = 0; // Default "Cancel" for safety
            } else {
                m_mode       = Mode::KillUnavailable;
                m_confirmSel = 0;
            }
            RenderLayered();
            break;
        case ACT_EXIT:
            Hide();
            if (m_cb.onExitApp) m_cb.onExitApp();
            break;
        default:
            break;
    }
}

void OverlayWindow::ExecuteConfirmAction(int idx) {
    if (idx == 1 && m_target.killable && m_target.pid != 0) {
        const DWORD pid = m_target.pid;
        const std::wstring name = !m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle;
        Hide();
        if (m_cb.onKillGame) m_cb.onKillGame(pid, name);
    } else {
        m_mode  = Mode::Normal;
        m_zone  = FocusZone::TopActions;
        m_hover = {-1, -1};
        m_down  = {-1, -1};
        RenderLayered();
    }
}

OverlayWindow::HitResult OverlayWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    if (m_mode == Mode::ConfirmKill) {
        for (int i = 0; i < 2; ++i) {
            if (PtInRect(&m_confirmRects[i], pt)) return {2, i};
        }
        return {-1, -1};
    }
    if (m_mode == Mode::KillUnavailable) {
        if (PtInRect(&m_confirmRects[0], pt)) return {2, 0};
        return {-1, -1};
    }
    for (int i = 0; i < ACT_COUNT; ++i) {
        if (PtInRect(&m_actionRects[i], pt)) return {0, i};
    }
    for (size_t i = 0; i < m_itemRects.size(); ++i) {
        if (PtInRect(&m_itemRects[i], pt)) return {1, m_itemSlotIds[i]};
    }
    return {-1, -1};
}

LRESULT CALLBACK OverlayWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OverlayWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OverlayWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OverlayWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_MOUSEMOVE: {
            if (!m_tracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_tracking = true;
            }
            HitResult h = HitTest(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (h.zone != m_hover.zone || h.idx != m_hover.idx) {
                m_hover = h;
                if (h.zone == 0) {
                    m_zone      = FocusZone::TopActions;
                    m_actionSel = h.idx;
                } else if (h.zone == 1) {
                    m_zone    = FocusZone::FileGrid;
                    m_fileSel = h.idx;
                } else if (h.zone == 2 && m_mode == Mode::ConfirmKill) {
                    m_confirmSel = h.idx;
                }
                RenderLayered();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hover.zone != -1) {
                m_hover = {-1, -1};
                RenderLayered();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            HitResult h = HitTest(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            m_down = h;
            if (h.zone >= 0) {
                SetCapture(m_hwnd);
                RenderLayered();
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            HitResult down = m_down;
            m_down = {-1, -1};
            if (GetCapture() == m_hwnd) ReleaseCapture();
            HitResult up = HitTest(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (down.zone >= 0 && down.zone == up.zone && down.idx == up.idx) {
                if (up.zone == 0) {
                    ExecuteTopAction(up.idx);
                } else if (up.zone == 1) {
                    m_fileSel = up.idx;
                    OpenSelectedEntry();
                } else if (up.zone == 2) {
                    if (m_mode == Mode::ConfirmKill) ExecuteConfirmAction(up.idx);
                    else HandleBack();
                }
            } else if (m_visible) {
                RenderLayered();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            HandleBack();
            return 0;

        case WM_MOUSEWHEEL: {
            if (m_mode == Mode::Normal && !m_items.empty()) {
                short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                const int totalRows = (static_cast<int>(m_items.size()) + OV_GRID_COLS - 1) / OV_GRID_COLS;
                const int maxScroll = std::max(0, totalRows - OV_GRID_ROWS);
                int next = std::max(0, std::min(maxScroll, m_scrollRow + (delta > 0 ? -1 : 1)));
                if (next != m_scrollRow) {
                    m_scrollRow = next;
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
                SetCursor(LoadCursorW(nullptr, HitTest(pt.x, pt.y).zone >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_TIMER:
            if (wParam == TIMER_OVERLAY_CLOCK) {
                if (m_visible) RenderLayered();
                return 0;
            }
            if (wParam == TIMER_OVERLAY_ANIM) {
                m_fadeAlpha += 0.16f;
                if (m_fadeAlpha >= 1.0f) {
                    m_fadeAlpha = 1.0f;
                    KillTimer(m_hwnd, TIMER_OVERLAY_ANIM);
                }
                if (m_visible) RenderLayered();
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void OverlayWindow::RenderLayered() {
    if (!m_hwnd) return;

    const int W = Si(OV_LOGICAL_W);
    const int H = Si(OV_LOGICAL_H);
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

        const float px = S(OV_PAD);
        const float py = S(OV_PAD);
        const float pw = S(OV_PANEL_W);
        const float ph = S(OV_PANEL_H);
        const float pr = S(24);

        const bool inDanger = (m_mode == Mode::ConfirmKill);
        const bool inWarn   = (m_mode == Mode::KillUnavailable);

        // Multi-layer soft ambient drop shadow
        for (int i = 5; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 3.2f);
            float yOff   = S(static_cast<float>(i) * 1.5f);
            BYTE  alpha  = static_cast<BYTE>(12 + (6 - i) * 6);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            OvFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.25f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.35f);
        }

        // Translucent deep obsidian glass panel
        Gdiplus::SolidBrush panelBrush(OV_BG);
        OvFillRoundRect(g, panelBrush, px, py, pw, ph, pr);

        // Subtle ambient corner glow
        {
            Gdiplus::GraphicsPath clip;
            OvAddRoundRect(clip, px, py, pw, ph, pr);
            g.SetClip(&clip);

            Gdiplus::GraphicsPath glowPath;
            glowPath.AddEllipse(px - S(80), py - S(110), S(460), S(260));
            Gdiplus::PathGradientBrush pgb(&glowPath);
            Gdiplus::Color glowCol = OV_GREEN_GLOW;
            if (inDanger || m_recording) glowCol = OV_RED_GLOW;
            else if (inWarn) glowCol = OV_AMBER_GLOW;
            pgb.SetCenterColor(glowCol);
            Gdiplus::Color edge[1] = { Gdiplus::Color(0, 13, 17, 23) };
            INT cnt = 1;
            pgb.SetSurroundColors(edge, &cnt);
            g.FillPath(&pgb, &glowPath);
            g.ResetClip();
        }

        // Crisp outer glass border
        Gdiplus::Color brdCol = OV_BORDER;
        if (inDanger || m_recording) brdCol = Gdiplus::Color(175, 239, 68, 68);
        else if (inWarn) brdCol = Gdiplus::Color(165, 245, 158, 11);
        Gdiplus::Pen borderPen(brdCol, S(1.2f));
        OvDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        // Couch-readable big typography
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle   (&ff, S(18.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fPath    (&ff, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fClock   (&ff, S(20.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fDate    (&ff, S(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fAction  (&ff, S(13.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fItemName(&ff, S(17.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fItemSub (&ff, S(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fLaunch  (&ff, S(12.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBadge   (&ff, S(12.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fLegend  (&ff, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fEmpty   (&ff, S(17.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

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
        sfCenter.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        Gdiplus::SolidBrush priBrush(OV_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(OV_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(OV_TEXT_MUTED);
        Gdiplus::SolidBrush greenBrush(OV_GREEN);
        Gdiplus::SolidBrush redBrush(OV_RED);
        Gdiplus::SolidBrush amberBrush(OV_AMBER);

        const float padX = S(22);
        const float innerW = pw - padX * 2.0f;

        // ====================================================================
        // 1. Top Header Strip (y = py + 14 .. py + 66)
        // ====================================================================
        const float hdrY = py + S(14);
        const float headerTextW = pw - S(240);

        if (m_mode == Mode::ConfirmKill) {
            DrawAlertBadge(g, px + padX, hdrY + S(6), S(30), true);
            g.DrawString(L"确认强制结束当前前台游戏进程？", -1, &fTitle,
                         Gdiplus::RectF(px + padX + S(42), hdrY - S(1), headerTextW, S(25)), &sfLeft, &redBrush);

            std::wstring targetDesc = L"目标：";
            if (!m_target.exeName.empty()) {
                targetDesc += m_target.exeName;
                if (!m_target.windowTitle.empty() && m_target.windowTitle != m_target.exeName) {
                    targetDesc += L" · " + m_target.windowTitle;
                }
            } else if (!m_target.windowTitle.empty()) {
                targetDesc += m_target.windowTitle;
            }
            wchar_t pidBuf[32]{};
            swprintf(pidBuf, std::size(pidBuf), L" (PID %lu)", static_cast<unsigned long>(m_target.pid));
            targetDesc += pidBuf;
            g.DrawString(targetDesc.c_str(), -1, &fPath,
                         Gdiplus::RectF(px + padX + S(42), hdrY + S(25), headerTextW, S(19)), &sfLeft, &secBrush);
        } else if (m_mode == Mode::KillUnavailable) {
            DrawAlertBadge(g, px + padX, hdrY + S(6), S(30), false);
            g.DrawString(L"无可结束的前台游戏进程", -1, &fTitle,
                         Gdiplus::RectF(px + padX + S(42), hdrY - S(1), headerTextW, S(25)), &sfLeft, &amberBrush);
            std::wstring reason = !m_target.blockedReason.empty()
                                ? m_target.blockedReason
                                : L"当前前台为系统桌面或本程序，已保护防误杀";
            g.DrawString(reason.c_str(), -1, &fPath,
                         Gdiplus::RectF(px + padX + S(42), hdrY + S(25), headerTextW, S(19)), &sfLeft, &secBrush);
        } else {
            DrawMiniXboxBadge(g, px + padX, hdrY + S(6), S(30), m_recording);
            if (m_recording) {
                wchar_t recBuf[64]{};
                swprintf(recBuf, std::size(recBuf), L"正在录屏 · %02llu:%02llu",
                         static_cast<unsigned long long>(m_recSecs / 60),
                         static_cast<unsigned long long>(m_recSecs % 60));
                g.DrawString(recBuf, -1, &fTitle,
                             Gdiplus::RectF(px + padX + S(42), hdrY - S(1), headerTextW, S(25)), &sfLeft, &redBrush);
            } else {
                g.DrawString(L"Xbox 快捷浮层", -1, &fTitle,
                             Gdiplus::RectF(px + padX + S(42), hdrY - S(1), headerTextW, S(25)), &sfLeft, &priBrush);
            }
            std::wstring pathLine = m_currentPath.empty() ? L"此电脑 · 选择磁盘或文件夹打开游戏" : m_currentPath;
            g.DrawString(pathLine.c_str(), -1, &fPath,
                         Gdiplus::RectF(px + padX + S(42), hdrY + S(25), headerTextW, S(19)), &sfPath, &secBrush);
        }

        // Live digital clock & date on top-right
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t timeStr[32]{};
        swprintf(timeStr, std::size(timeStr), L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
        wchar_t dateStr[48]{};
        swprintf(dateStr, std::size(dateStr), L"%u月%u日 %ls", st.wMonth, st.wDay, WeekdayNameZh(st.wDayOfWeek));

        g.DrawString(timeStr, -1, &fClock,
                     Gdiplus::RectF(px + pw - padX - S(170), hdrY - S(2), S(170), S(26)), &sfRight, &priBrush);
        g.DrawString(dateStr, -1, &fDate,
                     Gdiplus::RectF(px + pw - padX - S(170), hdrY + S(24), S(170), S(18)), &sfRight, &secBrush);

        // ====================================================================
        // 2. Top Quick-Action Strip OR Inline Kill-Game Confirmation Bar (y = py + 68, h = 44)
        // ====================================================================
        const float barY = py + S(68);
        const float barH = S(44);

        if (m_mode == Mode::ConfirmKill) {
            const float btnGap = S(14);
            const float btnW   = (innerW - btnGap) * 0.5f;
            const float btnR   = S(12);
            for (int i = 0; i < 2; ++i) {
                const float bx = px + padX + i * (btnW + btnGap);
                m_confirmRects[i] = {
                    static_cast<LONG>(bx),
                    static_cast<LONG>(barY),
                    static_cast<LONG>(bx + btnW),
                    static_cast<LONG>(barY + barH)
                };
                const bool sel      = (i == m_confirmSel);
                const bool isDanger = (i == 1);

                Gdiplus::Color fillCol = isDanger ? (sel ? OV_DANGER_SEL : OV_DANGER_BG)
                                                  : (sel ? OV_PILL_SEL   : OV_PILL_BG);
                Gdiplus::SolidBrush bb(fillCol);
                OvFillRoundRect(g, bb, bx, barY, btnW, barH, btnR);

                Gdiplus::Color ringCol = isDanger
                    ? (sel ? Gdiplus::Color(255, 252, 165, 165) : Gdiplus::Color(150, 239, 68, 68))
                    : (sel ? OV_GREEN : Gdiplus::Color(110, 52, 62, 78));
                Gdiplus::Pen bp(ringCol, sel ? S(2.0f) : S(1.0f));
                OvDrawRoundRect(g, bp, bx, barY, btnW, barH, btnR);

                const wchar_t* lbl = isDanger ? L"确认强制结束进程（未保存进度可能丢失）" : L"取消 · 返回浮层 (B)";
                Gdiplus::SolidBrush tb(isDanger ? (sel ? OV_TEXT_PRI : Gdiplus::Color(255, 254, 202, 202))
                                                : (sel ? OV_TEXT_PRI : OV_TEXT_SEC));
                g.DrawString(lbl, -1, &fAction, Gdiplus::RectF(bx + S(8), barY, btnW - S(16), barH), &sfCenter, &tb);
            }
        } else if (m_mode == Mode::KillUnavailable) {
            const float btnW = S(260);
            const float bx   = px + padX + (innerW - btnW) * 0.5f;
            m_confirmRects[0] = {
                static_cast<LONG>(bx),
                static_cast<LONG>(barY),
                static_cast<LONG>(bx + btnW),
                static_cast<LONG>(barY + barH)
            };
            m_confirmRects[1] = {0, 0, 0, 0};
            Gdiplus::SolidBrush bb(OV_PILL_SEL);
            OvFillRoundRect(g, bb, bx, barY, btnW, barH, S(12));
            Gdiplus::Pen bp(OV_AMBER, S(1.8f));
            OvDrawRoundRect(g, bp, bx, barY, btnW, barH, S(12));
            g.DrawString(L"返回浮层 (A / B)", -1, &fAction,
                         Gdiplus::RectF(bx, barY, btnW, barH), &sfCenter, &priBrush);
        } else {
            const float actGap = S(10);
            const float actW   = (innerW - actGap * static_cast<float>(ACT_COUNT - 1)) / static_cast<float>(ACT_COUNT);
            const float actR   = S(12);
            const wchar_t* labels[ACT_COUNT] = {
                L"截图",
                m_recording ? L"停止录屏" : L"开始录屏",
                L"截图目录",
                L"结束游戏",
                L"退出程序"
            };

            for (int i = 0; i < ACT_COUNT; ++i) {
                const float ax = px + padX + i * (actW + actGap);
                m_actionRects[i] = {
                    static_cast<LONG>(ax),
                    static_cast<LONG>(barY),
                    static_cast<LONG>(ax + actW),
                    static_cast<LONG>(barY + barH)
                };

                const bool focused  = (m_zone == FocusZone::TopActions && i == m_actionSel);
                const bool isRecAct = (i == ACT_RECORD && m_recording);
                const bool isKill   = (i == ACT_KILL_GAME);
                const bool isExit   = (i == ACT_EXIT);

                Gdiplus::Color fillCol = focused ? OV_PILL_SEL : OV_PILL_BG;
                if (isRecAct) fillCol = OV_TILE_REC_BG;
                else if (isKill && focused) fillCol = OV_TILE_KILL_BG;
                else if (isExit && focused) fillCol = OV_TILE_EXIT_BG;

                Gdiplus::SolidBrush ab(fillCol);
                OvFillRoundRect(g, ab, ax, barY, actW, barH, actR);

                if (focused || isRecAct) {
                    Gdiplus::Color ringCol = OV_GREEN;
                    if (isRecAct || (isExit && focused)) ringCol = OV_RED;
                    else if (isKill && focused) ringCol = OV_AMBER;
                    Gdiplus::Pen rp(ringCol, focused ? S(2.0f) : S(1.2f));
                    OvDrawRoundRect(g, rp, ax, barY, actW, barH, actR);
                } else {
                    Gdiplus::Pen sp(Gdiplus::Color(110, 52, 62, 78), S(1.0f));
                    OvDrawRoundRect(g, sp, ax, barY, actW, barH, actR);
                }

                Gdiplus::Color fg = OV_TEXT_SEC;
                if (isRecAct || (isExit && focused)) fg = OV_RED;
                else if (isKill && focused) fg = OV_AMBER;
                else if (focused) fg = OV_GREEN;

                const float ics = S(18);
                const float icx = ax + S(26);
                const float icy = barY + barH * 0.5f;
                switch (i) {
                    case ACT_SCREENSHOT: DrawActionCameraIcon(g, icx, icy, ics, fg); break;
                    case ACT_RECORD:     DrawActionRecordIcon(g, icx, icy, ics, m_recording, fg); break;
                    case ACT_FOLDER:     DrawFolderGlyph     (g, icx, icy, ics, fg, false); break;
                    case ACT_KILL_GAME:  DrawActionKillIcon  (g, icx, icy, ics, fg); break;
                    case ACT_EXIT:       DrawActionExitIcon  (g, icx, icy, ics, fg); break;
                }

                Gdiplus::Color txtCol = (isRecAct || (isExit && focused)) ? OV_RED
                                      : (isKill && focused ? OV_AMBER : (focused ? OV_TEXT_PRI : OV_TEXT_SEC));
                Gdiplus::SolidBrush tb(txtCol);
                g.DrawString(labels[i], -1, &fAction,
                             Gdiplus::RectF(ax + S(42), barY, actW - S(48), barH), &sfLeft, &tb);
            }
        }

        // Divider between quick-action strip and file browser grid
        Gdiplus::Pen divPen(Gdiplus::Color(110, 52, 63, 82), S(1.0f));
        const float gridTopY = py + S(126);
        g.DrawLine(&divPen, px + padX, gridTopY - S(7), px + pw - padX, gridTopY - S(7));

        // ====================================================================
        // 3. Big Couch File Browser Grid (4 visible rows x 2 columns = 8 huge cards)
        // ====================================================================
        const float footerH = S(46);
        const float gridH   = ph - S(126) - footerH - S(8);
        const float gapX    = S(14);
        const float gapY    = S(10);
        const float sbSpace = S(12);
        const float gridX   = px + padX;
        const float gridW   = innerW - sbSpace;
        const float cardW   = (gridW - gapX * static_cast<float>(OV_GRID_COLS - 1)) / static_cast<float>(OV_GRID_COLS);
        const float cardH   = (gridH - gapY * static_cast<float>(OV_GRID_ROWS - 1)) / static_cast<float>(OV_GRID_ROWS);
        const float cardR   = S(16);

        if (m_items.empty()) {
            std::wstring msg = m_errorMsg.empty() ? L"此文件夹为空" : m_errorMsg;
            g.DrawString(msg.c_str(), -1, &fEmpty,
                         Gdiplus::RectF(gridX, gridTopY + gridH * 0.35f, gridW, S(34)), &sfCenter, &secBrush);
            g.DrawString(L"按 B 返回 · 按 X 回到上一级 · 按 Y 回到此电脑", -1, &fPath,
                         Gdiplus::RectF(gridX, gridTopY + gridH * 0.35f + S(36), gridW, S(24)), &sfCenter, &mutedBrush);
        } else {
            const int totalItems = static_cast<int>(m_items.size());
            const int startIdx   = m_scrollRow * OV_GRID_COLS;
            const int maxVisible = OV_GRID_ROWS * OV_GRID_COLS;

            for (int slot = 0; slot < maxVisible; ++slot) {
                const int idx = startIdx + slot;
                if (idx >= totalItems) break;

                const int r = slot / OV_GRID_COLS;
                const int c = slot % OV_GRID_COLS;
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
                const bool sel    = (m_mode == Mode::Normal && m_zone == FocusZone::FileGrid && idx == m_fileSel);
                const bool hov    = (m_mode == Mode::Normal && m_hover.zone == 1 && m_hover.idx == idx);

                Gdiplus::Color fillCol = sel ? OV_CARD_SEL : (hov ? OV_CARD_HOV : OV_CARD_BG);
                Gdiplus::SolidBrush cb(fillCol);
                OvFillRoundRect(g, cb, cx, cy, cardW, cardH, cardR);

                if (sel) {
                    Gdiplus::Pen glowPen(Gdiplus::Color(80, 34, 197, 94), S(4.0f));
                    OvDrawRoundRect(g, glowPen, cx - S(1), cy - S(1), cardW + S(2), cardH + S(2), cardR + S(1));
                    Gdiplus::Pen selPen(OV_GREEN, S(2.2f));
                    OvDrawRoundRect(g, selPen, cx, cy, cardW, cardH, cardR);
                } else {
                    Gdiplus::Pen normPen(Gdiplus::Color(110, 48, 58, 74), S(1.0f));
                    OvDrawRoundRect(g, normPen, cx, cy, cardW, cardH, cardR);
                }

                // Big left icon box (54 x 54)
                const float iconBox = S(54);
                const float ix      = cx + S(14);
                const float iy      = cy + (cardH - iconBox) * 0.5f;

                Gdiplus::Color iconBg = OV_PILL_BG;
                Gdiplus::Color iconFg = OV_TEXT_SEC;
                switch (item.kind) {
                    case EntryKind::QuickFolder: iconBg = OV_GREEN_BG;  iconFg = OV_GREEN;  break;
                    case EntryKind::Drive:       iconBg = OV_CYAN_BG;   iconFg = OV_CYAN;   break;
                    case EntryKind::Folder:      iconBg = OV_AMBER_BG;  iconFg = OV_AMBER;  break;
                    case EntryKind::Executable:  iconBg = OV_GREEN_BG;  iconFg = OV_GREEN;  break;
                    case EntryKind::Image:       iconBg = OV_CYAN_BG;   iconFg = OV_CYAN;   break;
                    case EntryKind::Video:       iconBg = OV_VIOLET_BG; iconFg = OV_VIOLET; break;
                    case EntryKind::File:        iconBg = OV_PILL_BG;   iconFg = OV_TEXT_SEC; break;
                }
                Gdiplus::SolidBrush ib(iconBg);
                OvFillRoundRect(g, ib, ix, iy, iconBox, iconBox, S(14));

                const float gcx = ix + iconBox * 0.5f;
                const float gcy = iy + iconBox * 0.5f;
                const float gs  = S(28);
                switch (item.kind) {
                    case EntryKind::Drive:       DrawDriveGlyph    (g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::QuickFolder: DrawFolderGlyph   (g, gcx, gcy, gs, iconFg, true); break;
                    case EntryKind::Folder:      DrawFolderGlyph   (g, gcx, gcy, gs, iconFg, true); break;
                    case EntryKind::Executable:  DrawExeLaunchGlyph(g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::Image:       DrawImageGlyph    (g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::Video:       DrawVideoGlyph    (g, gcx, gcy, gs, iconFg); break;
                    case EntryKind::File:        DrawDocGlyph      (g, gcx, gcy, gs, iconFg); break;
                }

                const bool showLaunchPill = (sel && item.kind == EntryKind::Executable);
                const float pillReserve   = showLaunchPill ? S(64) : S(0);
                const float tx            = ix + iconBox + S(14);
                const float tw            = cx + cardW - tx - S(14) - pillReserve;

                const float titleY = (item.usedRatio >= 0.0f) ? (cy + S(14)) : (cy + S(21));
                const float subY   = (item.usedRatio >= 0.0f) ? (cy + S(42)) : (cy + S(51));

                g.DrawString(item.name.c_str(), -1, &fItemName,
                             Gdiplus::RectF(tx, titleY, tw, S(25)), &sfLeft, &priBrush);
                g.DrawString(item.subtitle.c_str(), -1, &fItemSub,
                             Gdiplus::RectF(tx, subY, tw, S(20)), &sfLeft,
                             (sel && item.kind == EntryKind::Executable) ? &greenBrush : &secBrush);

                if (item.usedRatio >= 0.0f) {
                    const float barX = tx;
                    const float barY = cy + S(69);
                    const float barW = std::max(S(60), tw);
                    const float barH = S(5.5f);
                    Gdiplus::SolidBrush track(Gdiplus::Color(150, 42, 52, 68));
                    OvFillRoundRect(g, track, barX, barY, barW, barH, barH * 0.5f);
                    float ratio = std::max(0.03f, std::min(1.0f, item.usedRatio));
                    Gdiplus::SolidBrush fill(ratio > 0.88f ? OV_RED : (sel ? OV_GREEN : OV_CYAN));
                    OvFillRoundRect(g, fill, barX, barY, barW * ratio, barH, barH * 0.5f);
                }

                if (showLaunchPill) {
                    const float lw = S(54);
                    const float lh = S(28);
                    const float lx = cx + cardW - S(14) - lw;
                    const float ly = cy + (cardH - lh) * 0.5f;
                    Gdiplus::SolidBrush lb(OV_GREEN_DARK);
                    OvFillRoundRect(g, lb, lx, ly, lw, lh, S(9));
                    Gdiplus::SolidBrush lfg(Gdiplus::Color(255, 255, 255, 255));
                    g.DrawString(L"启动", -1, &fLaunch, Gdiplus::RectF(lx, ly, lw, lh), &sfCenter, &lfg);
                }
            }

            // Slim right-edge scrollbar when list exceeds 1 page
            const int totalRows = (totalItems + OV_GRID_COLS - 1) / OV_GRID_COLS;
            if (totalRows > OV_GRID_ROWS) {
                const float sbX = px + pw - padX - S(4);
                const float sbW = S(4.5f);
                Gdiplus::SolidBrush sbTrack(Gdiplus::Color(70, 80, 95, 118));
                OvFillRoundRect(g, sbTrack, sbX, gridTopY, sbW, gridH, sbW * 0.5f);

                const float thumbRatio = static_cast<float>(OV_GRID_ROWS) / static_cast<float>(totalRows);
                const float thumbH     = std::max(S(32), gridH * thumbRatio);
                const float maxScroll  = static_cast<float>(totalRows - OV_GRID_ROWS);
                const float scrollFrac = (maxScroll > 0.0f) ? (static_cast<float>(m_scrollRow) / maxScroll) : 0.0f;
                const float thumbY     = gridTopY + (gridH - thumbH) * scrollFrac;

                Gdiplus::SolidBrush sbThumb(OV_GREEN);
                OvFillRoundRect(g, sbThumb, sbX, thumbY, sbW, thumbH, sbW * 0.5f);
            }
        }

        // Subtle dim veil over file grid while confirming process kill
        if (m_mode != Mode::Normal) {
            Gdiplus::SolidBrush veil(Gdiplus::Color(125, 10, 13, 18));
            OvFillRoundRect(g, veil, gridX - S(2), gridTopY - S(2), innerW + S(4), gridH + S(4), S(16));
        }

        // ====================================================================
        // 4. Bottom Xbox Controller Legend Bar
        // ====================================================================
        const float footY = py + ph - footerH;
        g.DrawLine(&divPen, px + padX, footY, px + pw - padX, footY);

        const float legCy = footY + footerH * 0.5f;
        float lx = px + padX;
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"A",  OV_GREEN_DARK, false, L"打开 / 启动");
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"B",  OV_RED,        false,
                                 (m_mode != Mode::Normal || (!m_currentPath.empty() && m_zone == FocusZone::FileGrid))
                                     ? L"返回" : L"关闭");
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"X",  OV_BLUE,       false, L"上一级");
        lx += DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"Y",  OV_AMBER,      false, L"此电脑");
        DrawFaceButtonHint(g, fBadge, fLegend, lx, legCy, m_scale, L"LB/RB", Gdiplus::Color(255, 62, 74, 94), true, L"翻页");

        wchar_t rightHint[64]{};
        if (m_zone == FocusZone::TopActions) {
            wcscpy(rightHint, L"↓ 返回文件列表 · Xbox 键关闭");
        } else if (!m_items.empty()) {
            swprintf(rightHint, std::size(rightHint), L"↑ 顶部快捷栏 · 第 %d/%d 项",
                     m_fileSel + 1, static_cast<int>(m_items.size()));
        } else {
            wcscpy(rightHint, L"↑ 顶部快捷栏 · Xbox 键关闭");
        }
        g.DrawString(rightHint, -1, &fDate,
                     Gdiplus::RectF(px + pw - padX - S(220), footY, S(220), footerH), &sfRight, &mutedBrush);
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

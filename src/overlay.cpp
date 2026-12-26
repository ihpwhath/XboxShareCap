#include "overlay.h"
#include "gfx_cache.h"

#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t OVERLAY_WND_CLASS[] = L"XboxShareCap_MinimalOverlayWnd";
constexpr float   OV_PAD              = 34.0f;
constexpr float   OV_PANEL_W          = 860.0f;
constexpr float   OV_PANEL_H          = 182.0f;
constexpr float   OV_LOGICAL_W        = OV_PANEL_W + OV_PAD * 2.0f;
constexpr float   OV_LOGICAL_H        = OV_PANEL_H + OV_PAD * 2.0f;

// Apple-grade Neutral Dark Material + Xbox Green Accent Palette
const Gdiplus::Color OV_BG_TOP      (248,  25,  27,  31);
const Gdiplus::Color OV_BG_BOT      (248,  16,  17,  20);
const Gdiplus::Color OV_RIM_TOP     ( 42, 255, 255, 255);
const Gdiplus::Color OV_RIM_BOT     ( 10, 255, 255, 255);
const Gdiplus::Color OV_BORDER      (235,  46,  50,  58);
const Gdiplus::Color OV_TILE_BG     (255,  28,  30,  35);
const Gdiplus::Color OV_TILE_SEL    (255,  24,  44,  31);
const Gdiplus::Color OV_VOL_PILL_BG (255,  29,  31,  37);
const Gdiplus::Color OV_VOL_TRACK   (255,  48,  52,  60);
const Gdiplus::Color OV_DIVIDER     ( 26, 255, 255, 255);

const Gdiplus::Color OV_TEXT_PRI    (255, 246, 247, 250);
const Gdiplus::Color OV_TEXT_SEC    (255, 154, 160, 170);

const Gdiplus::Color OV_GREEN       (255,  34, 197,  94);
const Gdiplus::Color OV_RED         (255, 232,  74,  74);
const Gdiplus::Color OV_RED_BG      (255,  54,  24,  26);

Gdiplus::Color OvLerpColor(const Gdiplus::Color& a, const Gdiplus::Color& b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    auto mix = [&](BYTE c1, BYTE c2) -> BYTE {
        return static_cast<BYTE>(c1 + (c2 - c1) * t + 0.5f);
    };
    return Gdiplus::Color(mix(a.GetA(), b.GetA()),
                          mix(a.GetR(), b.GetR()),
                          mix(a.GetG(), b.GetG()),
                          mix(a.GetB(), b.GetB()));
}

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

const wchar_t* WeekdayNameZh(WORD wDayOfWeek) {
    static const wchar_t* kDays[7] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    return (wDayOfWeek < 7) ? kDays[wDayOfWeek] : L"";
}

void DrawSpeakerIcon(Gdiplus::Graphics& g, float cx, float cy, float s, float level, bool muted, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.095f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    // Minimalist SF-Symbols speaker cone
    Gdiplus::PointF cone[6] = {
        { cx - s * 0.36f, cy - s * 0.14f },
        { cx - s * 0.16f, cy - s * 0.14f },
        { cx + s * 0.04f, cy - s * 0.32f },
        { cx + s * 0.04f, cy + s * 0.32f },
        { cx - s * 0.16f, cy + s * 0.14f },
        { cx - s * 0.36f, cy + s * 0.14f },
    };
    Gdiplus::SolidBrush fill(col);
    g.FillPolygon(&fill, cone, 6);

    if (muted || level <= 0.005f) {
        float x0 = cx + s * 0.16f, r = s * 0.14f;
        g.DrawLine(&pen, x0, cy - r, x0 + r * 1.9f, cy + r);
        g.DrawLine(&pen, x0 + r * 1.9f, cy - r, x0, cy + r);
    } else {
        float r1 = s * 0.22f;
        g.DrawArc(&pen, cx - r1 * 0.15f, cy - r1, r1 * 1.7f, r1 * 2.0f, -48.0f, 96.0f);
        if (level > 0.45f) {
            float r2 = s * 0.36f;
            g.DrawArc(&pen, cx - r2 * 0.25f, cy - r2, r2 * 1.8f, r2 * 2.0f, -48.0f, 96.0f);
        }
    }
}

void DrawCameraIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.085f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.90f, h = s * 0.62f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f + s * 0.06f;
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

void DrawRecordIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.085f));
    float outerR = s * 0.40f;
    g.DrawEllipse(&pen, cx - outerR, cy - outerR, outerR * 2, outerR * 2);
    Gdiplus::SolidBrush fill(col);
    float ir = s * 0.19f;
    g.FillEllipse(&fill, cx - ir, cy - ir, ir * 2, ir * 2);
}

void DrawSteamBigPictureIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.085f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.92f, h = s * 0.62f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f - s * 0.05f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.12f);
    g.DrawLine(&pen, cx - w * 0.22f, y + h + s * 0.14f, cx + w * 0.22f, y + h + s * 0.14f);
    g.DrawLine(&pen, cx, y + h, cx, y + h + s * 0.14f);
    Gdiplus::SolidBrush fill(col);
    float pcy = y + h * 0.5f;
    Gdiplus::PointF tri[3] = {
        { cx - s * 0.09f, pcy - s * 0.12f },
        { cx - s * 0.09f, pcy + s * 0.12f },
        { cx + s * 0.14f, pcy             },
    };
    g.FillPolygon(&fill, tri, 3);
}

void DrawDualPaneIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.085f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.90f, h = s * 0.70f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.13f);
    g.DrawLine(&pen, cx, y, cx, y + h);
    g.DrawLine(&pen, x + w * 0.12f, y + h * 0.34f, cx - w * 0.12f, y + h * 0.34f);
    g.DrawLine(&pen, x + w * 0.12f, y + h * 0.60f, cx - w * 0.18f, y + h * 0.60f);
    g.DrawLine(&pen, cx + w * 0.12f, y + h * 0.34f, x + w * 0.88f, y + h * 0.34f);
    g.DrawLine(&pen, cx + w * 0.12f, y + h * 0.60f, x + w * 0.80f, y + h * 0.60f);
}

void DrawKillGameIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.085f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.86f, h = s * 0.70f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.13f);
    g.DrawLine(&pen, x, y + h * 0.27f, x + w, y + h * 0.27f);
    float xcy = y + h * 0.64f, xr = s * 0.13f;
    g.DrawLine(&pen, cx - xr, xcy - xr, cx + xr, xcy + xr);
    g.DrawLine(&pen, cx + xr, xcy - xr, cx - xr, xcy + xr);
}

void DrawPowerIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.8f, s * 0.09f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    const float r = s * 0.36f;
    g.DrawArc(&pen, cx - r, cy - r + s * 0.04f, r * 2.0f, r * 2.0f, -52.0f, 284.0f);
    g.DrawLine(&pen, cx, cy - r - s * 0.06f, cx, cy + s * 0.02f);
}

void DrawMoonIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.7f, s * 0.085f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    const float r = s * 0.36f;
    g.DrawArc(&pen, cx - r, cy - r, r * 2.0f, r * 2.0f, 38.0f, 232.0f);
    g.DrawArc(&pen, cx - r * 0.52f, cy - r * 1.10f, r * 1.65f, r * 1.65f, 118.0f, -112.0f);
}

void DrawHibernateCleanIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.7f, s * 0.085f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    const float r = s * 0.38f;
    g.DrawEllipse(&pen, cx - r, cy - r, r * 2.0f, r * 2.0f);
    g.DrawLine(&pen, cx, cy - s * 0.16f, cx, cy + s * 0.10f);
    g.DrawLine(&pen, cx - s * 0.11f, cy + s * 0.01f, cx, cy + s * 0.12f);
    g.DrawLine(&pen, cx + s * 0.11f, cy + s * 0.01f, cx, cy + s * 0.12f);
    g.DrawLine(&pen, cx - s * 0.16f, cy + s * 0.21f, cx + s * 0.16f, cy + s * 0.21f);
}

void DrawBackArrowIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.8f, s * 0.09f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float r = s * 0.26f;
    g.DrawLine(&pen, cx + r, cy, cx - r, cy);
    g.DrawLine(&pen, cx - r * 0.15f, cy - r * 0.85f, cx - r, cy);
    g.DrawLine(&pen, cx - r * 0.15f, cy + r * 0.85f, cx - r, cy);
}

void DrawCloseIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.8f, s * 0.095f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    float r = s * 0.28f;
    g.DrawLine(&pen, cx - r, cy - r, cx + r, cy + r);
    g.DrawLine(&pen, cx + r, cy - r, cx - r, cy + r);
}

} // namespace

OverlayWindow::~OverlayWindow() {
    Destroy();
}

bool OverlayWindow::Create(HINSTANCE hInst, OverlayCallbacks cb) {
    m_hInst = hInst;
    m_cb    = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = OVERLAY_WND_CLASS;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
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

void OverlayWindow::EnsureBackbuffer(int w, int h) {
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

void OverlayWindow::ReleaseBackbuffer() {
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

void OverlayWindow::EnsureCachedIcon(int pxSize) {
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

void OverlayWindow::PositionOnActiveMonitor() {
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
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;
    float maxScaleW  = (monW * 0.94f) / OV_LOGICAL_W;
    m_scale = std::min(dpiScale, maxScaleW);
    if (m_scale < 0.68f) m_scale = 0.68f;

    const int w = Si(OV_LOGICAL_W);
    const int h = Si(OV_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + Si(16);
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void OverlayWindow::StartAnimTimer() {
    if (!m_hwnd) return;
    if (!m_animActive) {
        m_animActive = true;
        m_clock.Reset();
        SetTimer(m_hwnd, TIMER_OVERLAY_ANIM, 8, nullptr);
    }
}

void OverlayWindow::EmitHaptic(HapticCue cue) {
    if (m_cb.onHaptic) m_cb.onHaptic(cue);
}

void OverlayWindow::AdjustVolume(float delta01) {
    if (!m_volState.available) return;
    m_volState         = SystemVolumeControl::Step(delta01);
    m_volSpring.target = m_volState.muted ? 0.0f : m_volState.level;
    EmitHaptic(HapticCue::Tick);
    StartAnimTimer();
}

void OverlayWindow::SetVolumeFromMouseX(int mouseX) {
    if (!m_volState.available) return;
    const int w = m_volTrackRect.right - m_volTrackRect.left;
    if (w <= 0) return;
    float t = static_cast<float>(mouseX - m_volTrackRect.left) / static_cast<float>(w);
    t = std::max(0.0f, std::min(1.0f, t));
    m_volState         = SystemVolumeControl::SetLevel(t);
    m_volSpring.target = m_volState.muted ? 0.0f : m_volState.level;
    StartAnimTimer();
}

void OverlayWindow::ToggleMute() {
    if (!m_volState.available) return;
    m_volState         = SystemVolumeControl::ToggleMute();
    m_volSpring.target = m_volState.muted ? 0.0f : m_volState.level;
    EmitHaptic(HapticCue::Tick);
    StartAnimTimer();
}

void OverlayWindow::ShowInternal(Mode startMode) {
    if (!m_hwnd) return;

    const bool wasClosing = m_closing;
    if (!m_visible) {
        PositionOnActiveMonitor();
        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.8f;
    }
    m_visible     = true;
    m_closing     = false;
    m_showTickMs  = GetTickCount64();
    m_mode        = startMode;
    m_selected    = 0;
    m_confirmSel  = 0;
    m_powerSel    = 0;
    m_hoverIdx    = -1;
    m_downIdx     = -1;
    m_volHover    = false;
    m_volDragging = false;

    m_volState = SystemVolumeControl::Query();
    m_volSpring.Snap(m_volState.muted ? 0.0f : m_volState.level);

    m_openSpring.target = 1.0f;
    m_selSpring.Snap(0.0f);
    m_confirmSpring.Snap(0.0f);
    m_powerSpring.Snap(0.0f);
    m_modeSpring.Snap(1.0f);
    m_pressSpring.Snap(1.0f);
    for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].Snap(i == 0 ? 1.0f : 0.0f);
    for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].Snap(i == 0 ? 1.0f : 0.0f);

    RenderLayered();
    if (!wasClosing) {
        ShowWindow(m_hwnd, SW_SHOW);
    }
    ForceForegroundWindow(m_hwnd);

    SetTimer(m_hwnd, TIMER_OVERLAY_CLOCK, 1000, nullptr);
    StartAnimTimer();
}

void OverlayWindow::Show() {
    ShowInternal(Mode::MainMenu);
}

void OverlayWindow::ShowPowerMenu() {
    ShowInternal(Mode::PowerMenu);
}

void OverlayWindow::ShowShutdownConfirm() {
    ShowInternal(Mode::ConfirmShutdown);
}

void OverlayWindow::Hide() {
    if (!m_hwnd || !m_visible || m_closing) return;
    m_closing           = true;
    m_downIdx           = -1;
    m_hoverIdx          = -1;
    m_volDragging       = false;
    m_openSpring.target = 0.0f;
    StartAnimTimer();
}

void OverlayWindow::HideImmediate() {
    if (!m_hwnd || !m_visible) return;
    FinishHide();
}

void OverlayWindow::FinishHide() {
    if (!m_hwnd) return;
    const bool wasVisible = m_visible;
    m_visible     = false;
    m_closing     = false;
    m_animActive  = false;
    m_volDragging = false;
    m_mode        = Mode::MainMenu;
    m_downIdx     = -1;
    m_hoverIdx    = -1;
    KillTimer(m_hwnd, TIMER_OVERLAY_CLOCK);
    KillTimer(m_hwnd, TIMER_OVERLAY_ANIM);
    ShowWindow(m_hwnd, SW_HIDE);
    if (wasVisible && m_cb.onClosed) {
        m_cb.onClosed();
    }
}

void OverlayWindow::SetForegroundTarget(const ForegroundTargetInfo& target) {
    m_target = target;
}

void OverlayWindow::HandleBack() {
    if (!IsVisible()) return;
    EmitHaptic(HapticCue::Tick);
    if (m_mode == Mode::ConfirmShutdown) {
        m_mode     = Mode::PowerMenu;
        m_hoverIdx = -1;
        m_downIdx  = -1;
        m_modeSpring.Snap(0.75f);
        m_modeSpring.target = 1.0f;
        StartAnimTimer();
    } else if (m_mode != Mode::MainMenu) {
        m_mode     = Mode::MainMenu;
        m_hoverIdx = -1;
        m_downIdx  = -1;
        m_modeSpring.Snap(0.75f);
        m_modeSpring.target = 1.0f;
        StartAnimTimer();
    } else {
        Hide();
    }
}

void OverlayWindow::HandleNav(OverlayNavKey key) {
    if (!IsVisible()) return;

    // LB / RB / X work in ANY overlay mode for instant couch volume & mute control!
    if (key == OVNAV_LB) { AdjustVolume(-0.05f); return; }
    if (key == OVNAV_RB) { AdjustVolume(+0.05f); return; }
    if (key == OVNAV_X)  { ToggleMute();         return; }

    if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
        if (key == OVNAV_LEFT || key == OVNAV_RIGHT) {
            m_confirmSel = 1 - m_confirmSel;
            m_confirmSpring.target = static_cast<float>(m_confirmSel);
            EmitHaptic(HapticCue::Tick);
            StartAnimTimer();
        } else if (key == OVNAV_A) {
            if (m_mode == Mode::ConfirmKill) ExecuteConfirmKillAction(m_confirmSel);
            else ExecuteConfirmShutdownAction(m_confirmSel);
        } else if (key == OVNAV_B) {
            HandleBack();
        }
        return;
    }

    if (m_mode == Mode::PowerMenu) {
        if (key == OVNAV_LEFT) {
            m_powerSel = (m_powerSel - 1 + PWR_COUNT) % PWR_COUNT;
            m_powerSpring.target = static_cast<float>(m_powerSel);
            for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].target = (i == m_powerSel) ? 1.0f : 0.0f;
            EmitHaptic(HapticCue::Tick);
            StartAnimTimer();
        } else if (key == OVNAV_RIGHT) {
            m_powerSel = (m_powerSel + 1) % PWR_COUNT;
            m_powerSpring.target = static_cast<float>(m_powerSel);
            for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].target = (i == m_powerSel) ? 1.0f : 0.0f;
            EmitHaptic(HapticCue::Tick);
            StartAnimTimer();
        } else if (key == OVNAV_A) {
            m_pressSpring.value    = 0.93f;
            m_pressSpring.velocity = -0.5f;
            m_pressSpring.target   = 1.0f;
            ExecutePowerAction(m_powerSel);
        } else if (key == OVNAV_B) {
            HandleBack();
        }
        return;
    }

    if (m_mode == Mode::KillUnavailable) {
        if (key == OVNAV_A || key == OVNAV_B) HandleBack();
        return;
    }

    switch (key) {
        case OVNAV_LEFT:
            m_selected = (m_selected - 1 + ACT_COUNT) % ACT_COUNT;
            m_selSpring.target = static_cast<float>(m_selected);
            for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].target = (i == m_selected) ? 1.0f : 0.0f;
            EmitHaptic(HapticCue::Tick);
            StartAnimTimer();
            break;
        case OVNAV_RIGHT:
            m_selected = (m_selected + 1) % ACT_COUNT;
            m_selSpring.target = static_cast<float>(m_selected);
            for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].target = (i == m_selected) ? 1.0f : 0.0f;
            EmitHaptic(HapticCue::Tick);
            StartAnimTimer();
            break;
        case OVNAV_A:
            m_pressSpring.value    = 0.93f;
            m_pressSpring.velocity = -0.5f;
            m_pressSpring.target   = 1.0f;
            ExecuteMainAction(m_selected);
            break;
        case OVNAV_B:
            HandleBack();
            break;
        default:
            break;
    }
}

void OverlayWindow::ExecuteMainAction(int idx) {
    switch (idx) {
        case ACT_SCREENSHOT:
            EmitHaptic(HapticCue::Shutter);
            HideImmediate();
            if (m_cb.onScreenshot) m_cb.onScreenshot();
            break;
        case ACT_RECORD:
            EmitHaptic(HapticCue::DoublePulse);
            HideImmediate();
            if (m_cb.onToggleRecording) m_cb.onToggleRecording();
            break;
        case ACT_STEAM_BP:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onLaunchSteamBigPicture) m_cb.onLaunchSteamBigPicture();
            break;
        case ACT_FILE_MANAGER:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onOpenFileManager) m_cb.onOpenFileManager();
            break;
        case ACT_KILL_GAME:
            m_hoverIdx = -1;
            m_downIdx  = -1;
            if (m_target.killable && m_target.pid != 0) {
                m_mode       = Mode::ConfirmKill;
                m_confirmSel = 0;
                m_confirmSpring.Snap(0.0f);
                EmitHaptic(HapticCue::Warning);
            } else {
                m_mode       = Mode::KillUnavailable;
                m_confirmSel = 0;
                EmitHaptic(HapticCue::Tick);
            }
            m_modeSpring.Snap(0.75f);
            m_modeSpring.target = 1.0f;
            StartAnimTimer();
            break;
        case ACT_POWER:
            EmitHaptic(HapticCue::Confirm);
            m_hoverIdx = -1;
            m_downIdx  = -1;
            m_mode     = Mode::PowerMenu;
            m_powerSel = 0;
            m_powerSpring.Snap(0.0f);
            for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].Snap(i == 0 ? 1.0f : 0.0f);
            m_modeSpring.Snap(0.75f);
            m_modeSpring.target = 1.0f;
            StartAnimTimer();
            break;
        case ACT_CLOSE_OVERLAY:
            EmitHaptic(HapticCue::Tick);
            Hide();
            break;
        default:
            break;
    }
}

void OverlayWindow::ExecuteConfirmKillAction(int idx) {
    if (idx == 1 && m_target.killable && m_target.pid != 0) {
        const DWORD pid = m_target.pid;
        const std::wstring name = !m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle;
        EmitHaptic(HapticCue::Warning);
        HideImmediate();
        if (m_cb.onKillGame) m_cb.onKillGame(pid, name);
    } else {
        HandleBack();
    }
}

void OverlayWindow::ExecutePowerAction(int idx) {
    switch (idx) {
        case PWR_CANCEL:
            HandleBack();
            break;
        case PWR_SLEEP:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onSleep) m_cb.onSleep();
            break;
        case PWR_HIBERNATE:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onHibernate) m_cb.onHibernate();
            break;
        case PWR_SHUTDOWN:
            EmitHaptic(HapticCue::Warning);
            m_mode       = Mode::ConfirmShutdown;
            m_confirmSel = 0;
            m_confirmSpring.Snap(0.0f);
            m_hoverIdx   = -1;
            m_downIdx    = -1;
            m_modeSpring.Snap(0.75f);
            m_modeSpring.target = 1.0f;
            StartAnimTimer();
            break;
        default:
            break;
    }
}

void OverlayWindow::ExecuteConfirmShutdownAction(int idx) {
    if (idx == 1) {
        EmitHaptic(HapticCue::Warning);
        HideImmediate();
        if (m_cb.onShutdown) m_cb.onShutdown();
    } else {
        HandleBack();
    }
}

int OverlayWindow::HitTestButton(int x, int y) const {
    POINT pt{x, y};
    if (m_mode == Mode::MainMenu) {
        for (int i = 0; i < ACT_COUNT; ++i) {
            if (PtInRect(&m_tileRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::PowerMenu) {
        for (int i = 0; i < PWR_COUNT; ++i) {
            if (PtInRect(&m_powerRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
        for (int i = 0; i < 2; ++i) {
            if (PtInRect(&m_confirmRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::KillUnavailable) {
        if (PtInRect(&m_confirmRects[0], pt)) return 0;
    }
    return -1;
}

void OverlayWindow::OnAnimTick() {
    if (!m_hwnd || !m_visible) return;
    const float dt = m_clock.Tick();

    bool moving = false;
    if (m_closing) {
        moving |= m_openSpring.Step(dt, 0.18f, 0.96f);
        if (m_openSpring.value <= 0.025f) {
            FinishHide();
            return;
        }
    } else {
        moving |= m_openSpring.Step(dt, 0.34f, 0.78f);
    }

    moving |= m_selSpring.Step(dt, 0.23f, 0.78f);
    moving |= m_confirmSpring.Step(dt, 0.23f, 0.78f);
    moving |= m_powerSpring.Step(dt, 0.23f, 0.78f);
    moving |= m_modeSpring.Step(dt, 0.27f, 0.82f);
    moving |= m_pressSpring.Step(dt, 0.19f, 0.72f);
    moving |= m_volSpring.Step(dt, 0.20f, 0.84f);

    for (int i = 0; i < ACT_COUNT; ++i) moving |= m_tileFocus[i].Step(dt, 0.21f, 0.86f);
    for (int i = 0; i < PWR_COUNT; ++i) moving |= m_powerFocus[i].Step(dt, 0.21f, 0.86f);

    RenderLayered();

    if (!moving && !m_closing) {
        KillTimer(m_hwnd, TIMER_OVERLAY_ANIM);
        m_animActive = false;
    }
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
        case WM_ACTIVATE:
            // Smooth macOS Spotlight-style auto-dismiss when clicking outside after brief grace period
            if (LOWORD(wParam) == WA_INACTIVE && IsVisible() && !m_volDragging) {
                if (GetTickCount64() - m_showTickMs >= 320) {
                    Hide();
                }
            }
            return 0;

        case WM_KEYDOWN:
            switch (wParam) {
                case VK_LEFT:        HandleNav(OVNAV_LEFT);  return 0;
                case VK_RIGHT:       HandleNav(OVNAV_RIGHT); return 0;
                case VK_RETURN:
                case VK_SPACE:       HandleNav(OVNAV_A);     return 0;
                case VK_ESCAPE:
                case VK_BACK:        HandleBack();           return 0;
                case VK_OEM_MINUS:
                case VK_SUBTRACT:
                case VK_VOLUME_DOWN: AdjustVolume(-0.05f);   return 0;
                case VK_OEM_PLUS:
                case VK_ADD:
                case VK_VOLUME_UP:   AdjustVolume(+0.05f);   return 0;
                case VK_VOLUME_MUTE:
                case 'M':            ToggleMute();           return 0;
            }
            break;

        case WM_MOUSEWHEEL: {
            if (IsVisible() && m_volState.available) {
                short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                AdjustVolume(delta > 0 ? +0.05f : -0.05f);
            }
            return 0;
        }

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
            const int mx = static_cast<short>(LOWORD(lParam));
            const int my = static_cast<short>(HIWORD(lParam));

            if (m_volDragging) {
                SetVolumeFromMouseX(mx);
                return 0;
            }

            POINT pt{mx, my};
            bool vh = m_volState.available && (PtInRect(&m_volMuteRect, pt) || PtInRect(&m_volTrackRect, pt));
            if (vh != m_volHover) {
                m_volHover = vh;
                RenderLayered();
            }

            int idx = HitTestButton(mx, my);
            if (idx != m_hoverIdx) {
                m_hoverIdx = idx;
                if (idx >= 0) {
                    if (m_mode == Mode::MainMenu) {
                        m_selected = idx;
                        m_selSpring.target = static_cast<float>(idx);
                        for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].target = (i == m_selected) ? 1.0f : 0.0f;
                    } else if (m_mode == Mode::PowerMenu) {
                        m_powerSel = idx;
                        m_powerSpring.target = static_cast<float>(idx);
                        for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].target = (i == m_powerSel) ? 1.0f : 0.0f;
                    } else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
                        m_confirmSel = idx;
                        m_confirmSpring.target = static_cast<float>(idx);
                    }
                    StartAnimTimer();
                } else {
                    RenderLayered();
                }
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hoverIdx != -1 || m_volHover) {
                m_hoverIdx = -1;
                m_volHover = false;
                if (IsVisible()) RenderLayered();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            if (!IsVisible()) return 0;
            const int mx = static_cast<short>(LOWORD(lParam));
            const int my = static_cast<short>(HIWORD(lParam));
            POINT pt{mx, my};

            if (m_volState.available && PtInRect(&m_volMuteRect, pt)) {
                ToggleMute();
                return 0;
            }
            if (m_volState.available && PtInRect(&m_volTrackRect, pt)) {
                m_volDragging = true;
                SetCapture(m_hwnd);
                SetVolumeFromMouseX(mx);
                return 0;
            }

            int idx = HitTestButton(mx, my);
            m_downIdx = idx;
            if (idx >= 0) {
                if (m_mode == Mode::MainMenu) {
                    m_selected = idx;
                    m_selSpring.target = static_cast<float>(idx);
                    for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].target = (i == m_selected) ? 1.0f : 0.0f;
                } else if (m_mode == Mode::PowerMenu) {
                    m_powerSel = idx;
                    m_powerSpring.target = static_cast<float>(idx);
                    for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].target = (i == m_powerSel) ? 1.0f : 0.0f;
                } else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
                    m_confirmSel = idx;
                    m_confirmSpring.target = static_cast<float>(idx);
                }
                m_pressSpring.target = 0.94f;
                SetCapture(m_hwnd);
                StartAnimTimer();
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (m_volDragging) {
                m_volDragging = false;
                if (GetCapture() == m_hwnd) ReleaseCapture();
                return 0;
            }
            int down = m_downIdx;
            m_downIdx = -1;
            m_pressSpring.target = 1.0f;
            if (GetCapture() == m_hwnd) ReleaseCapture();
            int up = HitTestButton(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (IsVisible() && down >= 0 && down == up) {
                if (m_mode == Mode::MainMenu) ExecuteMainAction(up);
                else if (m_mode == Mode::PowerMenu) ExecutePowerAction(up);
                else if (m_mode == Mode::ConfirmKill) ExecuteConfirmKillAction(up);
                else if (m_mode == Mode::ConfirmShutdown) ExecuteConfirmShutdownAction(up);
                else HandleBack();
            } else if (m_visible) {
                StartAnimTimer();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            HandleBack();
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(m_hwnd, &pt);
                bool hand = HitTestButton(pt.x, pt.y) >= 0 ||
                            (m_volState.available && (PtInRect(&m_volMuteRect, pt) || PtInRect(&m_volTrackRect, pt)));
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_TIMER:
            if (wParam == TIMER_OVERLAY_CLOCK) {
                if (m_visible) RenderLayered();
                return 0;
            }
            if (wParam == TIMER_OVERLAY_ANIM) {
                OnAnimTick();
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

    EnsureBackbuffer(W, H);
    if (!m_memDC || !m_hBmp) return;

    HDC hScreen = GetDC(nullptr);

    const float openP = m_openSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, openP * 1.18f));
    const auto& sh    = GfxUtil::Shared();

    {
        Gdiplus::Graphics g(m_memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float px = S(OV_PAD);
        const float py = S(OV_PAD);
        const float pw = S(OV_PANEL_W);
        const float ph = S(OV_PANEL_H);
        const float pr = S(24);

        const float panelScale = 0.91f + 0.09f * openP;
        const float slideY     = (1.0f - openP) * -S(22.0f);
        const float pivotX     = px + pw * 0.5f;
        const float pivotY     = py + ph * 0.25f;

        g.TranslateTransform(pivotX, pivotY + slideY);
        g.ScaleTransform(panelScale, panelScale);
        g.TranslateTransform(-pivotX, -pivotY);

        // Crisp 3-pass soft ambient + contact drop shadow (faster & cleaner than 5-pass)
        for (int i = 3; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 4.6f);
            float yOff   = S(static_cast<float>(i) * 2.1f);
            BYTE  sa     = static_cast<BYTE>(16 + (4 - i) * 11);
            Gdiplus::SolidBrush shB(Gdiplus::Color(sa, 0, 0, 0));
            OvFillRoundRect(g, shB, px - spread * 0.5f, py - spread * 0.15f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.35f);
        }

        // Vertical dark surface luminance gradient + specular top glass rim
        Gdiplus::LinearGradientBrush bgGrad(
            Gdiplus::PointF(px, py), Gdiplus::PointF(px, py + ph), OV_BG_TOP, OV_BG_BOT);
        OvFillRoundRect(g, bgGrad, px, py, pw, ph, pr);

        const bool isDangerMode = (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown);
        Gdiplus::Pen borderPen(isDangerMode ? OV_RED : OV_BORDER, S(1.1f));
        OvDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        if (!isDangerMode) {
            Gdiplus::LinearGradientBrush rimGrad(
                Gdiplus::PointF(px, py), Gdiplus::PointF(px, py + ph * 0.5f), OV_RIM_TOP, OV_RIM_BOT);
            Gdiplus::Pen rimPen(&rimGrad, S(1.0f));
            OvDrawRoundRect(g, rimPen, px + S(1.0f), py + S(1.0f), pw - S(2.0f), ph - S(2.0f), pr - S(1.0f));
        }

        Gdiplus::Font fTitle(&sh.uiFamily, S(17.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fClock(&sh.uiFamily, S(24.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fDate (&sh.uiFamily, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fVol  (&sh.uiFamily, S(12.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fTile (&sh.uiFamily, S(14.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBtn  (&sh.uiFamily, S(15.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

        Gdiplus::SolidBrush priBrush(OV_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(OV_TEXT_SEC);
        Gdiplus::SolidBrush redBrush(OV_RED);

        const float padX = S(22);

        // ====================================================================
        // Clean Top Strip: Title (left) | Apple Volume Pill (center-right) | Clock (right)
        // ====================================================================
        const float hdrH = S(62);
        if (m_mode == Mode::ConfirmKill) {
            std::wstring target = !m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle;
            std::wstring heading = L"结束进程：" + target;
            g.DrawString(heading.c_str(), -1, &fTitle,
                         Gdiplus::RectF(px + padX, py, pw - S(460), hdrH), &sh.sfLeft, &redBrush);
        } else if (m_mode == Mode::ConfirmShutdown) {
            g.DrawString(L"确认关闭电脑", -1, &fTitle,
                         Gdiplus::RectF(px + padX, py, pw - S(460), hdrH), &sh.sfLeft, &redBrush);
        } else if (m_mode == Mode::PowerMenu) {
            DrawPowerIcon(g, px + padX + S(12), py + hdrH * 0.5f, S(24), OV_GREEN);
            g.DrawString(L"电源", -1, &fTitle,
                         Gdiplus::RectF(px + padX + S(36), py, S(220), hdrH), &sh.sfLeft, &priBrush);
        } else if (m_mode == Mode::KillUnavailable) {
            g.DrawString(L"当前无可结束的游戏进程", -1, &fTitle,
                         Gdiplus::RectF(px + padX, py, pw - S(460), hdrH), &sh.sfLeft, &priBrush);
        } else {
            const float iconS = S(28);
            EnsureCachedIcon(std::max(16, static_cast<int>(iconS + 0.5f)));
            if (m_iconBmp) {
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(static_cast<Gdiplus::Bitmap*>(m_iconBmp),
                            px + padX, py + (hdrH - iconS) * 0.5f, iconS, iconS);
            }
            g.DrawString(L"Xbox 浮层", -1, &fTitle,
                         Gdiplus::RectF(px + padX + S(38), py, S(220), hdrH), &sh.sfLeft, &priBrush);
        }

        // Apple Control Center minimalist live system volume pill
        if (m_volState.available) {
            const float vpW = S(194);
            const float vpH = S(32);
            const float vpX = px + pw - padX - S(226) - vpW;
            const float vpY = py + (hdrH - vpH) * 0.5f;

            Gdiplus::SolidBrush vbg(OV_VOL_PILL_BG);
            OvFillRoundRect(g, vbg, vpX, vpY, vpW, vpH, vpH * 0.5f);
            Gdiplus::Pen vbd((m_volHover || m_volDragging) ? OV_GREEN : OV_BORDER, S(1.0f));
            OvDrawRoundRect(g, vbd, vpX, vpY, vpW, vpH, vpH * 0.5f);

            // Speaker mute hit target
            m_volMuteRect = { static_cast<LONG>(vpX), static_cast<LONG>(vpY),
                              static_cast<LONG>(vpX + S(36)), static_cast<LONG>(vpY + vpH) };
            DrawSpeakerIcon(g, vpX + S(19), vpY + vpH * 0.5f, S(17), m_volState.level, m_volState.muted,
                            m_volState.muted ? OV_RED : OV_GREEN);

            // Sleek spring-animated volume slider bar
            const float trX = vpX + S(38);
            const float trW = S(106);
            const float trH = S(6);
            const float trY = vpY + (vpH - trH) * 0.5f;
            m_volTrackRect = { static_cast<LONG>(trX - S(4)), static_cast<LONG>(vpY),
                               static_cast<LONG>(trX + trW + S(4)), static_cast<LONG>(vpY + vpH) };

            Gdiplus::SolidBrush trBg(OV_VOL_TRACK);
            OvFillRoundRect(g, trBg, trX, trY, trW, trH, trH * 0.5f);

            const float fillFrac = std::max(0.0f, std::min(1.0f, m_volSpring.value));
            if (fillFrac > 0.01f) {
                Gdiplus::SolidBrush trFg(m_volState.muted ? OV_TEXT_SEC : OV_GREEN);
                OvFillRoundRect(g, trFg, trX, trY, std::max(trH, trW * fillFrac), trH, trH * 0.5f);
            }

            wchar_t pct[12]{};
            int pctVal = m_volState.muted ? 0 : static_cast<int>(std::round(m_volState.level * 100.0f));
            swprintf(pct, std::size(pct), L"%d%%", pctVal);
            g.DrawString(pct, -1, &fVol,
                         Gdiplus::RectF(trX + trW + S(4), vpY, S(38), vpH),
                         &sh.sfRight, m_volState.muted ? &secBrush : &priBrush);
        } else {
            m_volMuteRect  = {0, 0, 0, 0};
            m_volTrackRect = {0, 0, 0, 0};
        }

        // Large legible clock + date
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t timeStr[16]{};
        swprintf(timeStr, std::size(timeStr), L"%02u:%02u", st.wHour, st.wMinute);
        wchar_t dateStr[32]{};
        swprintf(dateStr, std::size(dateStr), L"%u月%u日 %ls", st.wMonth, st.wDay, WeekdayNameZh(st.wDayOfWeek));

        g.DrawString(dateStr, -1, &fDate,
                     Gdiplus::RectF(px + pw - padX - S(212), py + S(2), S(118), hdrH), &sh.sfRight, &secBrush);
        g.DrawString(timeStr, -1, &fClock,
                     Gdiplus::RectF(px + pw - padX - S(86), py, S(86), hdrH), &sh.sfRight, &priBrush);

        Gdiplus::Pen divPen(OV_DIVIDER, S(1.0f));
        g.DrawLine(&divPen, px + padX, py + hdrH, px + pw - padX, py + hdrH);

        // ====================================================================
        // Clean Action Tiles Area with Liquid Gliding Selection Pill
        // ====================================================================
        const float innerX = px + padX;
        const float innerW = pw - padX * 2.0f;
        const float bodyY  = py + hdrH + S(14);
        const float bodyH  = S(86);

        const float modeScale = 0.94f + 0.06f * m_modeSpring.value;
        Gdiplus::GraphicsState bodyState = g.Save();
        g.TranslateTransform(innerX + innerW * 0.5f, bodyY + bodyH * 0.5f);
        g.ScaleTransform(modeScale, modeScale);
        g.TranslateTransform(-(innerX + innerW * 0.5f), -(bodyY + bodyH * 0.5f));

        if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
            const float gap  = S(14);
            const float btnW = (innerW - gap) * 0.5f;
            const float selT = std::max(0.0f, std::min(1.0f, m_confirmSpring.value));

            for (int i = 0; i < 2; ++i) {
                const float bx = innerX + i * (btnW + gap);
                m_confirmRects[i] = { static_cast<LONG>(bx), static_cast<LONG>(bodyY),
                                      static_cast<LONG>(bx + btnW), static_cast<LONG>(bodyY + bodyH) };
                Gdiplus::SolidBrush bb(i == 1 ? OV_RED_BG : OV_TILE_BG);
                OvFillRoundRect(g, bb, bx, bodyY, btnW, bodyH, S(15));
                Gdiplus::Pen bp(i == 1 ? Gdiplus::Color(110, 232, 74, 74) : OV_BORDER, S(1.0f));
                OvDrawRoundRect(g, bp, bx, bodyY, btnW, bodyH, S(15));
            }

            const float pillX = innerX + m_confirmSpring.value * (btnW + gap);
            const float ps    = m_pressSpring.value;
            const float pwP   = btnW * ps;
            const float phP   = bodyH * ps;
            const float pxP   = pillX + (btnW - pwP) * 0.5f;
            const float pyP   = bodyY + (bodyH - phP) * 0.5f;

            Gdiplus::Color pillFill = OvLerpColor(OV_TILE_SEL, OV_RED, selT);
            Gdiplus::Color pillEdge = OvLerpColor(OV_GREEN,    OV_RED, selT);
            Gdiplus::SolidBrush pb(pillFill);
            OvFillRoundRect(g, pb, pxP, pyP, pwP, phP, S(15));
            Gdiplus::Pen pp(pillEdge, S(2.0f));
            OvDrawRoundRect(g, pp, pxP, pyP, pwP, phP, S(15));

            const wchar_t* confirmLbl = (m_mode == Mode::ConfirmShutdown) ? L"确认关机" : L"确认结束";
            for (int i = 0; i < 2; ++i) {
                const float bx = innerX + i * (btnW + gap);
                const bool sel = (i == m_confirmSel);
                g.DrawString(i == 1 ? confirmLbl : L"取消", -1, &fBtn,
                             Gdiplus::RectF(bx, bodyY, btnW, bodyH), &sh.sfCenter,
                             (sel || i == 1) ? &priBrush : &secBrush);
            }
        } else if (m_mode == Mode::PowerMenu) {
            const float gap   = S(12);
            const float tileW = (innerW - gap * static_cast<float>(PWR_COUNT - 1)) / static_cast<float>(PWR_COUNT);
            const float tileR = S(15);

            const wchar_t* pLabels[PWR_COUNT] = { L"取消", L"睡眠", L"休眠", L"关机" };

            for (int i = 0; i < PWR_COUNT; ++i) {
                const float tx = innerX + i * (tileW + gap);
                m_powerRects[i] = { static_cast<LONG>(tx), static_cast<LONG>(bodyY),
                                    static_cast<LONG>(tx + tileW), static_cast<LONG>(bodyY + bodyH) };
                Gdiplus::SolidBrush tb(i == PWR_SHUTDOWN ? Gdiplus::Color(255, 38, 24, 26) : OV_TILE_BG);
                OvFillRoundRect(g, tb, tx, bodyY, tileW, bodyH, tileR);
                Gdiplus::Pen bp(i == PWR_SHUTDOWN ? Gdiplus::Color(115, 232, 74, 74) : OV_BORDER, S(1.0f));
                OvDrawRoundRect(g, bp, tx, bodyY, tileW, bodyH, tileR);
            }

            {
                const float rawX  = innerX + m_powerSpring.value * (tileW + gap);
                const float redT  = std::max(0.0f, std::min(1.0f, m_powerSpring.value - 2.0f));
                const float ps    = m_pressSpring.value;
                const float gw    = tileW * ps;
                const float gh    = bodyH * ps;
                const float gx    = rawX + (tileW - gw) * 0.5f;
                const float gy    = bodyY + (bodyH - gh) * 0.5f;

                Gdiplus::Color haloCol = OvLerpColor(Gdiplus::Color(36, 34, 197, 94),
                                                     Gdiplus::Color(44, 232, 74, 74), redT);
                Gdiplus::SolidBrush halo(haloCol);
                OvFillRoundRect(g, halo, gx - S(2.5f), gy - S(2.5f), gw + S(5.0f), gh + S(5.0f), tileR + S(2.0f));

                Gdiplus::SolidBrush pb(OvLerpColor(OV_TILE_SEL, OV_RED_BG, redT));
                OvFillRoundRect(g, pb, gx, gy, gw, gh, tileR);
                Gdiplus::Pen pp(OvLerpColor(OV_GREEN, OV_RED, redT), S(2.0f));
                OvDrawRoundRect(g, pp, gx, gy, gw, gh, tileR);
            }

            for (int i = 0; i < PWR_COUNT; ++i) {
                const float tx    = innerX + i * (tileW + gap);
                const float focus = std::max(0.0f, std::min(1.0f, m_powerFocus[i].value));
                const float liftY = -S(1.8f) * focus;
                const float scale = (i == m_powerSel) ? m_pressSpring.value : 1.0f;

                Gdiplus::GraphicsState ts = g.Save();
                const float tcx = tx + tileW * 0.5f;
                const float tcy = bodyY + bodyH * 0.5f;
                g.TranslateTransform(tcx, tcy + liftY);
                g.ScaleTransform(scale, scale);
                g.TranslateTransform(-tcx, -tcy);

                Gdiplus::Color accent  = (i == PWR_SHUTDOWN) ? OV_RED : OV_GREEN;
                Gdiplus::Color baseCol = (i == PWR_SHUTDOWN) ? Gdiplus::Color(255, 204, 108, 108) : OV_TEXT_SEC;
                Gdiplus::Color iconCol = OvLerpColor(baseCol, accent, focus);

                const float icx = tx + tileW * 0.5f;
                const float icy = bodyY + S(32);
                const float ics = S(26);
                switch (i) {
                    case PWR_CANCEL:    DrawBackArrowIcon     (g, icx, icy, ics, iconCol); break;
                    case PWR_SLEEP:     DrawMoonIcon          (g, icx, icy, ics, iconCol); break;
                    case PWR_HIBERNATE: DrawHibernateCleanIcon(g, icx, icy, ics, iconCol); break;
                    case PWR_SHUTDOWN:  DrawPowerIcon         (g, icx, icy, ics, iconCol); break;
                }

                Gdiplus::SolidBrush lblBrush(OvLerpColor(OV_TEXT_SEC, OV_TEXT_PRI, focus));
                g.DrawString(pLabels[i], -1, &fBtn,
                             Gdiplus::RectF(tx + S(6), bodyY + S(53), tileW - S(12), S(24)),
                             &sh.sfCenter, &lblBrush);
                g.Restore(ts);
            }
        } else if (m_mode == Mode::KillUnavailable) {
            const float btnW = S(220);
            const float bx   = innerX + (innerW - btnW) * 0.5f;
            const float by   = bodyY + S(15);
            const float bh   = S(54);
            m_confirmRects[0] = { static_cast<LONG>(bx), static_cast<LONG>(by),
                                  static_cast<LONG>(bx + btnW), static_cast<LONG>(by + bh) };
            m_confirmRects[1] = {0, 0, 0, 0};
            Gdiplus::SolidBrush bb(OV_TILE_SEL);
            OvFillRoundRect(g, bb, bx, by, btnW, bh, S(15));
            Gdiplus::Pen bp(OV_GREEN, S(1.8f));
            OvDrawRoundRect(g, bp, bx, by, btnW, bh, S(15));
            g.DrawString(L"返回", -1, &fBtn, Gdiplus::RectF(bx, by, btnW, bh), &sh.sfCenter, &priBrush);
        } else {
            const float gap   = S(10);
            const float tileW = (innerW - gap * static_cast<float>(ACT_COUNT - 1)) / static_cast<float>(ACT_COUNT);
            const float tileR = S(15);

            const wchar_t* labels[ACT_COUNT] = {
                L"截图",
                L"录屏",
                L"Steam 大屏幕",
                L"文件管理",
                L"结束游戏",
                L"电源",
                L"关闭浮窗"
            };

            for (int i = 0; i < ACT_COUNT; ++i) {
                const float tx = innerX + i * (tileW + gap);
                m_tileRects[i] = { static_cast<LONG>(tx), static_cast<LONG>(bodyY),
                                   static_cast<LONG>(tx + tileW), static_cast<LONG>(bodyY + bodyH) };
                Gdiplus::SolidBrush tb(OV_TILE_BG);
                OvFillRoundRect(g, tb, tx, bodyY, tileW, bodyH, tileR);
                Gdiplus::Pen bp(OV_BORDER, S(1.0f));
                OvDrawRoundRect(g, bp, tx, bodyY, tileW, bodyH, tileR);
            }

            {
                const float rawX  = innerX + m_selSpring.value * (tileW + gap);
                const float ps    = m_pressSpring.value;
                const float glowW = tileW * ps;
                const float glowH = bodyH * ps;
                const float gx    = rawX + (tileW - glowW) * 0.5f;
                const float gy    = bodyY + (bodyH - glowH) * 0.5f;

                Gdiplus::SolidBrush halo(Gdiplus::Color(38, 34, 197, 94));
                OvFillRoundRect(g, halo, gx - S(2.5f), gy - S(2.5f),
                                glowW + S(5.0f), glowH + S(5.0f), tileR + S(2.0f));

                Gdiplus::LinearGradientBrush pillGrad(
                    Gdiplus::PointF(gx, gy), Gdiplus::PointF(gx, gy + glowH),
                    Gdiplus::Color(255, 30, 54, 38), OV_TILE_SEL);
                OvFillRoundRect(g, pillGrad, gx, gy, glowW, glowH, tileR);

                Gdiplus::Pen pillP(OV_GREEN, S(2.0f));
                OvDrawRoundRect(g, pillP, gx, gy, glowW, glowH, tileR);
            }

            for (int i = 0; i < ACT_COUNT; ++i) {
                const float tx    = innerX + i * (tileW + gap);
                const float focus = std::max(0.0f, std::min(1.0f, m_tileFocus[i].value));
                const float liftY = -S(1.8f) * focus;
                const float scale = (i == m_selected) ? m_pressSpring.value : 1.0f;

                Gdiplus::GraphicsState ts = g.Save();
                const float tcx = tx + tileW * 0.5f;
                const float tcy = bodyY + bodyH * 0.5f;
                g.TranslateTransform(tcx, tcy + liftY);
                g.ScaleTransform(scale, scale);
                g.TranslateTransform(-tcx, -tcy);

                Gdiplus::Color iconCol = OvLerpColor(OV_TEXT_SEC, OV_GREEN, focus);
                const float icx = tx + tileW * 0.5f;
                const float icy = bodyY + S(32);
                const float ics = S(25);
                switch (i) {
                    case ACT_SCREENSHOT:    DrawCameraIcon         (g, icx, icy, ics, iconCol); break;
                    case ACT_RECORD:        DrawRecordIcon         (g, icx, icy, ics, iconCol); break;
                    case ACT_STEAM_BP:      DrawSteamBigPictureIcon(g, icx, icy, ics, iconCol); break;
                    case ACT_FILE_MANAGER:  DrawDualPaneIcon       (g, icx, icy, ics, iconCol); break;
                    case ACT_KILL_GAME:     DrawKillGameIcon       (g, icx, icy, ics, iconCol); break;
                    case ACT_POWER:         DrawPowerIcon          (g, icx, icy, ics, iconCol); break;
                    case ACT_CLOSE_OVERLAY: DrawCloseIcon          (g, icx, icy, ics, iconCol); break;
                }

                Gdiplus::SolidBrush lblBrush(OvLerpColor(OV_TEXT_SEC, OV_TEXT_PRI, focus));
                g.DrawString(labels[i], -1, &fTile,
                             Gdiplus::RectF(tx + S(4), bodyY + S(53), tileW - S(8), S(24)),
                             &sh.sfCenter, &lblBrush);

                g.Restore(ts);
            }
        }

        g.Restore(bodyState);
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

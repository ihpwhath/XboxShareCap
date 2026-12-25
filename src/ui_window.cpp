#include "ui_window.h"

#include <dwmapi.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

namespace {

constexpr float LOGICAL_W           = 424.0f;
constexpr float LOGICAL_H_COLLAPSED = 454.0f;
constexpr float LOGICAL_H_EXPANDED  = 526.0f;
constexpr wchar_t SETTINGS_WND_CLASS[] = L"XboxShareCap_MinimalSettingsWnd";

constexpr DWORD DWMWA_IMMERSIVE_DARK_MODE_VAL = 20;
constexpr DWORD DWMWA_WINDOW_CORNER_PREF_VAL  = 33;
constexpr DWORD DWMWA_BORDER_COLOR_VAL        = 34;
constexpr DWORD DWMWCP_ROUND_VAL              = 2;

// Apple-grade Neutral Dark Material + Xbox Green Palette
const Gdiplus::Color COL_BG_TOP      (255,  20,  22,  25);
const Gdiplus::Color COL_BG_BOT      (255,  14,  15,  18);
const Gdiplus::Color COL_CARD_TOP    (255,  29,  31,  36);
const Gdiplus::Color COL_CARD_BOT    (255,  23,  25,  29);
const Gdiplus::Color COL_CARD_HOVER  (255,  36,  39,  45);
const Gdiplus::Color COL_TRACK_BG    (255,  15,  16,  19);
const Gdiplus::Color COL_BORDER      (255,  46,  50,  57);
const Gdiplus::Color COL_RIM_TOP     ( 26, 255, 255, 255);
const Gdiplus::Color COL_DIVIDER     ( 22, 255, 255, 255);

const Gdiplus::Color COL_TEXT_PRI    (255, 246, 247, 250);
const Gdiplus::Color COL_TEXT_SEC    (255, 154, 160, 170);
const Gdiplus::Color COL_TEXT_MUTED  (255, 108, 114, 124);

const Gdiplus::Color COL_GREEN       (255,  34, 197,  94);
const Gdiplus::Color COL_GREEN_XBOX  (255,  16, 124,  16);
const Gdiplus::Color COL_GREEN_HOVER (255,  24, 148,  24);
const Gdiplus::Color COL_GREEN_BG    ( 38,  34, 197,  94);

const Gdiplus::Color COL_RED         (255, 232,  76,  76);
const Gdiplus::Color COL_RED_BG      ( 44, 232,  76,  76);

const Gdiplus::Color COL_BTN_TONAL   (255,  32,  35,  41);
const Gdiplus::Color COL_BTN_HOVER   (255,  44,  48,  55);
const Gdiplus::Color COL_TRACK_OFF   (255,  54,  59,  68);

void AddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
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

void FillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& brush,
                   float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, x, y, w, h, r);
    g.FillPath(&brush, &p);
}

void DrawRoundRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen,
                   float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    AddRoundRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

void DrawAppleCard(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                   const Gdiplus::Color& borderCol, float borderW) {
    Gdiplus::LinearGradientBrush grad(
        Gdiplus::PointF(x, y), Gdiplus::PointF(x, y + h), COL_CARD_TOP, COL_CARD_BOT);
    FillRoundRect(g, grad, x, y, w, h, r);
    Gdiplus::Pen bp(borderCol, borderW);
    DrawRoundRect(g, bp, x, y, w, h, r);
    Gdiplus::Pen rim(COL_RIM_TOP, 1.0f);
    g.DrawLine(&rim, x + r, y + 1.0f, x + w - r, y + 1.0f);
}

Gdiplus::Color LerpColor(const Gdiplus::Color& a, const Gdiplus::Color& b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    auto mix = [&](BYTE c1, BYTE c2) -> BYTE {
        return static_cast<BYTE>(c1 + (c2 - c1) * t + 0.5f);
    };
    return Gdiplus::Color(mix(a.GetA(), b.GetA()),
                          mix(a.GetR(), b.GetR()),
                          mix(a.GetG(), b.GetG()),
                          mix(a.GetB(), b.GetB()));
}

UINT QueryWindowDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE hUser = GetModuleHandleW(L"user32.dll");
    if (hUser) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(hUser, "GetDpiForWindow"));
        if (fn) {
            UINT d = fn(hwnd);
            if (d >= 72) return d;
        }
    }
    HDC hdc = GetDC(hwnd);
    UINT d = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return d >= 72 ? d : 96;
}

void DrawControllerGlyph(Gdiplus::Graphics& g, float cx, float cy, float size, const Gdiplus::Color& stroke) {
    Gdiplus::Pen pen(stroke, std::max(1.5f, size * 0.072f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);

    const float w = size;
    const float h = size * 0.66f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;

    Gdiplus::GraphicsPath body;
    body.AddArc(x, y, h * 0.68f, h * 0.72f, 155.0f, 115.0f);
    body.AddLine(x + w * 0.28f, y, x + w * 0.72f, y);
    body.AddArc(x + w - h * 0.68f, y, h * 0.68f, h * 0.72f, 270.0f, 115.0f);
    body.AddBezier(
        Gdiplus::PointF(x + w * 0.99f, y + h * 0.56f),
        Gdiplus::PointF(x + w * 0.96f, y + h * 1.05f),
        Gdiplus::PointF(x + w * 0.76f, y + h * 1.02f),
        Gdiplus::PointF(x + w * 0.67f, y + h * 0.76f));
    body.AddLine(x + w * 0.67f, y + h * 0.76f, x + w * 0.33f, y + h * 0.76f);
    body.AddBezier(
        Gdiplus::PointF(x + w * 0.33f, y + h * 0.76f),
        Gdiplus::PointF(x + w * 0.24f, y + h * 1.02f),
        Gdiplus::PointF(x + w * 0.04f, y + h * 1.05f),
        Gdiplus::PointF(x + w * 0.01f, y + h * 0.56f));
    body.CloseFigure();
    g.DrawPath(&pen, &body);

    float dx = x + w * 0.28f, dy = y + h * 0.42f, arm = size * 0.085f;
    g.DrawLine(&pen, dx - arm, dy, dx + arm, dy);
    g.DrawLine(&pen, dx, dy - arm, dx, dy + arm);

    Gdiplus::SolidBrush dot(stroke);
    float rx = x + w * 0.73f, ry = y + h * 0.40f, dr = size * 0.036f, sp = size * 0.075f;
    g.FillEllipse(&dot, rx - dr,      ry - sp - dr, dr * 2, dr * 2);
    g.FillEllipse(&dot, rx - dr,      ry + sp - dr, dr * 2, dr * 2);
    g.FillEllipse(&dot, rx - sp - dr, ry - dr,      dr * 2, dr * 2);
    g.FillEllipse(&dot, rx + sp - dr, ry - dr,      dr * 2, dr * 2);
}

// iOS UISwitch with velocity-driven tactile knob stretch & soft shadow
void DrawIosToggleSwitch(Gdiplus::Graphics& g, float x, float y, float w, float h,
                         float t, float velocity, bool pressed) {
    const float tc = std::max(0.0f, std::min(1.0f, t));
    Gdiplus::Color trackCol = LerpColor(COL_TRACK_OFF, COL_GREEN, tc);
    Gdiplus::SolidBrush trackBrush(trackCol);
    FillRoundRect(g, trackBrush, x, y, w, h, h * 0.5f);

    const float pad     = h * 0.12f;
    const float knobH   = h - pad * 2.0f;
    const float stretch = std::min(knobH * 0.28f,
                                   (pressed ? knobH * 0.22f : 0.0f) + std::fabs(velocity) * knobH * 0.045f);
    const float knobW   = knobH + stretch;
    const float travel  = (w - pad * 2.0f - knobW);
    const float kx      = x + pad + travel * tc;
    const float ky      = y + pad;

    // Subtle knob contact shadow
    Gdiplus::SolidBrush sh(Gdiplus::Color(55, 0, 0, 0));
    FillRoundRect(g, sh, kx, ky + 1.2f, knobW, knobH, knobH * 0.5f);

    Gdiplus::SolidBrush knob(Gdiplus::Color(255, 255, 255, 255));
    FillRoundRect(g, knob, kx, ky, knobW, knobH, knobH * 0.5f);
}

// Smoothly rotating chevron (0 = down, 1 = up)
void DrawRotatingChevron(Gdiplus::Graphics& g, float cx, float cy, float s, float openT, const Gdiplus::Color& col) {
    Gdiplus::GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.RotateTransform(180.0f * openT);

    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.16f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float dx = s * 0.44f;
    const float dy = s * 0.24f;
    Gdiplus::PointF pts[3] = {
        { -dx, -dy * 0.5f },
        { 0.0f, dy * 0.8f },
        {  dx, -dy * 0.5f },
    };
    g.DrawLines(&pen, pts, 3);
    g.Restore(st);
}

} // namespace

SettingsWindow::~SettingsWindow() {
    Destroy();
}

bool SettingsWindow::Create(HINSTANCE hInst, HWND /*ownerOrParent*/, HICON appIcon,
                            const AppConfig& cfg, UiCallbacks callbacks) {
    m_hInst = hInst;
    m_cfg   = cfg;
    m_cb    = std::move(callbacks);
    SyncSpringTargets(true);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    HICON resBig = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    HICON resSm  = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                 GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hIcon         = resBig ? resBig : appIcon;
    wc.hIconSm       = resSm  ? resSm  : appIcon;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = SETTINGS_WND_CLASS;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    HDC hdc = GetDC(nullptr);
    m_dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    if (m_dpi < 72) m_dpi = 96;

    int winW = Si(LOGICAL_W);
    int winH = Si(CurrentLogicalH());
    int posX = wa.left + ((wa.right - wa.left) - winW) / 2;
    int posY = wa.top  + ((wa.bottom - wa.top) - winH) / 2;

    m_hwnd = CreateWindowExW(
        WS_EX_APPWINDOW,
        SETTINGS_WND_CLASS,
        APP_TITLE,
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst, this);

    if (!m_hwnd) return false;

    m_lastWinH = winH;
    UpdateDpi(QueryWindowDpi(m_hwnd));
    ApplyDwmStyle();
    return true;
}

void SettingsWindow::Destroy() {
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_UI_ANIM);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseBackbuffer();
    if (m_iconBmp) {
        delete static_cast<Gdiplus::Bitmap*>(m_iconBmp);
        m_iconBmp = nullptr;
        m_iconPx  = 0;
    }
    m_animActive = false;
}

void SettingsWindow::EnsureBackbuffer(HDC refDc, int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (m_memDC && m_hBmp && m_bufW == w && m_bufH == h) return;
    ReleaseBackbuffer();

    m_memDC = CreateCompatibleDC(refDc);
    m_hBmp  = CreateCompatibleBitmap(refDc, w, h);
    if (m_hBmp) {
        m_oldBmp = SelectObject(m_memDC, m_hBmp);
        m_bufW   = w;
        m_bufH   = h;
    }
}

void SettingsWindow::ReleaseBackbuffer() {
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

void SettingsWindow::EnsureCachedIcon(int pxSize) {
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

void SettingsWindow::ApplyDwmStyle() {
    if (!m_hwnd) return;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, DWMWA_IMMERSIVE_DARK_MODE_VAL, &dark, sizeof(dark));
    DWORD corner = DWMWCP_ROUND_VAL;
    DwmSetWindowAttribute(m_hwnd, DWMWA_WINDOW_CORNER_PREF_VAL, &corner, sizeof(corner));
    COLORREF border = RGB(48, 52, 60);
    DwmSetWindowAttribute(m_hwnd, DWMWA_BORDER_COLOR_VAL, &border, sizeof(border));
    MARGINS m = { 0, 0, 0, 1 };
    DwmExtendFrameIntoClientArea(m_hwnd, &m);
}

float SettingsWindow::CurrentLogicalH() const {
    const float adv = std::max(0.0f, std::min(1.06f, m_advSpring.value));
    return LOGICAL_H_COLLAPSED + (LOGICAL_H_EXPANDED - LOGICAL_H_COLLAPSED) * adv;
}

void SettingsWindow::ResizeToFit() {
    if (!m_hwnd) return;
    const int newH = Si(CurrentLogicalH());
    if (newH != m_lastWinH) {
        m_lastWinH = newH;
        SetWindowPos(m_hwnd, nullptr, 0, 0, Si(LOGICAL_W), newH,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SettingsWindow::UpdateDpi(UINT newDpi) {
    if (newDpi < 72) newDpi = 96;
    if (newDpi != m_dpi) {
        m_dpi = newDpi;
        m_lastWinH = 0;
        ResizeToFit();
    }
}

void SettingsWindow::ShowAndActivate() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_SHOW);
    if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
    ForceForegroundWindow(m_hwnd);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SettingsWindow::HideToTray() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_HIDE);
}

bool SettingsWindow::IsVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd) != FALSE;
}

void SettingsWindow::StartAnimTimer() {
    if (!m_hwnd) return;
    if (!m_animActive) {
        m_animActive = true;
        m_clock.Reset();
        SetTimer(m_hwnd, TIMER_UI_ANIM, 8, nullptr);
    }
}

void SettingsWindow::SyncSpringTargets(bool instant) {
    const float t0  = m_cfg.enableLongPressRec ? 1.0f : 0.0f;
    const float t1  = m_cfg.autoStart          ? 1.0f : 0.0f;
    const float t2  = m_cfg.showNotifications  ? 1.0f : 0.0f;
    const float adv = m_advancedOpen ? 1.0f : 0.0f;
    const float seg = static_cast<float>(std::max(0, std::min(2, m_cfg.fallbackMode)));

    if (instant) {
        m_toggleSpring[0].Snap(t0);
        m_toggleSpring[1].Snap(t1);
        m_toggleSpring[2].Snap(t2);
        m_advSpring.Snap(adv);
        m_segSpring.Snap(seg);
        m_btnPress[0].Snap(1.0f);
        m_btnPress[1].Snap(1.0f);
        return;
    }

    m_toggleSpring[0].target = t0;
    m_toggleSpring[1].target = t1;
    m_toggleSpring[2].target = t2;
    m_advSpring.target       = adv;
    m_segSpring.target       = seg;
    StartAnimTimer();
}

void SettingsWindow::UpdateState(const AppConfig& cfg, const ControllerStatus& status) {
    m_cfg    = cfg;
    m_status = status;
    SyncSpringTargets(false);
    if (IsVisible()) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

SettingsWindow::HitId SettingsWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) return it->id;
    }
    return HitId::None;
}

LRESULT CALLBACK SettingsWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SettingsWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT SettingsWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            OnPaint();
            return 0;

        case WM_NCHITTEST: {
            POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(m_hwnd, &pt);
            if (pt.y < Si(58) && HitTest(pt.x, pt.y) == HitId::None) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(m_hwnd, &pt);
                SetCursor(LoadCursorW(nullptr, HitTest(pt.x, pt.y) != HitId::None ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_MOUSEMOVE:
            OnMouseMove(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_MOUSELEAVE:
            m_trackingMouse = false;
            if (m_hoverId != HitId::None) {
                m_hoverId = HitId::None;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
            OnLButtonDown(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_LBUTTONUP:
            OnLButtonUp(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_UI_ANIM) {
                OnAnimTick();
                return 0;
            }
            break;

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            auto* suggested = reinterpret_cast<const RECT*>(lParam);
            m_dpi = newDpi >= 72 ? newDpi : 96;
            m_lastWinH = 0;
            if (suggested) {
                SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top,
                             Si(LOGICAL_W), Si(CurrentLogicalH()), SWP_NOZORDER | SWP_NOACTIVATE);
            }
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_CLOSE:
            if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
            else HideToTray();
            return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void SettingsWindow::OnMouseMove(int x, int y) {
    if (!m_trackingMouse) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize    = sizeof(tme);
        tme.dwFlags   = TME_LEAVE;
        tme.hwndTrack = m_hwnd;
        TrackMouseEvent(&tme);
        m_trackingMouse = true;
    }
    HitId h = HitTest(x, y);
    if (h != m_hoverId) {
        m_hoverId = h;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SettingsWindow::OnLButtonDown(int x, int y) {
    HitId h = HitTest(x, y);
    m_downId = h;
    if (h != HitId::None) {
        if (h == HitId::BtnExit)     { m_btnPress[0].target = 0.96f; StartAnimTimer(); }
        if (h == HitId::BtnHideTray) { m_btnPress[1].target = 0.96f; StartAnimTimer(); }
        SetCapture(m_hwnd);
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SettingsWindow::OnLButtonUp(int x, int y) {
    HitId down = m_downId;
    m_downId = HitId::None;
    m_btnPress[0].target = 1.0f;
    m_btnPress[1].target = 1.0f;
    if (GetCapture() == m_hwnd) ReleaseCapture();
    HitId up = HitTest(x, y);
    if (down != HitId::None && down == up) {
        OnClick(up);
    }
    StartAnimTimer();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SettingsWindow::OnAnimTick() {
    const float dt = m_clock.Tick();
    bool moving = false;

    for (int i = 0; i < 3; ++i) {
        moving |= m_toggleSpring[i].Step(dt, 0.25f, 0.74f);
    }
    moving |= m_advSpring.Step(dt, 0.30f, 0.84f);
    moving |= m_segSpring.Step(dt, 0.24f, 0.78f);
    moving |= m_btnPress[0].Step(dt, 0.18f, 0.72f);
    moving |= m_btnPress[1].Step(dt, 0.18f, 0.72f);

    if (IsVisible()) {
        ResizeToFit();
    }

    if (!moving) {
        KillTimer(m_hwnd, TIMER_UI_ANIM);
        m_animActive = false;
    }
}

void SettingsWindow::OnClick(HitId id) {
    bool dirty = false;
    switch (id) {
        case HitId::BtnMinimize:
        case HitId::BtnClose:
        case HitId::BtnHideTray:
            if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
            else HideToTray();
            return;
        case HitId::RowToggleRec:
            m_cfg.enableLongPressRec = !m_cfg.enableLongPressRec;
            dirty = true;
            break;
        case HitId::RowToggleAutoStart:
            m_cfg.autoStart = !m_cfg.autoStart;
            dirty = true;
            break;
        case HitId::RowToggleNotify:
            m_cfg.showNotifications = !m_cfg.showNotifications;
            dirty = true;
            break;
        case HitId::RowToggleAdvanced:
            m_advancedOpen = !m_advancedOpen;
            m_hoverId      = HitId::None;
            m_advSpring.target = m_advancedOpen ? 1.0f : 0.0f;
            StartAnimTimer();
            return;
        case HitId::SegFbNone:
            if (m_cfg.fallbackMode != FALLBACK_NONE) { m_cfg.fallbackMode = FALLBACK_NONE; dirty = true; }
            break;
        case HitId::SegFbViewMenu:
            if (m_cfg.fallbackMode != FALLBACK_VIEW_MENU) { m_cfg.fallbackMode = FALLBACK_VIEW_MENU; dirty = true; }
            break;
        case HitId::SegFbGuide:
            if (m_cfg.fallbackMode != FALLBACK_GUIDE) { m_cfg.fallbackMode = FALLBACK_GUIDE; dirty = true; }
            break;
        case HitId::BtnExit:
            if (m_cb.onExitApp) m_cb.onExitApp();
            return;
        default:
            return;
    }
    if (dirty) {
        SyncSpringTargets(false);
        if (m_cb.onConfigChanged) m_cb.onConfigChanged(m_cfg);
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SettingsWindow::OnPaint() {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(m_hwnd, &ps);
    RECT rcClient{};
    GetClientRect(m_hwnd, &rcClient);
    const int W = rcClient.right  - rcClient.left;
    const int H = rcClient.bottom - rcClient.top;
    if (W <= 0 || H <= 0) {
        EndPaint(m_hwnd, &ps);
        return;
    }

    EnsureBackbuffer(hdc, W, H);
    if (!m_memDC || !m_hBmp) {
        EndPaint(m_hwnd, &ps);
        return;
    }

    {
        Gdiplus::Graphics g(m_memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        m_hits.clear();
        auto addHit = [&](HitId id, float x, float y, float w, float h) {
            RECT r{ static_cast<LONG>(x), static_cast<LONG>(y),
                    static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            m_hits.push_back({ id, r });
        };

        // Apple-grade subtle vertical dark background luminance gradient
        Gdiplus::LinearGradientBrush winBg(
            Gdiplus::PointF(0, 0), Gdiplus::PointF(0, static_cast<float>(H)), COL_BG_TOP, COL_BG_BOT);
        g.FillRectangle(&winBg, 0, 0, W, H);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fHeader (&ff, S(16.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fStatus (&ff, S(16.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fRow    (&ff, S(15.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fSub    (&ff, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBtn    (&ff, S(14.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBtnSub (&ff, S(14.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        Gdiplus::StringFormat sfRight;
        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
        sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        const float padX  = S(24);
        const float cardW = static_cast<float>(W) - padX * 2.0f;

        Gdiplus::SolidBrush priBrush(COL_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(COL_TEXT_SEC);
        Gdiplus::SolidBrush greenBrush(COL_GREEN);
        Gdiplus::Pen divPen(COL_DIVIDER, S(1.0f));

        // ====================================================================
        // 1. Minimal Header (Cached Icon + Title + Window Controls)
        // ====================================================================
        {
            const float iconS = S(26);
            EnsureCachedIcon(std::max(16, static_cast<int>(iconS + 0.5f)));
            if (m_iconBmp) {
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(static_cast<Gdiplus::Bitmap*>(m_iconBmp), padX, S(17), iconS, iconS);
            }
            g.DrawString(APP_NAME, -1, &fHeader,
                         Gdiplus::RectF(padX + S(36), S(14), S(180), S(32)), &sfLeft, &priBrush);

            const float btnS   = S(30);
            const float closeX = static_cast<float>(W) - padX - btnS;
            const float minX   = closeX - btnS - S(6);
            const float btnY   = S(15);

            auto drawHdrBtn = [&](HitId id, float bx, bool isClose) {
                addHit(id, bx, btnY, btnS, btnS);
                if (m_hoverId == id || m_downId == id) {
                    Gdiplus::SolidBrush hb(COL_BTN_HOVER);
                    FillRoundRect(g, hb, bx, btnY, btnS, btnS, S(8));
                }
                Gdiplus::Pen p((m_hoverId == id) ? COL_TEXT_PRI : COL_TEXT_SEC, S(1.6f));
                p.SetStartCap(Gdiplus::LineCapRound);
                p.SetEndCap(Gdiplus::LineCapRound);
                float cx = bx + btnS * 0.5f, cy = btnY + btnS * 0.5f;
                if (isClose) {
                    float d = S(4.5f);
                    g.DrawLine(&p, cx - d, cy - d, cx + d, cy + d);
                    g.DrawLine(&p, cx + d, cy - d, cx - d, cy + d);
                } else {
                    float d = S(5.0f);
                    g.DrawLine(&p, cx - d, cy + S(1), cx + d, cy + S(1));
                }
            };
            drawHdrBtn(HitId::BtnMinimize, minX,   false);
            drawHdrBtn(HitId::BtnClose,    closeX, true);
        }

        // ====================================================================
        // 2. Clean Controller Status Card (y = 66, h = 68)
        // ====================================================================
        {
            const float cy = S(66);
            const float ch = S(68);
            const float cr = S(16);

            DrawAppleCard(g, padX, cy, cardW, ch, cr,
                          m_status.connected ? COL_GREEN : COL_BORDER,
                          m_status.connected ? S(1.25f) : S(1.0f));

            const float boxS = S(40);
            const float boxX = padX + S(16);
            const float boxY = cy + (ch - boxS) * 0.5f;
            Gdiplus::SolidBrush ib(m_status.connected ? COL_GREEN_BG : COL_TRACK_BG);
            FillRoundRect(g, ib, boxX, boxY, boxS, boxS, S(11));
            DrawControllerGlyph(g, boxX + boxS * 0.5f, boxY + boxS * 0.5f, S(24),
                                m_status.connected ? COL_GREEN : COL_TEXT_MUTED);

            std::wstring statusTitle = m_status.connected ? L"手柄已连接" : L"未连接手柄";
            g.DrawString(statusTitle.c_str(), -1, &fStatus,
                         Gdiplus::RectF(boxX + boxS + S(14), cy, S(160), ch), &sfLeft,
                         m_status.connected ? &priBrush : &secBrush);

            if (m_status.connected && !m_status.deviceHint.empty()) {
                g.DrawString(m_status.deviceHint.c_str(), -1, &fSub,
                             Gdiplus::RectF(padX + cardW - S(146), cy, S(130), ch), &sfRight, &greenBrush);
            }
        }

        // ====================================================================
        // 3. Core Settings Card with iOS Spring Switches (y = 148, h = 162)
        // ====================================================================
        {
            const float cy   = S(148);
            const float rowH = S(54);
            const float ch   = rowH * 3.0f;
            const float cr   = S(16);

            DrawAppleCard(g, padX, cy, cardW, ch, cr, COL_BORDER, S(1.0f));

            struct RowDef { HitId id; const wchar_t* label; int animIdx; };
            const RowDef rows[3] = {
                { HitId::RowToggleRec,       L"长按分享键录屏", 0 },
                { HitId::RowToggleAutoStart, L"开机自动启动",   1 },
                { HitId::RowToggleNotify,    L"操作提示",       2 },
            };

            for (int i = 0; i < 3; ++i) {
                const float ry = cy + rowH * i;
                if (i > 0) g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);

                addHit(rows[i].id, padX + S(2), ry + S(1), cardW - S(4), rowH - S(2));
                if (m_hoverId == rows[i].id) {
                    Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                    FillRoundRect(g, hb, padX + S(6), ry + S(4), cardW - S(12), rowH - S(8), S(10));
                }

                g.DrawString(rows[i].label, -1, &fRow,
                             Gdiplus::RectF(padX + S(16), ry, cardW - S(86), rowH), &sfLeft, &priBrush);

                const float swW = S(46);
                const float swH = S(26);
                const int   ai  = rows[i].animIdx;
                DrawIosToggleSwitch(g, padX + cardW - S(16) - swW, ry + (rowH - swH) * 0.5f,
                                    swW, swH, m_toggleSpring[ai].value, m_toggleSpring[ai].velocity,
                                    m_downId == rows[i].id);
            }
        }

        // ====================================================================
        // 4. Silky Spring Collapsible "高级" Card + Sliding Segmented Pill
        // ====================================================================
        const float advP      = std::max(0.0f, std::min(1.06f, m_advSpring.value));
        const float advClamped = std::max(0.0f, std::min(1.0f, advP));
        const float advY      = S(324);
        const float advHdrH   = S(48);
        const float advBodyH  = S(72) * advP;
        const float advTotalH = advHdrH + advBodyH;
        {
            const float cr = S(16);
            DrawAppleCard(g, padX, advY, cardW, advTotalH, cr, COL_BORDER, S(1.0f));

            addHit(HitId::RowToggleAdvanced, padX + S(2), advY + S(1), cardW - S(4), advHdrH - S(2));
            if (m_hoverId == HitId::RowToggleAdvanced) {
                Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                FillRoundRect(g, hb, padX + S(6), advY + S(4), cardW - S(12), advHdrH - S(8), S(10));
            }

            g.DrawString(L"高级", -1, &fRow,
                         Gdiplus::RectF(padX + S(16), advY, S(120), advHdrH), &sfLeft, &secBrush);
            DrawRotatingChevron(g, padX + cardW - S(22), advY + advHdrH * 0.5f, S(11),
                                advClamped, (m_hoverId == HitId::RowToggleAdvanced) ? COL_TEXT_PRI : COL_TEXT_SEC);

            if (advBodyH > S(4.0f)) {
                Gdiplus::GraphicsState clipSt = g.Save();
                g.SetClip(Gdiplus::RectF(padX + S(1), advY + advHdrH, cardW - S(2), advBodyH));

                const float ry = advY + advHdrH;
                const float bh = S(72);
                const BYTE  aa = static_cast<BYTE>(advClamped * 255.0f);

                Gdiplus::Pen advDiv(Gdiplus::Color(static_cast<BYTE>(22 * advClamped), 255, 255, 255), S(1.0f));
                g.DrawLine(&advDiv, padX + S(16), ry, padX + cardW - S(16), ry);

                Gdiplus::SolidBrush lblB(Gdiplus::Color(aa, 246, 247, 250));
                g.DrawString(L"替代键", -1, &fRow,
                             Gdiplus::RectF(padX + S(16), ry, S(86), bh), &sfLeft, &lblB);

                const float tw = S(214);
                const float th = S(34);
                const float tx = padX + cardW - S(16) - tw;
                const float ty = ry + (bh - th) * 0.5f;
                Gdiplus::SolidBrush trackB(Gdiplus::Color(aa, 15, 16, 19));
                FillRoundRect(g, trackB, tx, ty, tw, th, S(10));

                const float p  = S(3);
                const float sw = (tw - p * 2.0f) / 3.0f;

                // iOS sliding Xbox-green segmented control pill
                const float pillX = tx + p + m_segSpring.value * sw;
                Gdiplus::SolidBrush pillB(Gdiplus::Color(aa, 16, 124, 16));
                FillRoundRect(g, pillB, pillX, ty + p, sw, th - p * 2.0f, S(8));

                auto drawSeg = [&](HitId id, float sx, const wchar_t* lbl, bool active) {
                    if (m_advancedOpen) addHit(id, sx, ty + p, sw, th - p * 2.0f);
                    if (!active && m_hoverId == id) {
                        Gdiplus::SolidBrush hb(Gdiplus::Color(aa, 36, 39, 45));
                        FillRoundRect(g, hb, sx, ty + p, sw, th - p * 2.0f, S(8));
                    }
                    Gdiplus::SolidBrush fg(active ? Gdiplus::Color(aa, 246, 247, 250)
                                                  : Gdiplus::Color(aa, 154, 160, 170));
                    g.DrawString(lbl, -1, &fSub, Gdiplus::RectF(sx, ty + p, sw, th - p * 2.0f), &sfCenter, &fg);
                };
                drawSeg(HitId::SegFbNone,     tx + p,          L"关闭",   m_cfg.fallbackMode == FALLBACK_NONE);
                drawSeg(HitId::SegFbViewMenu, tx + p + sw,     L"双键",   m_cfg.fallbackMode == FALLBACK_VIEW_MENU);
                drawSeg(HitId::SegFbGuide,    tx + p + sw * 2, L"西瓜键", m_cfg.fallbackMode == FALLBACK_GUIDE);

                g.Restore(clipSt);
            }
        }

        // ====================================================================
        // 5. Tactile Bottom Action Bar (退出程序 | 隐藏到托盘)
        // ====================================================================
        {
            const float by    = advY + advTotalH + S(16);
            const float bh    = S(42);
            const float gap   = S(12);
            const float exitW = S(122);
            const float hideW = cardW - exitW - gap;

            // Left: Exit Program with tactile press scale
            addHit(HitId::BtnExit, padX, by, exitW, bh);
            {
                Gdiplus::GraphicsState bs = g.Save();
                const float sc = m_btnPress[0].value;
                g.TranslateTransform(padX + exitW * 0.5f, by + bh * 0.5f);
                g.ScaleTransform(sc, sc);
                g.TranslateTransform(-(padX + exitW * 0.5f), -(by + bh * 0.5f));

                Gdiplus::SolidBrush eb((m_hoverId == HitId::BtnExit) ? COL_RED_BG : COL_BTN_TONAL);
                FillRoundRect(g, eb, padX, by, exitW, bh, S(12));
                Gdiplus::SolidBrush eFg((m_hoverId == HitId::BtnExit) ? COL_RED : COL_TEXT_SEC);
                g.DrawString(L"退出程序", -1, &fBtnSub, Gdiplus::RectF(padX, by, exitW, bh), &sfCenter, &eFg);
                g.Restore(bs);
            }

            // Right: Primary Xbox Green "Hide to Tray" with subtle specular highlight
            const float hx = padX + exitW + gap;
            addHit(HitId::BtnHideTray, hx, by, hideW, bh);
            {
                Gdiplus::GraphicsState bs = g.Save();
                const float sc = m_btnPress[1].value;
                g.TranslateTransform(hx + hideW * 0.5f, by + bh * 0.5f);
                g.ScaleTransform(sc, sc);
                g.TranslateTransform(-(hx + hideW * 0.5f), -(by + bh * 0.5f));

                Gdiplus::Color topC = (m_hoverId == HitId::BtnHideTray) ? Gdiplus::Color(255, 32, 168, 32)
                                                                        : Gdiplus::Color(255, 22, 144, 22);
                Gdiplus::Color botC = (m_hoverId == HitId::BtnHideTray) ? COL_GREEN_HOVER : COL_GREEN_XBOX;
                Gdiplus::LinearGradientBrush hb(
                    Gdiplus::PointF(hx, by), Gdiplus::PointF(hx, by + bh), topC, botC);
                FillRoundRect(g, hb, hx, by, hideW, bh, S(12));
                Gdiplus::SolidBrush hFg(Gdiplus::Color(255, 255, 255, 255));
                g.DrawString(L"隐藏到托盘", -1, &fBtn, Gdiplus::RectF(hx, by, hideW, bh), &sfCenter, &hFg);
                g.Restore(bs);
            }
        }
    }

    BitBlt(hdc, 0, 0, W, H, m_memDC, 0, 0, SRCCOPY);
    EndPaint(m_hwnd, &ps);
}

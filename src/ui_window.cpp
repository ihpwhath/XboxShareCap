#include "ui_window.h"

#include <dwmapi.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

namespace {

constexpr float LOGICAL_W           = 420.0f;
constexpr float LOGICAL_H_COLLAPSED = 452.0f;
constexpr float LOGICAL_H_EXPANDED  = 522.0f;
constexpr wchar_t SETTINGS_WND_CLASS[] = L"XboxShareCap_MinimalSettingsWnd";

constexpr DWORD DWMWA_IMMERSIVE_DARK_MODE_VAL = 20;
constexpr DWORD DWMWA_WINDOW_CORNER_PREF_VAL  = 33;
constexpr DWORD DWMWA_BORDER_COLOR_VAL        = 34;
constexpr DWORD DWMWCP_ROUND_VAL              = 2;

// Restrained Neutral Dark Grey + Xbox Green Palette
const Gdiplus::Color COL_BG          (255,  17,  18,  20); // #111214
const Gdiplus::Color COL_CARD        (255,  24,  26,  29); // #181A1D
const Gdiplus::Color COL_CARD_HOVER  (255,  33,  36,  41); // #212429
const Gdiplus::Color COL_TRACK_BG    (255,  16,  17,  20);
const Gdiplus::Color COL_BORDER      (255,  44,  48,  54); // #2C3036
const Gdiplus::Color COL_DIVIDER     (255,  36,  39,  44);

const Gdiplus::Color COL_TEXT_PRI    (255, 245, 246, 248); // #F5F6F8
const Gdiplus::Color COL_TEXT_SEC    (255, 152, 158, 168); // #989EA8
const Gdiplus::Color COL_TEXT_MUTED  (255, 108, 114, 124);

const Gdiplus::Color COL_GREEN       (255,  34, 197,  94); // #22C55E
const Gdiplus::Color COL_GREEN_XBOX  (255,  16, 124,  16); // #107C10
const Gdiplus::Color COL_GREEN_HOVER (255,  22, 150,  22);
const Gdiplus::Color COL_GREEN_BG    ( 36,  34, 197,  94);

const Gdiplus::Color COL_RED         (255, 224,  76,  76);
const Gdiplus::Color COL_RED_BG      ( 42, 224,  76,  76);

const Gdiplus::Color COL_BTN_TONAL   (255,  32,  35,  40);
const Gdiplus::Color COL_BTN_HOVER   (255,  42,  46,  52);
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

void DrawAppHeaderIcon(Gdiplus::Graphics& g, HINSTANCE hInst, float x, float y, float s) {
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

void DrawToggleSwitch(Gdiplus::Graphics& g, float x, float y, float w, float h, float t) {
    Gdiplus::Color trackCol = LerpColor(COL_TRACK_OFF, COL_GREEN, t);
    Gdiplus::SolidBrush trackBrush(trackCol);
    FillRoundRect(g, trackBrush, x, y, w, h, h * 0.5f);

    const float pad   = h * 0.14f;
    const float knobD = h - pad * 2.0f;
    const float kx    = x + pad + (w - h) * t;
    const float ky    = y + pad;
    Gdiplus::SolidBrush knob(Gdiplus::Color(255, 255, 255, 255));
    g.FillEllipse(&knob, kx, ky, knobD, knobD);
}

void DrawChevron(Gdiplus::Graphics& g, float cx, float cy, float s, bool up, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.16f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float dx = s * 0.44f;
    const float dy = s * 0.24f * (up ? -1.0f : 1.0f);
    Gdiplus::PointF pts[3] = {
        { cx - dx, cy - dy * 0.5f },
        { cx,      cy + dy * 0.8f },
        { cx + dx, cy - dy * 0.5f },
    };
    g.DrawLines(&pen, pts, 3);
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
    SyncToggleTargets(true);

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

    UpdateDpi(QueryWindowDpi(m_hwnd));
    ApplyDwmStyle();
    return true;
}

void SettingsWindow::Destroy() {
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void SettingsWindow::ApplyDwmStyle() {
    if (!m_hwnd) return;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, DWMWA_IMMERSIVE_DARK_MODE_VAL, &dark, sizeof(dark));
    DWORD corner = DWMWCP_ROUND_VAL;
    DwmSetWindowAttribute(m_hwnd, DWMWA_WINDOW_CORNER_PREF_VAL, &corner, sizeof(corner));
    COLORREF border = RGB(44, 48, 54);
    DwmSetWindowAttribute(m_hwnd, DWMWA_BORDER_COLOR_VAL, &border, sizeof(border));
    MARGINS m = { 0, 0, 0, 1 };
    DwmExtendFrameIntoClientArea(m_hwnd, &m);
}

float SettingsWindow::CurrentLogicalH() const {
    return m_advancedOpen ? LOGICAL_H_EXPANDED : LOGICAL_H_COLLAPSED;
}

void SettingsWindow::ResizeToFit() {
    if (!m_hwnd) return;
    SetWindowPos(m_hwnd, nullptr, 0, 0, Si(LOGICAL_W), Si(CurrentLogicalH()),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SettingsWindow::UpdateDpi(UINT newDpi) {
    if (newDpi < 72) newDpi = 96;
    if (newDpi != m_dpi) {
        m_dpi = newDpi;
        ResizeToFit();
    }
}

void SettingsWindow::ShowAndActivate() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_SHOW);
    if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
    SetForegroundWindow(m_hwnd);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SettingsWindow::HideToTray() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_HIDE);
}

bool SettingsWindow::IsVisible() const {
    return m_hwnd && IsWindowVisible(m_hwnd) != FALSE;
}

void SettingsWindow::SyncToggleTargets(bool instant) {
    m_toggleTarget[0] = m_cfg.enableLongPressRec ? 1.0f : 0.0f;
    m_toggleTarget[1] = m_cfg.autoStart          ? 1.0f : 0.0f;
    m_toggleTarget[2] = m_cfg.showNotifications  ? 1.0f : 0.0f;
    if (instant) {
        for (int i = 0; i < 3; ++i) m_toggleAnim[i] = m_toggleTarget[i];
        return;
    }
    if (m_hwnd && !m_animActive) {
        m_animActive = true;
        SetTimer(m_hwnd, TIMER_UI_ANIM, 16, nullptr);
    }
}

void SettingsWindow::UpdateState(const AppConfig& cfg, const ControllerStatus& status) {
    m_cfg    = cfg;
    m_status = status;
    SyncToggleTargets(false);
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
        SetCapture(m_hwnd);
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SettingsWindow::OnLButtonUp(int x, int y) {
    HitId down = m_downId;
    m_downId = HitId::None;
    if (GetCapture() == m_hwnd) ReleaseCapture();
    HitId up = HitTest(x, y);
    if (down != HitId::None && down == up) {
        OnClick(up);
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SettingsWindow::OnAnimTick() {
    bool stillMoving = false;
    for (int i = 0; i < 3; ++i) {
        float diff = m_toggleTarget[i] - m_toggleAnim[i];
        if (std::fabs(diff) < 0.02f) {
            m_toggleAnim[i] = m_toggleTarget[i];
        } else {
            m_toggleAnim[i] += diff * 0.30f;
            stillMoving = true;
        }
    }
    if (!stillMoving) {
        KillTimer(m_hwnd, TIMER_UI_ANIM);
        m_animActive = false;
    }
    if (IsVisible()) InvalidateRect(m_hwnd, nullptr, FALSE);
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
            m_hoverId = HitId::None;
            ResizeToFit();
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
        SyncToggleTargets(false);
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

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    {
        Gdiplus::Graphics g(memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        m_hits.clear();
        auto addHit = [&](HitId id, float x, float y, float w, float h) {
            RECT r{ static_cast<LONG>(x), static_cast<LONG>(y),
                    static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            m_hits.push_back({ id, r });
        };

        // Crisp large typography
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

        g.Clear(COL_BG);

        const float padX  = S(24);
        const float cardW = static_cast<float>(W) - padX * 2.0f;

        Gdiplus::SolidBrush priBrush(COL_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(COL_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(COL_TEXT_MUTED);
        Gdiplus::SolidBrush greenBrush(COL_GREEN);
        Gdiplus::Pen borderPen(COL_BORDER, S(1.0f));
        Gdiplus::Pen divPen(COL_DIVIDER, S(1.0f));

        // ====================================================================
        // 1. Minimal Header (0 .. 60)
        // ====================================================================
        {
            DrawAppHeaderIcon(g, m_hInst, padX, S(17), S(26));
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

            Gdiplus::SolidBrush cb(COL_CARD);
            FillRoundRect(g, cb, padX, cy, cardW, ch, cr);
            Gdiplus::Pen sp(m_status.connected ? COL_GREEN : COL_BORDER, m_status.connected ? S(1.2f) : S(1.0f));
            DrawRoundRect(g, sp, padX, cy, cardW, ch, cr);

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
        // 3. Core Settings Card (y = 148, 3 spacious rows x 54 = 162)
        // ====================================================================
        {
            const float cy   = S(148);
            const float rowH = S(54);
            const float ch   = rowH * 3.0f;
            const float cr   = S(16);

            Gdiplus::SolidBrush cb(COL_CARD);
            FillRoundRect(g, cb, padX, cy, cardW, ch, cr);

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

                const float swW = S(44);
                const float swH = S(24);
                DrawToggleSwitch(g, padX + cardW - S(16) - swW, ry + (rowH - swH) * 0.5f,
                                 swW, swH, m_toggleAnim[rows[i].animIdx]);
            }

            DrawRoundRect(g, borderPen, padX, cy, cardW, ch, cr);
        }

        // ====================================================================
        // 4. Collapsible "高级" Card (y = 324, h = 48 collapsed / 118 expanded)
        // ====================================================================
        const float advY       = S(324);
        const float advHdrH    = S(48);
        const float advBodyH   = m_advancedOpen ? S(70) : 0.0f;
        const float advTotalH  = advHdrH + advBodyH;
        {
            const float cr = S(16);
            Gdiplus::SolidBrush cb(COL_CARD);
            FillRoundRect(g, cb, padX, advY, cardW, advTotalH, cr);

            addHit(HitId::RowToggleAdvanced, padX + S(2), advY + S(1), cardW - S(4), advHdrH - S(2));
            if (m_hoverId == HitId::RowToggleAdvanced) {
                Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                FillRoundRect(g, hb, padX + S(6), advY + S(4), cardW - S(12), advHdrH - S(8), S(10));
            }

            g.DrawString(L"高级", -1, &fRow,
                         Gdiplus::RectF(padX + S(16), advY, S(120), advHdrH), &sfLeft, &secBrush);
            DrawChevron(g, padX + cardW - S(22), advY + advHdrH * 0.5f, S(11),
                        m_advancedOpen, (m_hoverId == HitId::RowToggleAdvanced) ? COL_TEXT_PRI : COL_TEXT_SEC);

            if (m_advancedOpen) {
                const float ry = advY + advHdrH;
                g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);

                g.DrawString(L"替代键", -1, &fRow,
                             Gdiplus::RectF(padX + S(16), ry, S(86), advBodyH), &sfLeft, &priBrush);

                const float tw = S(214);
                const float th = S(34);
                const float tx = padX + cardW - S(16) - tw;
                const float ty = ry + (advBodyH - th) * 0.5f;
                Gdiplus::SolidBrush trackB(COL_TRACK_BG);
                FillRoundRect(g, trackB, tx, ty, tw, th, S(10));

                const float p  = S(3);
                const float sw = (tw - p * 2.0f) / 3.0f;
                auto drawSeg = [&](HitId id, float sx, const wchar_t* lbl, bool active) {
                    addHit(id, sx, ty + p, sw, th - p * 2.0f);
                    if (active) {
                        Gdiplus::SolidBrush ab(COL_GREEN_XBOX);
                        FillRoundRect(g, ab, sx, ty + p, sw, th - p * 2.0f, S(8));
                    } else if (m_hoverId == id) {
                        Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                        FillRoundRect(g, hb, sx, ty + p, sw, th - p * 2.0f, S(8));
                    }
                    g.DrawString(lbl, -1, &fSub, Gdiplus::RectF(sx, ty + p, sw, th - p * 2.0f),
                                 &sfCenter, active ? &priBrush : &secBrush);
                };
                drawSeg(HitId::SegFbNone,     tx + p,          L"关闭",   m_cfg.fallbackMode == FALLBACK_NONE);
                drawSeg(HitId::SegFbViewMenu, tx + p + sw,     L"双键",   m_cfg.fallbackMode == FALLBACK_VIEW_MENU);
                drawSeg(HitId::SegFbGuide,    tx + p + sw * 2, L"西瓜键", m_cfg.fallbackMode == FALLBACK_GUIDE);
            }

            DrawRoundRect(g, borderPen, padX, advY, cardW, advTotalH, cr);
        }

        // ====================================================================
        // 5. Clean Bottom Action Bar (退出程序 | 隐藏到托盘)
        // ====================================================================
        {
            const float by  = advY + advTotalH + S(16);
            const float bh  = S(42);
            const float gap = S(12);
            const float exitW = S(120);
            const float hideW = cardW - exitW - gap;

            // Left: Exit Program
            addHit(HitId::BtnExit, padX, by, exitW, bh);
            Gdiplus::SolidBrush eb((m_hoverId == HitId::BtnExit) ? COL_RED_BG : COL_BTN_TONAL);
            FillRoundRect(g, eb, padX, by, exitW, bh, S(12));
            Gdiplus::SolidBrush eFg((m_hoverId == HitId::BtnExit) ? COL_RED : COL_TEXT_SEC);
            g.DrawString(L"退出程序", -1, &fBtnSub, Gdiplus::RectF(padX, by, exitW, bh), &sfCenter, &eFg);

            // Right: Primary Xbox Green "Hide to Tray"
            const float hx = padX + exitW + gap;
            addHit(HitId::BtnHideTray, hx, by, hideW, bh);
            Gdiplus::SolidBrush hb((m_hoverId == HitId::BtnHideTray) ? COL_GREEN_HOVER : COL_GREEN_XBOX);
            FillRoundRect(g, hb, hx, by, hideW, bh, S(12));
            Gdiplus::SolidBrush hFg(Gdiplus::Color(255, 255, 255, 255));
            g.DrawString(L"隐藏到托盘", -1, &fBtn, Gdiplus::RectF(hx, by, hideW, bh), &sfCenter, &hFg);
        }
    }

    BitBlt(hdc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(m_hwnd, &ps);
}

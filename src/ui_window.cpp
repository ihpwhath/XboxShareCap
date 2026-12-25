#include "ui_window.h"

#include <dwmapi.h>
#include <gdiplus.h>
#include <shobjidl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr float LOGICAL_W           = 436.0f;
constexpr float LOGICAL_H_COLLAPSED = 464.0f;
constexpr float LOGICAL_H_EXPANDED  = 648.0f;
constexpr wchar_t SETTINGS_WND_CLASS[] = L"XboxShareCap_ModernSettingsWnd";

// DWM attributes (define locally for MinGW header compatibility)
constexpr DWORD DWMWA_IMMERSIVE_DARK_MODE_VAL     = 20;
constexpr DWORD DWMWA_WINDOW_CORNER_PREF_VAL      = 33;
constexpr DWORD DWMWA_BORDER_COLOR_VAL            = 34;
constexpr DWORD DWMWCP_ROUND_VAL                  = 2;

// Color Palette (Obsidian Dark + Xbox Emerald)
const Gdiplus::Color COL_BG          (255,  14,  17,  22); // #0E1116
const Gdiplus::Color COL_CARD        (255,  22,  27,  34); // #161B22
const Gdiplus::Color COL_CARD_HOVER  (255,  29,  36,  46); // #1D242E
const Gdiplus::Color COL_INPUT_BG    (255,  13,  17,  23); // #0D1117
const Gdiplus::Color COL_BORDER      (255,  38,  45,  57); // #262D39
const Gdiplus::Color COL_DIVIDER     (255,  33,  39,  49); // #212731
const Gdiplus::Color COL_TEXT_PRI    (255, 243, 246, 250); // #F3F6FA
const Gdiplus::Color COL_TEXT_SEC    (255, 148, 163, 184); // #94A3B8
const Gdiplus::Color COL_TEXT_MUTED  (255, 100, 116, 139); // #64748B

const Gdiplus::Color COL_GREEN       (255,  34, 197,  94); // #22C55E
const Gdiplus::Color COL_GREEN_DARK  (255,  22, 163,  74); // #16A34A
const Gdiplus::Color COL_GREEN_HOVER (255,  45, 212, 108);
const Gdiplus::Color COL_GREEN_BG    ( 42,  34, 197,  94);
const Gdiplus::Color COL_GREEN_BDR   (110,  34, 197,  94);

const Gdiplus::Color COL_RED         (255, 239,  68,  68); // #EF4444
const Gdiplus::Color COL_RED_HOVER   (255, 220,  38,  38);
const Gdiplus::Color COL_RED_BG      ( 42, 239,  68,  68);
const Gdiplus::Color COL_RED_BDR     (120, 239,  68,  68);

const Gdiplus::Color COL_AMBER       (255, 245, 158,  11); // #F59E0B
const Gdiplus::Color COL_AMBER_BG    ( 40, 245, 158,  11);

const Gdiplus::Color COL_CYAN        (255,  56, 189, 248); // #38BDF8
const Gdiplus::Color COL_CYAN_BG     ( 32,  56, 189, 248);

const Gdiplus::Color COL_BTN_TONAL   (255,  30,  37,  48);
const Gdiplus::Color COL_BTN_HOVER   (255,  41,  50,  64);
const Gdiplus::Color COL_BTN_PRESS   (255,  24,  30,  40);
const Gdiplus::Color COL_TRACK_OFF   (255,  47,  56,  71);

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

// Draw crisp vector Xbox-style controller icon
void DrawControllerVectorIcon(Gdiplus::Graphics& g, float cx, float cy, float size, const Gdiplus::Color& stroke) {
    Gdiplus::Pen pen(stroke, std::max(1.5f, size * 0.068f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);

    const float w = size;
    const float h = size * 0.66f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;

    // Smooth gamepad body silhouette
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

    // D-pad (left)
    float dx = x + w * 0.28f;
    float dy = y + h * 0.42f;
    float arm = size * 0.085f;
    g.DrawLine(&pen, dx - arm, dy, dx + arm, dy);
    g.DrawLine(&pen, dx, dy - arm, dx, dy + arm);

    // ABXY dots (right)
    Gdiplus::SolidBrush dotBrush(stroke);
    float rx = x + w * 0.73f;
    float ry = y + h * 0.40f;
    float dr = size * 0.036f;
    float sp = size * 0.075f;
    g.FillEllipse(&dotBrush, rx - dr,      ry - sp - dr, dr * 2, dr * 2);
    g.FillEllipse(&dotBrush, rx - dr,      ry + sp - dr, dr * 2, dr * 2);
    g.FillEllipse(&dotBrush, rx - sp - dr, ry - dr,      dr * 2, dr * 2);
    g.FillEllipse(&dotBrush, rx + sp - dr, ry - dr,      dr * 2, dr * 2);

    // Center Share dot highlight
    Gdiplus::SolidBrush shareDot(COL_GREEN);
    float sr = size * 0.042f;
    g.FillEllipse(&shareDot, cx - sr, y + h * 0.46f - sr, sr * 2, sr * 2);
}

// Draw circular glossy Xbox-style green orb emblem in header
void DrawShareBadgeIcon(Gdiplus::Graphics& g, float x, float y, float s) {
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

    Gdiplus::Pen pen(Gdiplus::Color(252, 255, 255, 255), std::max(1.8f, s * 0.145f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    g.DrawBezier(&pen,
                 cx - r * 0.66f, cy - r * 0.78f,
                 cx - r * 0.10f, cy - r * 0.42f,
                 cx + r * 0.36f, cy + r * 0.06f,
                 cx + r * 0.78f, cy + r * 0.72f);
    g.DrawBezier(&pen,
                 cx + r * 0.66f, cy - r * 0.78f,
                 cx + r * 0.10f, cy - r * 0.42f,
                 cx - r * 0.36f, cy + r * 0.06f,
                 cx - r * 0.78f, cy + r * 0.72f);
    g.ResetClip();
}

// Draw pill badge and return its total width
float DrawPillBadge(Gdiplus::Graphics& g, const std::wstring& text,
                    const Gdiplus::Font& font,
                    float x, float y, float h,
                    const Gdiplus::Color& bgCol,
                    const Gdiplus::Color& textCol,
                    bool withDot,
                    const Gdiplus::Color& dotCol,
                    float dpiScale) {
    Gdiplus::RectF bounds;
    g.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0, 0), &bounds);
    const float padX = 9.0f * dpiScale;
    const float dotSpace = withDot ? (11.0f * dpiScale) : 0.0f;
    const float w = bounds.Width + padX * 2.0f + dotSpace;

    Gdiplus::SolidBrush bg(bgCol);
    FillRoundRect(g, bg, x, y, w, h, h * 0.5f);

    float tx = x + padX;
    if (withDot) {
        Gdiplus::SolidBrush db(dotCol);
        float d = 5.5f * dpiScale;
        g.FillEllipse(&db, tx, y + (h - d) * 0.5f, d, d);
        tx += dotSpace;
    }

    Gdiplus::SolidBrush tb(textCol);
    Gdiplus::StringFormat sf;
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(text.c_str(), -1, &font, Gdiplus::RectF(tx, y, w - (tx - x), h), &sf, &tb);
    return w;
}

// Draw modern pill toggle switch (t in [0,1])
void DrawToggleSwitch(Gdiplus::Graphics& g, float x, float y, float w, float h, float t) {
    Gdiplus::Color trackCol = LerpColor(COL_TRACK_OFF, COL_GREEN, t);
    Gdiplus::SolidBrush trackBrush(trackCol);
    FillRoundRect(g, trackBrush, x, y, w, h, h * 0.5f);

    const float pad = h * 0.14f;
    const float knobD = h - pad * 2.0f;
    const float kx = x + pad + (w - pad * 2.0f - knobD) * t;
    const float ky = y + pad;

    // Subtle knob shadow
    Gdiplus::SolidBrush shadow(Gdiplus::Color(45, 0, 0, 0));
    g.FillEllipse(&shadow, kx, ky + 1.0f, knobD, knobD);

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

std::wstring ShortFolderDisplay(const std::wstring& fullPath) {
    if (fullPath.empty()) return L"未设置";
    std::wstring trimmed = fullPath;
    while (trimmed.size() > 3 && (trimmed.back() == L'\\' || trimmed.back() == L'/')) {
        trimmed.pop_back();
    }
    size_t pos = trimmed.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos + 1 < trimmed.size()) {
        return trimmed.substr(pos + 1);
    }
    return trimmed;
}

} // namespace

SettingsWindow::~SettingsWindow() {
    Destroy();
}

bool SettingsWindow::Create(HINSTANCE hInst, HWND /*ownerOrParent*/, HICON appIcon,
                            const AppConfig& cfg, UiCallbacks callbacks) {
    m_cfg = cfg;
    m_cb  = std::move(callbacks);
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

    // Center on primary monitor work area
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

    COLORREF border = RGB(42, 49, 62);
    DwmSetWindowAttribute(m_hwnd, DWMWA_BORDER_COLOR_VAL, &border, sizeof(border));

    // Enable native Windows 11 drop shadow on frameless popup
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
    m_toggleTarget[1] = m_cfg.recordSystemAudio  ? 1.0f : 0.0f;
    m_toggleTarget[2] = m_cfg.autoStart          ? 1.0f : 0.0f;
    m_toggleTarget[3] = m_cfg.showNotifications  ? 1.0f : 0.0f;
    if (instant) {
        for (int i = 0; i < 4; ++i) m_toggleAnim[i] = m_toggleTarget[i];
        return;
    }
    if (m_hwnd && !m_animActive) {
        m_animActive = true;
        SetTimer(m_hwnd, TIMER_UI_ANIM, 16, nullptr);
    }
}

void SettingsWindow::UpdateState(const AppConfig& cfg,
                                 const ControllerStatus& status,
                                 bool isRecording,
                                 uint64_t recSeconds,
                                 const std::wstring& lastEvent) {
    m_cfg       = cfg;
    m_status    = status;
    m_recording = isRecording;
    m_recSecs   = recSeconds;
    if (!lastEvent.empty()) m_lastEvent = lastEvent;
    SyncToggleTargets(false);
    if (IsVisible()) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SettingsWindow::SetLastEvent(const std::wstring& msg) {
    m_lastEvent = msg;
    if (IsVisible()) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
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
            return 1; // Fully double-buffered in WM_PAINT

        case WM_PAINT:
            OnPaint();
            return 0;

        case WM_NCHITTEST: {
            POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(m_hwnd, &pt);
            // Allow dragging the custom header bar except over buttons
            if (pt.y >= 0 && pt.y < Si(56) && HitTest(pt.x, pt.y) == HitId::None) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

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

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(m_hwnd, &pt);
                bool hand = (HitTest(pt.x, pt.y) != HitId::None);
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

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
            // Clicking X minimizes cleanly to tray so background listening continues
            if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
            else HideToTray();
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
                else HideToTray();
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void SettingsWindow::OnAnimTick() {
    bool stillMoving = false;
    for (int i = 0; i < 4; ++i) {
        float diff = m_toggleTarget[i] - m_toggleAnim[i];
        if (std::fabs(diff) < 0.015f) {
            m_toggleAnim[i] = m_toggleTarget[i];
        } else {
            m_toggleAnim[i] += diff * 0.34f;
            stillMoving = true;
        }
    }
    if (!stillMoving) {
        m_animActive = false;
        KillTimer(m_hwnd, TIMER_UI_ANIM);
    }
    if (IsVisible()) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

SettingsWindow::HitId SettingsWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    // Reverse order so top-most controls win
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) {
            return it->id;
        }
    }
    return HitId::None;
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
    m_downId = HitTest(x, y);
    if (m_downId != HitId::None) {
        SetCapture(m_hwnd);
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SettingsWindow::OnLButtonUp(int x, int y) {
    HitId down = m_downId;
    m_downId = HitId::None;
    if (GetCapture() == m_hwnd) {
        ReleaseCapture();
    }
    HitId up = HitTest(x, y);
    InvalidateRect(m_hwnd, nullptr, FALSE);
    if (down != HitId::None && down == up) {
        OnClick(up);
    }
}

bool SettingsWindow::PickFolderDialog(std::wstring& inOutDir) {
    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(IFileOpenDialog), reinterpret_cast<void**>(&dlg));
    if (FAILED(hr) || !dlg) return false;

    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    dlg->SetTitle(L"选择截图与录屏保存位置");

    IShellItem* initFolder = nullptr;
    if (!inOutDir.empty() && SUCCEEDED(SHCreateItemFromParsingName(inOutDir.c_str(), nullptr,
                                       __uuidof(IShellItem), reinterpret_cast<void**>(&initFolder)))) {
        dlg->SetFolder(initFolder);
        initFolder->Release();
    }

    bool picked = false;
    if (SUCCEEDED(dlg->Show(m_hwnd))) {
        IShellItem* res = nullptr;
        if (SUCCEEDED(dlg->GetResult(&res)) && res) {
            PWSTR pszPath = nullptr;
            if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                inOutDir = pszPath;
                CoTaskMemFree(pszPath);
                picked = true;
            }
            res->Release();
        }
    }
    dlg->Release();
    return picked;
}

void SettingsWindow::OnClick(HitId id) {
    bool configDirty = false;
    switch (id) {
        case HitId::BtnMinimize:
        case HitId::BtnClose:
        case HitId::BtnHideTray:
            if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
            else HideToTray();
            return;

        case HitId::BtnBrowse: {
            std::wstring dir = m_cfg.saveDir;
            if (PickFolderDialog(dir)) {
                m_cfg.saveDir = dir;
                configDirty = true;
            }
            break;
        }

        case HitId::BtnOpenDir:
            if (m_cb.onOpenSaveFolder) m_cb.onOpenSaveFolder();
            return;

        case HitId::RowToggleRec:
            m_cfg.enableLongPressRec = !m_cfg.enableLongPressRec;
            configDirty = true;
            break;

        case HitId::RowToggleAudio:
            m_cfg.recordSystemAudio = !m_cfg.recordSystemAudio;
            configDirty = true;
            break;

        case HitId::RowToggleAutoStart:
            m_cfg.autoStart = !m_cfg.autoStart;
            configDirty = true;
            break;

        case HitId::RowToggleNotify:
            m_cfg.showNotifications = !m_cfg.showNotifications;
            configDirty = true;
            break;

        case HitId::RowToggleAdvanced:
            m_advancedOpen = !m_advancedOpen;
            m_hoverId = HitId::None;
            ResizeToFit();
            return;

        case HitId::SegFps30:
            if (m_cfg.recordFps != 30) { m_cfg.recordFps = 30; configDirty = true; }
            break;

        case HitId::SegFps60:
            if (m_cfg.recordFps != 60) { m_cfg.recordFps = 60; configDirty = true; }
            break;

        case HitId::SegFbNone:
            if (m_cfg.fallbackMode != FALLBACK_NONE) { m_cfg.fallbackMode = FALLBACK_NONE; configDirty = true; }
            break;

        case HitId::SegFbViewMenu:
            if (m_cfg.fallbackMode != FALLBACK_VIEW_MENU) { m_cfg.fallbackMode = FALLBACK_VIEW_MENU; configDirty = true; }
            break;

        case HitId::SegFbGuide:
            if (m_cfg.fallbackMode != FALLBACK_GUIDE) { m_cfg.fallbackMode = FALLBACK_GUIDE; configDirty = true; }
            break;

        case HitId::BtnTestShot:
            if (m_cb.onTakeScreenshot) m_cb.onTakeScreenshot();
            return;

        case HitId::BtnTestRec:
            if (m_cb.onToggleRecording) m_cb.onToggleRecording();
            return;

        case HitId::BtnExit:
            if (m_cb.onExitApp) m_cb.onExitApp();
            return;

        default:
            return;
    }

    if (configDirty) {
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

    // Double buffer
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

        const float sc = static_cast<float>(m_dpi) / 96.0f;

        // Clean Typography
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fHeader  (&ff, S(14.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fStatus  (&ff, S(14.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fRowTitle(&ff, S(13.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fSub     (&ff, S(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fPill    (&ff, S(11.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fBtn     (&ff, S(13.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBtnNorm (&ff, S(12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sfRight;
        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
        sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfRight.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        // Background + subtle ambient top-left emerald/crimson radial glow
        g.Clear(COL_BG);
        {
            Gdiplus::GraphicsPath gp;
            gp.AddEllipse(-S(70), -S(90), S(320), S(230));
            Gdiplus::PathGradientBrush pgb(&gp);
            Gdiplus::Color centerGlow = m_recording ? Gdiplus::Color(26, 239, 68, 68)
                                                    : Gdiplus::Color(22, 34, 197, 94);
            pgb.SetCenterColor(centerGlow);
            Gdiplus::Color edgeCols[1] = { Gdiplus::Color(0, 14, 17, 22) };
            INT cnt = 1;
            pgb.SetSurroundColors(edgeCols, &cnt);
            g.FillPath(&pgb, &gp);
        }

        const float padX  = S(20);
        const float cardW = static_cast<float>(W) - padX * 2.0f;

        Gdiplus::SolidBrush priBrush(COL_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(COL_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(COL_TEXT_MUTED);
        Gdiplus::Pen borderPen(COL_BORDER, S(1.0f));
        Gdiplus::Pen divPen(COL_DIVIDER, S(1.0f));

        // ====================================================================
        // 1. Minimal Header (0 .. 54)
        // ====================================================================
        {
            DrawShareBadgeIcon(g, padX, S(15), S(24));
            g.DrawString(APP_NAME, -1, &fHeader,
                         Gdiplus::RectF(padX + S(34), S(12), S(180), S(30)), &sfLeft, &priBrush);

            const float btnS   = S(28);
            const float closeX = static_cast<float>(W) - padX - btnS;
            const float minX   = closeX - btnS - S(6);
            const float btnY   = S(13);

            auto drawHdrBtn = [&](HitId id, float bx, bool isClose) {
                addHit(id, bx, btnY, btnS, btnS);
                if (m_hoverId == id || m_downId == id) {
                    Gdiplus::Color c = isClose ? Gdiplus::Color(200, 220, 38, 38) : COL_BTN_HOVER;
                    Gdiplus::SolidBrush hb(c);
                    FillRoundRect(g, hb, bx, btnY, btnS, btnS, S(8));
                }
                Gdiplus::Color ic = (m_hoverId == id && isClose) ? COL_TEXT_PRI : COL_TEXT_SEC;
                Gdiplus::Pen p(ic, S(1.5f));
                p.SetStartCap(Gdiplus::LineCapRound);
                p.SetEndCap(Gdiplus::LineCapRound);
                float cx = bx + btnS * 0.5f;
                float cy = btnY + btnS * 0.5f;
                if (isClose) {
                    float d = S(4.2f);
                    g.DrawLine(&p, cx - d, cy - d, cx + d, cy + d);
                    g.DrawLine(&p, cx + d, cy - d, cx - d, cy + d);
                } else {
                    float d = S(4.8f);
                    g.DrawLine(&p, cx - d, cy + S(1), cx + d, cy + S(1));
                }
            };
            drawHdrBtn(HitId::BtnMinimize, minX,   false);
            drawHdrBtn(HitId::BtnClose,    closeX, true);
        }

        // ====================================================================
        // 2. Slim Controller Status Card (y = 60, h = 64)
        // ====================================================================
        {
            const float cy = S(60);
            const float ch = S(64);
            const float cr = S(16);

            Gdiplus::SolidBrush cardBrush(COL_CARD);
            FillRoundRect(g, cardBrush, padX, cy, cardW, ch, cr);

            Gdiplus::Color bCol = COL_BORDER;
            if (m_recording) bCol = COL_RED_BDR;
            else if (m_status.connected) bCol = COL_GREEN_BDR;
            Gdiplus::Pen statusPen(bCol, S(1.05f));
            DrawRoundRect(g, statusPen, padX, cy, cardW, ch, cr);

            // Clean icon box + live dot
            const float boxS = S(38);
            const float boxX = padX + S(14);
            const float boxY = cy + (ch - boxS) * 0.5f;
            Gdiplus::Color iconBg = m_recording ? COL_RED_BG : (m_status.connected ? COL_GREEN_BG : COL_INPUT_BG);
            Gdiplus::SolidBrush ib(iconBg);
            FillRoundRect(g, ib, boxX, boxY, boxS, boxS, S(11));

            Gdiplus::Color iconFg = m_recording ? COL_RED : (m_status.connected ? COL_TEXT_PRI : COL_TEXT_MUTED);
            DrawControllerVectorIcon(g, boxX + boxS * 0.5f, boxY + boxS * 0.5f, S(24), iconFg);

            Gdiplus::Color dotCol = m_recording ? COL_RED : (m_status.connected ? COL_GREEN : COL_TEXT_MUTED);
            const float dotR = S(4.8f);
            const float dotX = boxX + boxS - S(2);
            const float dotY = boxY + boxS - S(2);
            Gdiplus::SolidBrush ringB(COL_CARD);
            g.FillEllipse(&ringB, dotX - dotR * 1.35f, dotY - dotR * 1.35f, dotR * 2.7f, dotR * 2.7f);
            Gdiplus::SolidBrush dotB(dotCol);
            g.FillEllipse(&dotB, dotX - dotR * 0.85f, dotY - dotR * 0.85f, dotR * 1.7f, dotR * 1.7f);

            // Single crisp status title
            std::wstring headline;
            Gdiplus::Color headCol = COL_TEXT_PRI;
            if (m_recording) {
                wchar_t tbuf[64]{};
                swprintf(tbuf, std::size(tbuf), L"正在录屏 · %02llu:%02llu",
                         static_cast<unsigned long long>(m_recSecs / 60),
                         static_cast<unsigned long long>(m_recSecs % 60));
                headline = tbuf;
                headCol  = COL_RED;
            } else if (m_status.connected) {
                headline = (m_status.connectedCount > 1)
                    ? (L"已连接 " + std::to_wstring(m_status.connectedCount) + L" 个手柄")
                    : L"Xbox 手柄已连接";
            } else {
                headline = L"等待手柄连接";
                headCol  = COL_TEXT_SEC;
            }

            // Right single transport pill
            std::wstring pillText = L"未连接";
            Gdiplus::Color pillBg = COL_INPUT_BG;
            Gdiplus::Color pillFg = COL_TEXT_MUTED;
            if (m_recording) {
                pillText = L"REC";
                pillBg   = COL_RED_BG;
                pillFg   = COL_RED;
            } else if (m_status.connected) {
                pillText = m_status.deviceHint.empty() ? L"已就绪" : m_status.deviceHint;
                pillBg   = COL_GREEN_BG;
                pillFg   = COL_GREEN;
            }

            Gdiplus::RectF pb;
            g.MeasureString(pillText.c_str(), -1, &fPill, Gdiplus::PointF(0, 0), &pb);
            const float pillW = pb.Width + S(18);
            const float pillH = S(22);
            const float pillX = padX + cardW - S(14) - pillW;
            const float pillY = cy + (ch - pillH) * 0.5f;
            DrawPillBadge(g, pillText, fPill, pillX, pillY, pillH, pillBg, pillFg, false, pillFg, sc);

            const float tx = boxX + boxS + S(13);
            const float tw = pillX - tx - S(8);
            Gdiplus::SolidBrush headBrush(headCol);
            g.DrawString(headline.c_str(), -1, &fStatus,
                         Gdiplus::RectF(tx, cy, tw, ch), &sfLeft, &headBrush);
        }

        // ====================================================================
        // 3. Clean Primary Settings Card (y = 136, 4 rows x 50 = 200)
        // ====================================================================
        {
            const float cy   = S(136);
            const float rowH = S(50);
            const float ch   = rowH * 4.0f;
            const float cr   = S(16);

            Gdiplus::SolidBrush cardBrush(COL_CARD);
            FillRoundRect(g, cardBrush, padX, cy, cardW, ch, cr);

            // Row 0: Save Folder (compact folder pill to open + "更改" button)
            {
                const float ry = cy;
                g.DrawString(L"保存位置", -1, &fRowTitle,
                             Gdiplus::RectF(padX + S(16), ry, S(86), rowH), &sfLeft, &priBrush);

                const float btnW = S(50);
                const float btnH = S(28);
                const float btnX = padX + cardW - S(14) - btnW;
                const float btnY = ry + (rowH - btnH) * 0.5f;

                addHit(HitId::BtnBrowse, btnX, btnY, btnW, btnH);
                Gdiplus::Color bCol = (m_downId == HitId::BtnBrowse) ? COL_BTN_PRESS
                                    : (m_hoverId == HitId::BtnBrowse ? COL_BTN_HOVER : COL_BTN_TONAL);
                Gdiplus::SolidBrush bb(bCol);
                FillRoundRect(g, bb, btnX, btnY, btnW, btnH, S(9));
                g.DrawString(L"更改", -1, &fSub, Gdiplus::RectF(btnX, btnY, btnW, btnH), &sfCenter, &priBrush);

                // Clickable short folder name pill (click opens folder)
                const float dirX = padX + S(104);
                const float dirW = btnX - dirX - S(8);
                addHit(HitId::BtnOpenDir, dirX, btnY, dirW, btnH);
                if (m_hoverId == HitId::BtnOpenDir) {
                    Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                    FillRoundRect(g, hb, dirX, btnY, dirW, btnH, S(9));
                }
                std::wstring shortDir = ShortFolderDisplay(m_cfg.saveDir);
                g.DrawString(shortDir.c_str(), -1, &fSub,
                             Gdiplus::RectF(dirX + S(6), btnY, dirW - S(12), btnH),
                             &sfRight, (m_hoverId == HitId::BtnOpenDir) ? &priBrush : &secBrush);
            }

            // Rows 1..3: Core everyday toggle switches
            struct SimpleToggleRow {
                HitId          id;
                const wchar_t* title;
                int            animIdx;
            };
            const SimpleToggleRow coreRows[3] = {
                { HitId::RowToggleRec,       L"长按分享键录屏",     0 },
                { HitId::RowToggleAutoStart, L"开机自动启动",       2 },
                { HitId::RowToggleNotify,    L"截图与录屏浮窗通知", 3 },
            };

            for (int i = 0; i < 3; ++i) {
                const float ry = cy + rowH * (i + 1);
                g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);

                addHit(coreRows[i].id, padX + S(2), ry + S(1), cardW - S(4), rowH - S(2));
                if (m_hoverId == coreRows[i].id) {
                    Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                    FillRoundRect(g, hb, padX + S(6), ry + S(4), cardW - S(12), rowH - S(8), S(10));
                }

                g.DrawString(coreRows[i].title, -1, &fRowTitle,
                             Gdiplus::RectF(padX + S(16), ry, cardW - S(86), rowH), &sfLeft, &priBrush);

                const float swW = S(42);
                const float swH = S(23);
                DrawToggleSwitch(g, padX + cardW - S(16) - swW, ry + (rowH - swH) * 0.5f,
                                 swW, swH, m_toggleAnim[coreRows[i].animIdx]);
            }

            DrawRoundRect(g, borderPen, padX, cy, cardW, ch, cr);
        }

        // ====================================================================
        // 4. Collapsible "高级设置" Card (y = 348, collapsed h = 46, expanded h = 230)
        // ====================================================================
        const float advY = S(348);
        const float advHeaderH = S(46);
        const float advBodyH   = m_advancedOpen ? S(184) : 0.0f;
        const float advTotalH  = advHeaderH + advBodyH;
        {
            const float cr = S(16);
            Gdiplus::SolidBrush cardBrush(COL_CARD);
            FillRoundRect(g, cardBrush, padX, advY, cardW, advTotalH, cr);

            // Header toggle row
            addHit(HitId::RowToggleAdvanced, padX + S(2), advY + S(1), cardW - S(4), advHeaderH - S(2));
            if (m_hoverId == HitId::RowToggleAdvanced) {
                Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                FillRoundRect(g, hb, padX + S(6), advY + S(4), cardW - S(12), advHeaderH - S(8), S(10));
            }

            g.DrawString(L"高级设置", -1, &fRowTitle,
                         Gdiplus::RectF(padX + S(16), advY, S(100), advHeaderH), &sfLeft, &priBrush);

            if (!m_advancedOpen) {
                std::wstring summary = std::to_wstring(m_cfg.recordFps) + L" FPS · "
                                     + (m_cfg.recordSystemAudio ? L"系统声音开" : L"静音录屏");
                g.DrawString(summary.c_str(), -1, &fSub,
                             Gdiplus::RectF(padX + S(110), advY, cardW - S(148), advHeaderH),
                             &sfRight, &mutedBrush);
            }
            DrawChevron(g, padX + cardW - S(22), advY + advHeaderH * 0.5f, S(11),
                        m_advancedOpen, (m_hoverId == HitId::RowToggleAdvanced) ? COL_TEXT_PRI : COL_TEXT_SEC);

            if (m_advancedOpen) {
                float ry = advY + advHeaderH;
                g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);

                // Sub-row 1: System audio toggle (h = 48)
                const float subH = S(48);
                addHit(HitId::RowToggleAudio, padX + S(2), ry + S(1), cardW - S(4), subH - S(2));
                if (m_hoverId == HitId::RowToggleAudio) {
                    Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                    FillRoundRect(g, hb, padX + S(6), ry + S(4), cardW - S(12), subH - S(8), S(10));
                }
                g.DrawString(L"录屏包含系统声音", -1, &fRowTitle,
                             Gdiplus::RectF(padX + S(16), ry, cardW - S(86), subH), &sfLeft, &priBrush);
                const float swW = S(42);
                const float swH = S(23);
                DrawToggleSwitch(g, padX + cardW - S(16) - swW, ry + (subH - swH) * 0.5f,
                                 swW, swH, m_toggleAnim[1]);

                // Helper for segmented pills
                Gdiplus::SolidBrush trackBrush(COL_INPUT_BG);
                auto drawSegment = [&](HitId id, float sx, float sy, float sw, float sh,
                                       const wchar_t* text, bool active) {
                    addHit(id, sx, sy, sw, sh);
                    if (active) {
                        Gdiplus::SolidBrush ab(COL_GREEN_DARK);
                        FillRoundRect(g, ab, sx, sy, sw, sh, S(7));
                    } else if (m_hoverId == id) {
                        Gdiplus::SolidBrush hb(COL_CARD_HOVER);
                        FillRoundRect(g, hb, sx, sy, sw, sh, S(7));
                    }
                    Gdiplus::SolidBrush tb(active ? COL_TEXT_PRI : COL_TEXT_SEC);
                    g.DrawString(text, -1, active ? &fBtnNorm : &fSub,
                                 Gdiplus::RectF(sx, sy, sw, sh), &sfCenter, &tb);
                };

                // Sub-row 2: FPS selector (h = 48)
                ry += subH;
                g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);
                g.DrawString(L"录屏帧率", -1, &fRowTitle,
                             Gdiplus::RectF(padX + S(16), ry, S(100), subH), &sfLeft, &priBrush);
                {
                    const float tw = S(144);
                    const float th = S(28);
                    const float tx = padX + cardW - S(16) - tw;
                    const float ty = ry + (subH - th) * 0.5f;
                    FillRoundRect(g, trackBrush, tx, ty, tw, th, S(9));
                    const float p  = S(3);
                    const float sw = (tw - p * 2.0f) * 0.5f;
                    drawSegment(HitId::SegFps30, tx + p,      ty + p, sw, th - p * 2.0f, L"30 FPS", m_cfg.recordFps == 30);
                    drawSegment(HitId::SegFps60, tx + p + sw, ty + p, sw, th - p * 2.0f, L"60 FPS", m_cfg.recordFps == 60);
                }

                // Sub-row 3: Fallback trigger key (h = 48)
                ry += subH;
                g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);
                g.DrawString(L"替代触发键", -1, &fRowTitle,
                             Gdiplus::RectF(padX + S(16), ry, S(100), subH), &sfLeft, &priBrush);
                {
                    const float tw = S(210);
                    const float th = S(28);
                    const float tx = padX + cardW - S(16) - tw;
                    const float ty = ry + (subH - th) * 0.5f;
                    FillRoundRect(g, trackBrush, tx, ty, tw, th, S(9));
                    const float p  = S(3);
                    const float sw = (tw - p * 2.0f) / 3.0f;
                    drawSegment(HitId::SegFbNone,     tx + p,          ty + p, sw, th - p * 2.0f, L"关闭",   m_cfg.fallbackMode == FALLBACK_NONE);
                    drawSegment(HitId::SegFbViewMenu, tx + p + sw,     ty + p, sw, th - p * 2.0f, L"双键",   m_cfg.fallbackMode == FALLBACK_VIEW_MENU);
                    drawSegment(HitId::SegFbGuide,    tx + p + sw * 2, ty + p, sw, th - p * 2.0f, L"西瓜键", m_cfg.fallbackMode == FALLBACK_GUIDE);
                }

                // Sub-row 4: Quiet technical info footer (h = 40)
                ry += subH;
                g.DrawLine(&divPen, padX + S(16), ry, padX + cardW - S(16), ry);
                std::wstring techInfo = L"监听引擎：";
                if (m_status.gameInputActive) techInfo += L"GameInput";
                else if (m_status.rawInputActive) techInfo += L"蓝牙 HID";
                else techInfo += L"未就绪";
                techInfo += m_status.watchdogActive ? L"  ·  崩溃守护：运行中" : L"  ·  独立模式";
                g.DrawString(techInfo.c_str(), -1, &fSub,
                             Gdiplus::RectF(padX + S(16), ry, cardW - S(32), S(40)), &sfLeft, &mutedBrush);
            }

            DrawRoundRect(g, borderPen, padX, advY, cardW, advTotalH, cr);
        }

        // ====================================================================
        // 5. Clean Bottom Action Bar (y = advY + advTotalH + 14, h = 38)
        // ====================================================================
        {
            const float by = advY + advTotalH + S(14);
            const float bh = S(38);
            const float br = S(11);

            auto drawActionBtn = [&](HitId id, float bx, float bw, const wchar_t* label,
                                     const Gdiplus::Color& normalBg,
                                     const Gdiplus::Color& hoverBg,
                                     const Gdiplus::Color& fg,
                                     bool boldFont) {
                addHit(id, bx, by, bw, bh);
                Gdiplus::Color bg = (m_hoverId == id || m_downId == id) ? hoverBg : normalBg;
                Gdiplus::SolidBrush b(bg);
                FillRoundRect(g, b, bx, by, bw, bh, br);
                Gdiplus::SolidBrush t(fg);
                g.DrawString(label, -1, boldFont ? &fBtn : &fBtnNorm,
                             Gdiplus::RectF(bx, by, bw, bh), &sfCenter, &t);
            };

            const float wShot = S(66);
            const float wRec  = S(66);
            const float wExit = S(54);
            const float wHide = S(118);
            const float gap   = S(8);

            drawActionBtn(HitId::BtnTestShot, padX, wShot, L"截图",
                          COL_BTN_TONAL, COL_BTN_HOVER, COL_TEXT_PRI, false);

            drawActionBtn(HitId::BtnTestRec, padX + wShot + gap, wRec,
                          m_recording ? L"停止" : L"录屏",
                          m_recording ? COL_RED : COL_BTN_TONAL,
                          m_recording ? COL_RED_HOVER : COL_BTN_HOVER,
                          COL_TEXT_PRI, m_recording);

            const float hideX = padX + cardW - wHide;
            const float exitX = hideX - gap - wExit;

            drawActionBtn(HitId::BtnExit, exitX, wExit, L"退出",
                          Gdiplus::Color(0, 0, 0, 0), COL_RED_BG,
                          (m_hoverId == HitId::BtnExit) ? COL_RED : COL_TEXT_SEC, false);

            drawActionBtn(HitId::BtnHideTray, hideX, wHide, L"隐藏到托盘",
                          COL_GREEN_DARK, COL_GREEN_HOVER,
                          Gdiplus::Color(255, 255, 255, 255), true);
        }
    }

    BitBlt(hdc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(m_hwnd, &ps);
}

#include "overlay.h"

#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t OVERLAY_WND_CLASS[] = L"XboxShareCap_MinimalOverlayWnd";
constexpr float   OV_PAD              = 20.0f;
constexpr float   OV_PANEL_W          = 780.0f;
constexpr float   OV_PANEL_H          = 178.0f;
constexpr float   OV_LOGICAL_W        = OV_PANEL_W + OV_PAD * 2.0f;
constexpr float   OV_LOGICAL_H        = OV_PANEL_H + OV_PAD * 2.0f;

// Restrained Neutral Dark Grey + Xbox Green Palette
const Gdiplus::Color OV_BG          (246,  17,  18,  20); // #111214
const Gdiplus::Color OV_BORDER      (235,  44,  48,  54); // #2C3036
const Gdiplus::Color OV_TILE_BG     (255,  26,  28,  32); // #1A1C20
const Gdiplus::Color OV_TILE_SEL    (255,  26,  42,  31); // subtle Xbox-green-tinted grey
const Gdiplus::Color OV_DIVIDER     (255,  36,  39,  44);

const Gdiplus::Color OV_TEXT_PRI    (255, 245, 246, 248);
const Gdiplus::Color OV_TEXT_SEC    (255, 152, 158, 168);

const Gdiplus::Color OV_GREEN       (255,  34, 197,  94); // #22C55E
const Gdiplus::Color OV_GREEN_XBOX  (255,  16, 124,  16); // #107C10
const Gdiplus::Color OV_RED         (255, 220,  68,  68);
const Gdiplus::Color OV_RED_BG      (255,  56,  24,  26);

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

UINT QueryOvMonitorDpi(HMONITOR mon) {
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

void DrawOvAppIcon(Gdiplus::Graphics& g, HINSTANCE hInst, float x, float y, float s) {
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

// Clean TV / Big Picture display with gamepad play mark
void DrawSteamBigPictureIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.085f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.92f, h = s * 0.62f;
    const float x = cx - w * 0.5f, y = cy - h * 0.5f - s * 0.05f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.12f);
    // TV stand base
    g.DrawLine(&pen, cx - w * 0.22f, y + h + s * 0.14f, cx + w * 0.22f, y + h + s * 0.14f);
    g.DrawLine(&pen, cx, y + h, cx, y + h + s * 0.14f);
    // Inner play triangle
    Gdiplus::SolidBrush fill(col);
    float pcy = y + h * 0.5f;
    Gdiplus::PointF tri[3] = {
        { cx - s * 0.09f, pcy - s * 0.12f },
        { cx - s * 0.09f, pcy + s * 0.12f },
        { cx + s * 0.14f, pcy             },
    };
    g.FillPolygon(&fill, tri, 3);
}

// Dual-pane commander icon representing PadCommander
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
    m_dpi = QueryOvMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) area = mi.rcMonitor;

    const float monW = static_cast<float>(area.right - area.left);
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;
    float maxScaleW  = (monW * 0.94f) / OV_LOGICAL_W;
    m_scale = std::min(dpiScale, maxScaleW);
    if (m_scale < 0.70f) m_scale = 0.70f;

    const int w = Si(OV_LOGICAL_W);
    const int h = Si(OV_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + Si(28);
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void OverlayWindow::Show() {
    if (!m_hwnd) return;
    PositionOnActiveMonitor();
    m_visible    = true;
    m_mode       = Mode::MainMenu;
    m_selected   = 0;
    m_confirmSel = 0;
    m_hoverIdx   = -1;
    m_downIdx    = -1;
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
    m_mode    = Mode::MainMenu;
    m_downIdx = -1;
    KillTimer(m_hwnd, TIMER_OVERLAY_CLOCK);
    KillTimer(m_hwnd, TIMER_OVERLAY_ANIM);
    ShowWindow(m_hwnd, SW_HIDE);
    if (m_cb.onClosed) m_cb.onClosed();
}

void OverlayWindow::SetForegroundTarget(const ForegroundTargetInfo& target) {
    m_target = target;
}

void OverlayWindow::HandleBack() {
    if (!m_visible) return;
    if (m_mode != Mode::MainMenu) {
        m_mode     = Mode::MainMenu;
        m_hoverIdx = -1;
        m_downIdx  = -1;
        RenderLayered();
    } else {
        Hide();
    }
}

void OverlayWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible) return;
    if (m_mode == Mode::ConfirmKill) {
        if (key == OVNAV_LEFT || key == OVNAV_RIGHT) {
            m_confirmSel = 1 - m_confirmSel;
            RenderLayered();
        } else if (key == OVNAV_A) {
            ExecuteConfirmAction(m_confirmSel);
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
            RenderLayered();
            break;
        case OVNAV_RIGHT:
            m_selected = (m_selected + 1) % ACT_COUNT;
            RenderLayered();
            break;
        case OVNAV_A:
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
            Hide();
            if (m_cb.onScreenshot) m_cb.onScreenshot();
            break;
        case ACT_RECORD:
            Hide();
            if (m_cb.onToggleRecording) m_cb.onToggleRecording();
            break;
        case ACT_STEAM_BP:
            Hide();
            if (m_cb.onLaunchSteamBigPicture) m_cb.onLaunchSteamBigPicture();
            break;
        case ACT_FILE_MANAGER:
            Hide();
            if (m_cb.onOpenFileManager) m_cb.onOpenFileManager();
            break;
        case ACT_KILL_GAME:
            m_hoverIdx = -1;
            m_downIdx  = -1;
            if (m_target.killable && m_target.pid != 0) {
                m_mode       = Mode::ConfirmKill;
                m_confirmSel = 0; // Default to Cancel for safety
            } else {
                m_mode       = Mode::KillUnavailable;
                m_confirmSel = 0;
            }
            RenderLayered();
            break;
        case ACT_CLOSE_OVERLAY:
            Hide();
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
        m_mode     = Mode::MainMenu;
        m_hoverIdx = -1;
        m_downIdx  = -1;
        RenderLayered();
    }
}

int OverlayWindow::HitTestButton(int x, int y) const {
    POINT pt{x, y};
    if (m_mode == Mode::MainMenu) {
        for (int i = 0; i < ACT_COUNT; ++i) {
            if (PtInRect(&m_tileRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::ConfirmKill) {
        for (int i = 0; i < 2; ++i) {
            if (PtInRect(&m_confirmRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::KillUnavailable) {
        if (PtInRect(&m_confirmRects[0], pt)) return 0;
    }
    return -1;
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
            int idx = HitTestButton(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (idx != m_hoverIdx) {
                m_hoverIdx = idx;
                if (idx >= 0) {
                    if (m_mode == Mode::MainMenu) m_selected = idx;
                    else if (m_mode == Mode::ConfirmKill) m_confirmSel = idx;
                }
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

        case WM_LBUTTONDOWN: {
            int idx = HitTestButton(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            m_downIdx = idx;
            if (idx >= 0) {
                if (m_mode == Mode::MainMenu) m_selected = idx;
                else if (m_mode == Mode::ConfirmKill) m_confirmSel = idx;
                SetCapture(m_hwnd);
                RenderLayered();
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            int down = m_downIdx;
            m_downIdx = -1;
            if (GetCapture() == m_hwnd) ReleaseCapture();
            int up = HitTestButton(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (down >= 0 && down == up) {
                if (m_mode == Mode::MainMenu) ExecuteMainAction(up);
                else if (m_mode == Mode::ConfirmKill) ExecuteConfirmAction(up);
                else HandleBack();
            } else if (m_visible) {
                RenderLayered();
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
                SetCursor(LoadCursorW(nullptr, HitTestButton(pt.x, pt.y) >= 0 ? IDC_HAND : IDC_ARROW));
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
        const float pr = S(22);

        // Soft neutral drop shadow
        for (int i = 4; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 3.0f);
            float yOff   = S(static_cast<float>(i) * 1.4f);
            BYTE  alpha  = static_cast<BYTE>(14 + (5 - i) * 7);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            OvFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.25f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.35f);
        }

        // Clean neutral dark grey glass surface
        Gdiplus::SolidBrush panelBrush(OV_BG);
        OvFillRoundRect(g, panelBrush, px, py, pw, ph, pr);
        Gdiplus::Pen borderPen((m_mode == Mode::ConfirmKill) ? OV_RED : OV_BORDER, S(1.1f));
        OvDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        // Crisp large typography
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle(&ff, S(17.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fClock(&ff, S(24.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fDate (&ff, S(13.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fTile (&ff, S(14.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBtn  (&ff, S(16.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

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

        Gdiplus::SolidBrush priBrush(OV_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(OV_TEXT_SEC);
        Gdiplus::SolidBrush redBrush(OV_RED);

        const float padX = S(22);

        // ====================================================================
        // Clean Top Strip: Icon + Title ONLY (left) | Large Clock (right)
        // ====================================================================
        const float hdrH = S(62);
        if (m_mode == Mode::ConfirmKill) {
            std::wstring target = !m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle;
            std::wstring heading = L"结束进程：" + target;
            g.DrawString(heading.c_str(), -1, &fTitle,
                         Gdiplus::RectF(px + padX, py, pw - S(230), hdrH), &sfLeft, &redBrush);
        } else if (m_mode == Mode::KillUnavailable) {
            g.DrawString(L"当前无可结束的游戏进程", -1, &fTitle,
                         Gdiplus::RectF(px + padX, py, pw - S(230), hdrH), &sfLeft, &priBrush);
        } else {
            DrawOvAppIcon(g, m_hInst, px + padX, py + (hdrH - S(28)) * 0.5f, S(28));
            g.DrawString(L"Xbox 浮层", -1, &fTitle,
                         Gdiplus::RectF(px + padX + S(38), py, S(260), hdrH), &sfLeft, &priBrush);
        }

        // Large legible clock + date
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t timeStr[16]{};
        swprintf(timeStr, std::size(timeStr), L"%02u:%02u", st.wHour, st.wMinute);
        wchar_t dateStr[32]{};
        swprintf(dateStr, std::size(dateStr), L"%u月%u日 %ls", st.wMonth, st.wDay, WeekdayNameZh(st.wDayOfWeek));

        g.DrawString(dateStr, -1, &fDate,
                     Gdiplus::RectF(px + pw - padX - S(210), py + S(2), S(116), hdrH), &sfRight, &secBrush);
        g.DrawString(timeStr, -1, &fClock,
                     Gdiplus::RectF(px + pw - padX - S(86), py, S(86), hdrH), &sfRight, &priBrush);

        // Subtle divider
        Gdiplus::Pen divPen(OV_DIVIDER, S(1.0f));
        g.DrawLine(&divPen, px + padX, py + hdrH, px + pw - padX, py + hdrH);

        // ====================================================================
        // Clean Action Tiles Area (y = py + 76, h = 82)
        // ====================================================================
        const float innerX = px + padX;
        const float innerW = pw - padX * 2.0f;
        const float bodyY  = py + hdrH + S(14);
        const float bodyH  = S(84);

        if (m_mode == Mode::ConfirmKill) {
            const float gap  = S(14);
            const float btnW = (innerW - gap) * 0.5f;
            for (int i = 0; i < 2; ++i) {
                const float bx = innerX + i * (btnW + gap);
                m_confirmRects[i] = { static_cast<LONG>(bx), static_cast<LONG>(bodyY),
                                      static_cast<LONG>(bx + btnW), static_cast<LONG>(bodyY + bodyH) };
                const bool sel      = (i == m_confirmSel);
                const bool isDanger = (i == 1);

                Gdiplus::Color fillCol = isDanger ? (sel ? OV_RED : OV_RED_BG)
                                                  : (sel ? OV_TILE_SEL : OV_TILE_BG);
                Gdiplus::SolidBrush bb(fillCol);
                OvFillRoundRect(g, bb, bx, bodyY, btnW, bodyH, S(14));

                Gdiplus::Pen bp(isDanger ? OV_RED : (sel ? OV_GREEN : OV_BORDER), sel ? S(2.0f) : S(1.0f));
                OvDrawRoundRect(g, bp, bx, bodyY, btnW, bodyH, S(14));

                g.DrawString(isDanger ? L"确认结束" : L"取消", -1, &fBtn,
                             Gdiplus::RectF(bx, bodyY, btnW, bodyH), &sfCenter,
                             (sel || isDanger) ? &priBrush : &secBrush);
            }
        } else if (m_mode == Mode::KillUnavailable) {
            const float btnW = S(220);
            const float bx   = innerX + (innerW - btnW) * 0.5f;
            const float by   = bodyY + S(14);
            const float bh   = S(54);
            m_confirmRects[0] = { static_cast<LONG>(bx), static_cast<LONG>(by),
                                  static_cast<LONG>(bx + btnW), static_cast<LONG>(by + bh) };
            m_confirmRects[1] = {0, 0, 0, 0};
            Gdiplus::SolidBrush bb(OV_TILE_SEL);
            OvFillRoundRect(g, bb, bx, by, btnW, bh, S(14));
            Gdiplus::Pen bp(OV_GREEN, S(1.8f));
            OvDrawRoundRect(g, bp, bx, by, btnW, bh, S(14));
            g.DrawString(L"返回", -1, &fBtn, Gdiplus::RectF(bx, by, btnW, bh), &sfCenter, &priBrush);
        } else {
            const float gap   = S(12);
            const float tileW = (innerW - gap * static_cast<float>(ACT_COUNT - 1)) / static_cast<float>(ACT_COUNT);
            const float tileR = S(14);

            const wchar_t* labels[ACT_COUNT] = {
                L"截图",
                L"录屏",
                L"Steam 大屏幕",
                L"文件管理",
                L"结束游戏",
                L"关闭浮窗"
            };

            for (int i = 0; i < ACT_COUNT; ++i) {
                const float tx = innerX + i * (tileW + gap);
                m_tileRects[i] = { static_cast<LONG>(tx), static_cast<LONG>(bodyY),
                                   static_cast<LONG>(tx + tileW), static_cast<LONG>(bodyY + bodyH) };
                const bool sel = (i == m_selected);

                Gdiplus::SolidBrush tb(sel ? OV_TILE_SEL : OV_TILE_BG);
                OvFillRoundRect(g, tb, tx, bodyY, tileW, bodyH, tileR);

                Gdiplus::Pen bp(sel ? OV_GREEN : OV_BORDER, sel ? S(2.0f) : S(1.0f));
                OvDrawRoundRect(g, bp, tx, bodyY, tileW, bodyH, tileR);

                Gdiplus::Color iconCol = sel ? OV_GREEN : OV_TEXT_SEC;
                const float icx = tx + tileW * 0.5f;
                const float icy = bodyY + S(31);
                const float ics = S(26);
                switch (i) {
                    case ACT_SCREENSHOT:    DrawCameraIcon         (g, icx, icy, ics, iconCol); break;
                    case ACT_RECORD:        DrawRecordIcon         (g, icx, icy, ics, iconCol); break;
                    case ACT_STEAM_BP:      DrawSteamBigPictureIcon(g, icx, icy, ics, iconCol); break;
                    case ACT_FILE_MANAGER:  DrawDualPaneIcon       (g, icx, icy, ics, iconCol); break;
                    case ACT_KILL_GAME:     DrawKillGameIcon       (g, icx, icy, ics, iconCol); break;
                    case ACT_CLOSE_OVERLAY: DrawCloseIcon          (g, icx, icy, ics, iconCol); break;
                }

                g.DrawString(labels[i], -1, &fTile,
                             Gdiplus::RectF(tx + S(4), bodyY + S(52), tileW - S(8), S(24)),
                             &sfCenter, sel ? &priBrush : &secBrush);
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

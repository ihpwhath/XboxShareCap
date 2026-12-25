#include "overlay.h"

#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t OVERLAY_WND_CLASS[] = L"XboxShareCap_GameBarOverlayWnd";
constexpr float   OV_PAD              = 18.0f; // Drop-shadow padding around panel
constexpr float   OV_PANEL_W          = 736.0f;
constexpr float   OV_PANEL_H          = 156.0f;
constexpr float   OV_LOGICAL_W        = OV_PANEL_W + OV_PAD * 2.0f;
constexpr float   OV_LOGICAL_H        = OV_PANEL_H + OV_PAD * 2.0f;

// Palette matching SettingsWindow (Obsidian Glass + Xbox Emerald)
const Gdiplus::Color OV_BG             (238,  16,  20,  27); // Translucent obsidian glass
const Gdiplus::Color OV_BORDER         (210,  48,  58,  74);
const Gdiplus::Color OV_TILE_BG        (220,  26,  33,  44);
const Gdiplus::Color OV_TILE_SEL       (245,  34,  44,  58);
const Gdiplus::Color OV_TILE_REC_BG    ( 75, 239,  68,  68);
const Gdiplus::Color OV_TILE_KILL_BG   ( 70, 245, 158,  11);
const Gdiplus::Color OV_TILE_EXIT_BG   ( 65, 239,  68,  68);
const Gdiplus::Color OV_DANGER_BTN_SEL (210, 220,  38,  38);
const Gdiplus::Color OV_DANGER_BTN_BG  ( 72, 239,  68,  68);

const Gdiplus::Color OV_TEXT_PRI       (255, 245, 248, 252);
const Gdiplus::Color OV_TEXT_SEC       (255, 148, 163, 184);
const Gdiplus::Color OV_TEXT_MUTED     (255, 110, 125, 148);

const Gdiplus::Color OV_GREEN          (255,  34, 197,  94);
const Gdiplus::Color OV_GREEN_DARK     (255,  22, 163,  74);
const Gdiplus::Color OV_GREEN_GLOW     ( 46,  34, 197,  94);
const Gdiplus::Color OV_AMBER          (255, 245, 158,  11);
const Gdiplus::Color OV_AMBER_DARK     (255, 217, 119,   6);
const Gdiplus::Color OV_AMBER_GLOW     ( 48, 245, 158,  11);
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
        if (fn && SUCCEEDED(fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 72) {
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

// Vector icons for the 5 overlay action tiles
void DrawTileCameraIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.085f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.92f;
    const float h = s * 0.64f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f + s * 0.06f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.14f);
    // Top viewfinder bump
    Gdiplus::PointF bump[4] = {
        { cx - w * 0.24f, y },
        { cx - w * 0.14f, y - h * 0.24f },
        { cx + w * 0.14f, y - h * 0.24f },
        { cx + w * 0.24f, y }
    };
    g.DrawLines(&pen, bump, 4);
    // Lens circle
    float lr = h * 0.26f;
    g.DrawEllipse(&pen, cx - lr, y + h * 0.5f - lr, lr * 2, lr * 2);
}

void DrawTileRecordIcon(Gdiplus::Graphics& g, float cx, float cy, float s, bool recording, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.085f));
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

void DrawTileFolderIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.085f));
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const float w = s * 0.90f;
    const float h = s * 0.68f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    Gdiplus::GraphicsPath p;
    p.AddLine(x, y + h * 0.20f, x, y + h * 0.88f);
    p.AddLine(x, y + h * 0.88f, x + w, y + h * 0.88f);
    p.AddLine(x + w, y + h * 0.88f, x + w, y + h * 0.22f);
    p.AddLine(x + w, y + h * 0.22f, x + w * 0.46f, y + h * 0.22f);
    p.AddLine(x + w * 0.46f, y + h * 0.22f, x + w * 0.36f, y + h * 0.04f);
    p.AddLine(x + w * 0.36f, y + h * 0.04f, x, y + h * 0.04f);
    p.CloseFigure();
    g.DrawPath(&pen, &p);
}

// 4-tile grid / drive browser icon for Gamepad File Manager
void DrawTileBrowserIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.085f));
    const float box = s * 0.34f;
    const float gap = s * 0.14f;
    const float ox  = cx - box - gap * 0.5f;
    const float oy  = cy - box - gap * 0.5f;
    const float r   = s * 0.08f;
    OvDrawRoundRect(g, pen, ox,           oy,           box, box, r);
    OvDrawRoundRect(g, pen, ox + box + gap, oy,         box, box, r);
    OvDrawRoundRect(g, pen, ox,           oy + box + gap, box, box, r);
    OvDrawRoundRect(g, pen, ox + box + gap, oy + box + gap, box, box, r);
}

// Application window frame with an X inside: clearly conveys "close/kill current game"
void DrawTileKillIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.5f, s * 0.085f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);

    const float w = s * 0.88f;
    const float h = s * 0.72f;
    const float x = cx - w * 0.5f;
    const float y = cy - h * 0.5f;
    OvDrawRoundRect(g, pen, x, y, w, h, s * 0.14f);
    // Title bar divider
    g.DrawLine(&pen, x, y + h * 0.26f, x + w, y + h * 0.26f);
    // Bold X in center of window body
    float xcy = y + h * 0.63f;
    float xr  = s * 0.14f;
    g.DrawLine(&pen, cx - xr, xcy - xr, cx + xr, xcy + xr);
    g.DrawLine(&pen, cx + xr, xcy - xr, cx - xr, xcy + xr);
}

void DrawTileExitIcon(Gdiplus::Graphics& g, float cx, float cy, float s, const Gdiplus::Color& col) {
    Gdiplus::Pen pen(col, std::max(1.6f, s * 0.09f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    float r = s * 0.36f;
    // Power symbol open arc + top vertical stem
    g.DrawArc(&pen, cx - r, cy - r + s * 0.03f, r * 2, r * 2, -52.0f, 284.0f);
    g.DrawLine(&pen, cx, cy - r - s * 0.08f, cx, cy - s * 0.04f);
}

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

const wchar_t* WeekdayNameZh(WORD wDayOfWeek) {
    static const wchar_t* kDays[7] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    return (wDayOfWeek < 7) ? kDays[wDayOfWeek] : L"";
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

    // WS_EX_NOACTIVATE keeps fullscreen/borderless games focused when HUD pops up!
    // WS_EX_LAYERED enables UpdateLayeredWindow per-pixel translucency + smooth drop shadow.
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

    const int w = Si(OV_LOGICAL_W);
    const int h = Si(OV_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + Si(24);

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
    m_fadeAlpha  = 0.15f;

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

void OverlayWindow::Toggle() {
    if (m_visible) Hide();
    else Show();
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

void OverlayWindow::MoveSelection(int delta) {
    if (!m_visible) return;
    if (m_mode == Mode::MainMenu) {
        m_selected = (m_selected + delta + ACT_COUNT) % ACT_COUNT;
    } else if (m_mode == Mode::ConfirmKill) {
        m_confirmSel = (m_confirmSel + delta + 2) % 2;
    }
    RenderLayered();
}

void OverlayWindow::ConfirmSelection() {
    if (!m_visible) return;
    if (m_mode == Mode::MainMenu) {
        ExecuteMainAction(m_selected);
    } else if (m_mode == Mode::ConfirmKill) {
        ExecuteConfirmAction(m_confirmSel);
    } else if (m_mode == Mode::KillUnavailable) {
        m_mode = Mode::MainMenu;
        m_hoverIdx = -1;
        RenderLayered();
    }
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
        case ACT_FILE_BROWSER:
            Hide();
            if (m_cb.onOpenFileBrowser) m_cb.onOpenFileBrowser();
            break;
        case ACT_FOLDER:
            Hide();
            if (m_cb.onOpenFolder) m_cb.onOpenFolder();
            break;
        case ACT_KILL_GAME:
            // Require explicit second confirmation before terminating foreground process
            m_hoverIdx = -1;
            m_downIdx  = -1;
            if (m_target.killable && m_target.pid != 0) {
                m_mode       = Mode::ConfirmKill;
                m_confirmSel = 0; // Default to "Cancel" so accidental double-tap on A is safe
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
        // Cancel -> return cleanly to main overlay menu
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
            // Never steal focus from the game underneath even when clicked with mouse!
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
                if (m_mode == Mode::MainMenu) {
                    ExecuteMainAction(up);
                } else if (m_mode == Mode::ConfirmKill) {
                    ExecuteConfirmAction(up);
                } else if (m_mode == Mode::KillUnavailable) {
                    HandleBack();
                }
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
                bool hand = (HitTestButton(pt.x, pt.y) >= 0);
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
    bmi.bmiHeader.biHeight      = -H; // top-down 32bpp premultiplied ARGB
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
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

        const bool inDangerMode = (m_mode == Mode::ConfirmKill);
        const bool inWarnMode   = (m_mode == Mode::KillUnavailable);

        // Soft multi-layer ambient drop shadow
        for (int i = 4; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 3.0f);
            float yOff   = S(static_cast<float>(i) * 1.4f);
            BYTE  alpha  = static_cast<BYTE>(14 + (5 - i) * 6);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            OvFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.3f + yOff,
                            pw + spread, ph + spread * 0.8f, pr + spread * 0.35f);
        }

        // Main translucent obsidian glass panel
        Gdiplus::SolidBrush panelBrush(OV_BG);
        OvFillRoundRect(g, panelBrush, px, py, pw, ph, pr);

        // Subtle top-left accent glow inside panel
        {
            Gdiplus::GraphicsPath clip;
            OvAddRoundRect(clip, px, py, pw, ph, pr);
            g.SetClip(&clip);

            Gdiplus::GraphicsPath glowPath;
            glowPath.AddEllipse(px - S(40), py - S(70), S(320), S(160));
            Gdiplus::PathGradientBrush pgb(&glowPath);
            Gdiplus::Color glowCol = OV_GREEN_GLOW;
            if (inDangerMode || m_recording) glowCol = OV_RED_GLOW;
            else if (inWarnMode) glowCol = OV_AMBER_GLOW;
            pgb.SetCenterColor(glowCol);
            Gdiplus::Color edge[1] = { Gdiplus::Color(0, 16, 20, 27) };
            INT cnt = 1;
            pgb.SetSurroundColors(edge, &cnt);
            g.FillPath(&pgb, &glowPath);
            g.ResetClip();
        }

        // Crisp 1px glass border
        Gdiplus::Color brdCol = OV_BORDER;
        if (inDangerMode || m_recording) brdCol = Gdiplus::Color(175, 239, 68, 68);
        else if (inWarnMode) brdCol = Gdiplus::Color(165, 245, 158, 11);
        Gdiplus::Pen borderPen(brdCol, S(1.1f));
        OvDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        // Typography
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fBrand (&ff, S(13.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fClock (&ff, S(21.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fDate  (&ff, S(11.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fTile  (&ff, S(12.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fBtn   (&ff, S(14.0f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fHint  (&ff, S(10.8f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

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
        sfCenter.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        // ====================================================================
        // Top HUD Strip: Status / Confirmation Header (Left) | Live Clock (Right)
        // ====================================================================
        const float topY = py + S(12);
        const float headerTextW = pw - S(220);

        Gdiplus::SolidBrush priBrush(OV_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(OV_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(OV_TEXT_MUTED);
        Gdiplus::SolidBrush redBrush(OV_RED);
        Gdiplus::SolidBrush amberBrush(OV_AMBER);

        if (m_mode == Mode::ConfirmKill) {
            DrawAlertBadge(g, px + S(18), topY + S(4), S(24), true);
            g.DrawString(L"确认强制结束当前游戏进程？", -1, &fBrand,
                         Gdiplus::RectF(px + S(50), topY + S(1), headerTextW, S(20)), &sfLeft, &redBrush);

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

            g.DrawString(targetDesc.c_str(), -1, &fHint,
                         Gdiplus::RectF(px + S(50), topY + S(20), headerTextW, S(16)), &sfLeft, &secBrush);
        } else if (m_mode == Mode::KillUnavailable) {
            DrawAlertBadge(g, px + S(18), topY + S(4), S(24), false);
            g.DrawString(L"无可结束的前台游戏进程", -1, &fBrand,
                         Gdiplus::RectF(px + S(50), topY + S(1), headerTextW, S(20)), &sfLeft, &amberBrush);
            std::wstring reason = !m_target.blockedReason.empty()
                                ? m_target.blockedReason
                                : L"当前前台为系统桌面或本程序，已保护防误杀";
            g.DrawString(reason.c_str(), -1, &fHint,
                         Gdiplus::RectF(px + S(50), topY + S(20), headerTextW, S(16)), &sfLeft, &secBrush);
        } else {
            DrawMiniXboxBadge(g, px + S(18), topY + S(4), S(24), m_recording);
            if (m_recording) {
                wchar_t recBuf[64]{};
                swprintf(recBuf, std::size(recBuf), L"正在录屏 · %02llu:%02llu",
                         static_cast<unsigned long long>(m_recSecs / 60),
                         static_cast<unsigned long long>(m_recSecs % 60));
                g.DrawString(recBuf, -1, &fBrand,
                             Gdiplus::RectF(px + S(50), topY + S(1), headerTextW, S(20)), &sfLeft, &redBrush);
            } else {
                g.DrawString(L"Xbox 快捷浮层", -1, &fBrand,
                             Gdiplus::RectF(px + S(50), topY + S(1), headerTextW, S(20)), &sfLeft, &priBrush);
            }
            g.DrawString(L"方向键选择 · A 确认 · B / Xbox 关闭", -1, &fHint,
                         Gdiplus::RectF(px + S(50), topY + S(20), headerTextW, S(16)), &sfLeft, &mutedBrush);
        }

        // Live digital clock & date on the right
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t timeStr[32]{};
        swprintf(timeStr, std::size(timeStr), L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
        wchar_t dateStr[48]{};
        swprintf(dateStr, std::size(dateStr), L"%u月%u日 %ls", st.wMonth, st.wDay, WeekdayNameZh(st.wDayOfWeek));

        g.DrawString(timeStr, -1, &fClock,
                     Gdiplus::RectF(px + pw - S(190), topY - S(2), S(172), S(25)), &sfRight, &priBrush);
        g.DrawString(dateStr, -1, &fDate,
                     Gdiplus::RectF(px + pw - S(190), topY + S(22), S(172), S(16)), &sfRight, &secBrush);

        // Subtle divider line
        Gdiplus::Pen divPen(Gdiplus::Color(110, 56, 68, 86), S(1.0f));
        g.DrawLine(&divPen, px + S(18), py + S(56), px + pw - S(18), py + S(56));

        const float innerX = px + S(18);
        const float innerW = pw - S(36);
        const float bodyY  = py + S(66);
        const float bodyH  = S(74);

        if (m_mode == Mode::ConfirmKill) {
            // ================================================================
            // Two-Step Confirmation Buttons (Cancel [default] | Confirm Kill)
            // ================================================================
            const float btnGap = S(14);
            const float btnW   = (innerW - btnGap) * 0.5f;
            const float btnR   = S(14);

            for (int i = 0; i < 2; ++i) {
                const float bx = innerX + i * (btnW + btnGap);
                m_confirmRects[i] = {
                    static_cast<LONG>(bx),
                    static_cast<LONG>(bodyY),
                    static_cast<LONG>(bx + btnW),
                    static_cast<LONG>(bodyY + bodyH)
                };

                const bool sel      = (i == m_confirmSel);
                const bool isDanger = (i == 1);

                Gdiplus::Color fillCol = isDanger
                    ? (sel ? OV_DANGER_BTN_SEL : OV_DANGER_BTN_BG)
                    : (sel ? OV_TILE_SEL       : OV_TILE_BG);
                Gdiplus::SolidBrush bb(fillCol);
                OvFillRoundRect(g, bb, bx, bodyY, btnW, bodyH, btnR);

                Gdiplus::Color ringCol = isDanger
                    ? (sel ? Gdiplus::Color(255, 252, 165, 165) : Gdiplus::Color(150, 239, 68, 68))
                    : (sel ? OV_GREEN : Gdiplus::Color(110, 52, 62, 78));
                Gdiplus::Pen bp(ringCol, sel ? S(1.8f) : S(1.0f));
                OvDrawRoundRect(g, bp, bx, bodyY, btnW, bodyH, btnR);

                const wchar_t* title = isDanger ? L"确认强制结束进程" : L"取消";
                const wchar_t* sub   = isDanger ? L"未保存的游戏进度可能会丢失" : L"返回浮层主菜单 (B)";

                Gdiplus::SolidBrush tBrush(isDanger ? (sel ? OV_TEXT_PRI : Gdiplus::Color(255, 254, 202, 202))
                                                    : (sel ? OV_TEXT_PRI : OV_TEXT_SEC));
                Gdiplus::SolidBrush sBrush(isDanger ? Gdiplus::Color(220, 254, 226, 226)
                                                    : OV_TEXT_MUTED);

                g.DrawString(title, -1, &fBtn,
                             Gdiplus::RectF(bx + S(10), bodyY + S(14), btnW - S(20), S(24)),
                             &sfCenter, &tBrush);
                g.DrawString(sub, -1, &fHint,
                             Gdiplus::RectF(bx + S(10), bodyY + S(42), btnW - S(20), S(18)),
                             &sfCenter, &sBrush);
            }
        } else if (m_mode == Mode::KillUnavailable) {
            // Single centered "Return" button
            const float btnW = S(240);
            const float bx   = innerX + (innerW - btnW) * 0.5f;
            const float btnY = bodyY + S(10);
            const float btnH = S(52);
            const float btnR = S(14);
            m_confirmRects[0] = {
                static_cast<LONG>(bx),
                static_cast<LONG>(btnY),
                static_cast<LONG>(bx + btnW),
                static_cast<LONG>(btnY + btnH)
            };
            m_confirmRects[1] = {0, 0, 0, 0};

            Gdiplus::SolidBrush bb(OV_TILE_SEL);
            OvFillRoundRect(g, bb, bx, btnY, btnW, btnH, btnR);
            Gdiplus::Pen bp(OV_AMBER, S(1.6f));
            OvDrawRoundRect(g, bp, bx, btnY, btnW, btnH, btnR);

            g.DrawString(L"返回主菜单 (A / B)", -1, &fBtn,
                         Gdiplus::RectF(bx + S(10), btnY, btnW - S(20), btnH),
                         &sfCenter, &priBrush);
        } else {
            // ================================================================
            // 6 Modern Action Tiles: Screenshot | Record | File Manager | Folder | Kill Game | Exit
            // ================================================================
            const float tileGap = S(10);
            const float tileW   = (innerW - tileGap * static_cast<float>(ACT_COUNT - 1)) / static_cast<float>(ACT_COUNT);
            const float tileR   = S(14);

            const wchar_t* labels[ACT_COUNT] = {
                L"截图",
                m_recording ? L"停止录屏" : L"开始录屏",
                L"文件管理",
                L"截图目录",
                L"结束游戏",
                L"退出程序"
            };

            for (int i = 0; i < ACT_COUNT; ++i) {
                const float tx = innerX + i * (tileW + tileGap);
                m_tileRects[i] = {
                    static_cast<LONG>(tx),
                    static_cast<LONG>(bodyY),
                    static_cast<LONG>(tx + tileW),
                    static_cast<LONG>(bodyY + bodyH)
                };

                const bool selected = (i == m_selected);
                const bool isRecAct = (i == ACT_RECORD && m_recording);
                const bool isKill   = (i == ACT_KILL_GAME);
                const bool isExit   = (i == ACT_EXIT);

                Gdiplus::Color fillCol = selected ? OV_TILE_SEL : OV_TILE_BG;
                if (isRecAct) fillCol = OV_TILE_REC_BG;
                else if (isKill && selected) fillCol = OV_TILE_KILL_BG;
                else if (isExit && selected) fillCol = OV_TILE_EXIT_BG;

                Gdiplus::SolidBrush tb(fillCol);
                OvFillRoundRect(g, tb, tx, bodyY, tileW, bodyH, tileR);

                // Highlight ring on selected / recording tile
                if (selected || isRecAct) {
                    Gdiplus::Color ringCol = OV_GREEN;
                    if (isRecAct || (isExit && selected)) ringCol = OV_RED;
                    else if (isKill && selected) ringCol = OV_AMBER;
                    Gdiplus::Pen rp(ringCol, selected ? S(1.8f) : S(1.2f));
                    OvDrawRoundRect(g, rp, tx, bodyY, tileW, bodyH, tileR);
                } else {
                    Gdiplus::Pen sp(Gdiplus::Color(110, 52, 62, 78), S(1.0f));
                    OvDrawRoundRect(g, sp, tx, bodyY, tileW, bodyH, tileR);
                }

                // Vector icon
                Gdiplus::Color iconCol = OV_TEXT_PRI;
                if (isRecAct || (isExit && selected)) iconCol = OV_RED;
                else if (isKill && selected) iconCol = OV_AMBER;
                else if (selected) iconCol = OV_GREEN;
                else if (isExit) iconCol = OV_TEXT_SEC;

                const float icx = tx + tileW * 0.5f;
                const float icy = bodyY + S(28);
                const float ics = S(24);
                switch (i) {
                    case ACT_SCREENSHOT:   DrawTileCameraIcon (g, icx, icy, ics, iconCol); break;
                    case ACT_RECORD:       DrawTileRecordIcon (g, icx, icy, ics, m_recording, iconCol); break;
                    case ACT_FILE_BROWSER: DrawTileBrowserIcon(g, icx, icy, ics, iconCol); break;
                    case ACT_FOLDER:       DrawTileFolderIcon (g, icx, icy, ics, iconCol); break;
                    case ACT_KILL_GAME:    DrawTileKillIcon   (g, icx, icy, ics, iconCol); break;
                    case ACT_EXIT:         DrawTileExitIcon   (g, icx, icy, ics, iconCol); break;
                }

                // Label
                Gdiplus::Color lblCol = OV_TEXT_SEC;
                if (isRecAct || (isExit && selected)) lblCol = OV_RED;
                else if (isKill && selected) lblCol = OV_AMBER;
                else if (selected) lblCol = OV_TEXT_PRI;

                Gdiplus::SolidBrush lb(lblCol);
                g.DrawString(labels[i], -1, &fTile,
                             Gdiplus::RectF(tx + S(4), bodyY + S(46), tileW - S(8), S(22)),
                             &sfCenter, &lb);
            }
        }
    }

    // Push premultiplied ARGB bitmap to DWM via UpdateLayeredWindow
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

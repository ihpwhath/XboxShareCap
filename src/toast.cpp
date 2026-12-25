#include "toast.h"

#include <gdiplus.h>
#include <algorithm>

namespace {

constexpr wchar_t TOAST_WND_CLASS[] = L"XboxShareCap_MinimalToastWnd";
constexpr float   TS_PAD            = 24.0f;
constexpr float   TS_PANEL_W        = 304.0f;
constexpr float   TS_PANEL_H        = 56.0f;
constexpr ULONGLONG HOLD_MS         = 2100;

const Gdiplus::Color TS_BG_TOP      (248,  28,  30,  35);
const Gdiplus::Color TS_BG_BOT      (248,  17,  18,  22);
const Gdiplus::Color TS_RIM_TOP     ( 40, 255, 255, 255);
const Gdiplus::Color TS_RIM_BOT     (  8, 255, 255, 255);
const Gdiplus::Color TS_BORDER      (235,  48,  52,  60);
const Gdiplus::Color TS_TEXT_PRI    (255, 246, 247, 250);
const Gdiplus::Color TS_GREEN       (255,  34, 197,  94);
const Gdiplus::Color TS_GREEN_GLOW  ( 48,  34, 197,  94);
const Gdiplus::Color TS_RED         (255, 232,  74,  74);
const Gdiplus::Color TS_RED_GLOW    ( 52, 232,  74,  74);

void TsAddRoundRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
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

void TsFillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& b,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    TsAddRoundRect(p, x, y, w, h, r);
    g.FillPath(&b, &p);
}

void TsDrawRoundRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    TsAddRoundRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

UINT QueryToastMonitorDpi(HMONITOR mon) {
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

} // namespace

ToastWindow::~ToastWindow() {
    Destroy();
}

bool ToastWindow::Create(HINSTANCE hInst) {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = TOAST_WND_CLASS;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE,
        TOAST_WND_CLASS,
        L"XboxShareCap Toast",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);
    return m_hwnd != nullptr;
}

void ToastWindow::Destroy() {
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_TOAST_ANIM);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseBackbuffer();
    m_phase = Phase::Hidden;
}

void ToastWindow::EnsureBackbuffer(int w, int h) {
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

void ToastWindow::ReleaseBackbuffer() {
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

void ToastWindow::Show(ToastKind kind, const std::wstring& title) {
    if (!m_hwnd) return;
    m_kind  = kind;
    m_title = title;

    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi = QueryToastMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    m_workArea = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) m_workArea = mi.rcWork;

    m_phase = Phase::Enter;
    m_popSpring.Snap(0.0f);
    m_popSpring.velocity = 1.6f;
    m_popSpring.target   = 1.0f;
    m_clock.Reset();

    UpdatePositionAndRender();
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(m_hwnd, TIMER_TOAST_ANIM, 8, nullptr);
}

void ToastWindow::Dismiss() {
    if (!m_hwnd || m_phase == Phase::Hidden) return;
    KillTimer(m_hwnd, TIMER_TOAST_ANIM);
    m_phase = Phase::Hidden;
    ShowWindow(m_hwnd, SW_HIDE);
}

void ToastWindow::OnAnimTick() {
    if (!m_hwnd || m_phase == Phase::Hidden) return;
    const float dt = m_clock.Tick();

    if (m_phase == Phase::Enter) {
        // Silky iOS spring pop with subtle playful bounce
        bool moving = m_popSpring.Step(dt, 0.34f, 0.72f);
        UpdatePositionAndRender();
        if (!moving) {
            m_phase       = Phase::Hold;
            m_holdStartMs = GetTickCount64();
            // Switch to lightweight hold timer so we use zero CPU while holding steady!
            SetTimer(m_hwnd, TIMER_TOAST_ANIM, static_cast<UINT>(HOLD_MS), nullptr);
        }
    } else if (m_phase == Phase::Hold) {
        m_phase            = Phase::Exit;
        m_popSpring.target = 0.0f;
        m_clock.Reset();
        SetTimer(m_hwnd, TIMER_TOAST_ANIM, 8, nullptr);
    } else if (m_phase == Phase::Exit) {
        m_popSpring.Step(dt, 0.20f, 0.96f);
        if (m_popSpring.value <= 0.025f) {
            Dismiss();
            return;
        }
        UpdatePositionAndRender();
    }
}

LRESULT CALLBACK ToastWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ToastWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<ToastWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<ToastWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ToastWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
            Dismiss();
            return 0;
        case WM_TIMER:
            if (wParam == TIMER_TOAST_ANIM) {
                OnAnimTick();
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void ToastWindow::UpdatePositionAndRender() {
    if (!m_hwnd) return;

    const int W = Si(TS_PANEL_W + TS_PAD * 2.0f);
    const int H = Si(TS_PANEL_H + TS_PAD * 2.0f);
    if (W <= 0 || H <= 0) return;

    EnsureBackbuffer(W, H);
    if (!m_memDC || !m_hBmp) return;

    const float p     = m_popSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, p * 1.25f));

    const int margin = Si(20);
    const int posX   = m_workArea.right  - W - margin + Si(TS_PAD);
    const int posY   = m_workArea.bottom - H - margin + Si(TS_PAD);

    HDC hScreen = GetDC(nullptr);

    {
        Gdiplus::Graphics g(m_memDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float px = S(TS_PAD);
        const float py = S(TS_PAD);
        const float pw = S(TS_PANEL_W);
        const float ph = S(TS_PANEL_H);
        const float pr = S(18);

        // iOS spring scale + rise transform
        const float sc     = 0.85f + 0.15f * p;
        const float slideY = (1.0f - p) * S(18.0f);
        const float cx     = px + pw * 0.5f;
        const float cy     = py + ph * 0.5f;
        g.TranslateTransform(cx, cy + slideY);
        g.ScaleTransform(sc, sc);
        g.TranslateTransform(-cx, -cy);

        for (int i = 4; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 2.8f);
            float yOff   = S(static_cast<float>(i) * 1.3f);
            BYTE  sa     = static_cast<BYTE>(12 + (5 - i) * 7);
            Gdiplus::SolidBrush sh(Gdiplus::Color(sa, 0, 0, 0));
            TsFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.2f + yOff,
                            pw + spread, ph + spread * 0.75f, pr + spread * 0.3f);
        }

        Gdiplus::LinearGradientBrush bgGrad(
            Gdiplus::PointF(px, py), Gdiplus::PointF(px, py + ph), TS_BG_TOP, TS_BG_BOT);
        TsFillRoundRect(g, bgGrad, px, py, pw, ph, pr);

        Gdiplus::Pen borderPen((m_kind == ToastKind::Error) ? TS_RED : TS_BORDER, S(1.05f));
        TsDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        if (m_kind != ToastKind::Error) {
            Gdiplus::LinearGradientBrush rimGrad(
                Gdiplus::PointF(px, py), Gdiplus::PointF(px, py + ph * 0.6f), TS_RIM_TOP, TS_RIM_BOT);
            Gdiplus::Pen rimPen(&rimGrad, S(1.0f));
            TsDrawRoundRect(g, rimPen, px + S(1.0f), py + S(1.0f), pw - S(2.0f), ph - S(2.0f), pr - S(1.0f));
        }

        // Accent dot with subtle Apple halo ring
        const float dotCx = px + S(24);
        const float dotCy = py + ph * 0.5f;
        const float glowD = S(18);
        const float dotD  = S(9);
        Gdiplus::SolidBrush glowB((m_kind == ToastKind::Error) ? TS_RED_GLOW : TS_GREEN_GLOW);
        g.FillEllipse(&glowB, dotCx - glowD * 0.5f, dotCy - glowD * 0.5f, glowD, glowD);
        Gdiplus::SolidBrush dotB((m_kind == ToastKind::Error) ? TS_RED : TS_GREEN);
        g.FillEllipse(&dotB, dotCx - dotD * 0.5f, dotCy - dotD * 0.5f, dotD, dotD);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle(&ff, S(15.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        Gdiplus::SolidBrush priBrush(TS_TEXT_PRI);
        g.DrawString(m_title.c_str(), -1, &fTitle,
                     Gdiplus::RectF(px + S(42), py, pw - S(58), ph), &sfLeft, &priBrush);
    }

    POINT ptDst{posX, posY};
    POINT ptSrc{0, 0};
    SIZE  szWnd{W, H};
    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.BlendFlags          = 0;
    bf.SourceConstantAlpha = static_cast<BYTE>(alpha * 255.0f);
    bf.AlphaFormat         = AC_SRC_ALPHA;

    UpdateLayeredWindow(m_hwnd, hScreen, &ptDst, &szWnd, m_memDC, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, hScreen);
}

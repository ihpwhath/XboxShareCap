#include "toast.h"

#include <gdiplus.h>
#include <algorithm>

namespace {

constexpr wchar_t TOAST_WND_CLASS[] = L"XboxShareCap_MinimalToastWnd";
constexpr float   TS_PAD            = 16.0f;
constexpr float   TS_PANEL_W        = 300.0f;
constexpr float   TS_PANEL_H        = 58.0f;

constexpr ULONGLONG FADE_IN_MS      = 180;
constexpr ULONGLONG HOLD_MS         = 2200;
constexpr ULONGLONG FADE_OUT_MS     = 220;

const Gdiplus::Color TS_BG          (246,  20,  22,  25);
const Gdiplus::Color TS_BORDER      (235,  44,  48,  54);
const Gdiplus::Color TS_TEXT_PRI    (255, 245, 246, 248);
const Gdiplus::Color TS_GREEN       (255,  34, 197,  94);
const Gdiplus::Color TS_RED         (255, 220,  68,  68);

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
    m_phase = Phase::Hidden;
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

    const ULONGLONG now = GetTickCount64();
    m_phase        = Phase::FadeIn;
    m_phaseStartMs = now;
    m_holdAccumMs  = 0;
    m_lastTickMs   = now;
    m_alpha        = 0.08f;
    m_slideOffset  = 12.0f;

    UpdatePositionAndRender();
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(m_hwnd, TIMER_TOAST_ANIM, 16, nullptr);
}

void ToastWindow::Dismiss() {
    if (!m_hwnd || m_phase == Phase::Hidden) return;
    KillTimer(m_hwnd, TIMER_TOAST_ANIM);
    m_phase = Phase::Hidden;
    ShowWindow(m_hwnd, SW_HIDE);
}

void ToastWindow::OnAnimTick() {
    if (!m_hwnd || m_phase == Phase::Hidden) return;

    const ULONGLONG now = GetTickCount64();
    const ULONGLONG dt  = (now >= m_lastTickMs) ? (now - m_lastTickMs) : 0;
    m_lastTickMs = now;

    if (m_phase == Phase::FadeIn) {
        float t = static_cast<float>(now - m_phaseStartMs) / static_cast<float>(FADE_IN_MS);
        if (t >= 1.0f) {
            t = 1.0f;
            m_phase        = Phase::Hold;
            m_phaseStartMs = now;
            m_holdAccumMs  = 0;
        }
        float ease    = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        m_alpha       = ease;
        m_slideOffset = 12.0f * (1.0f - ease);
    } else if (m_phase == Phase::Hold) {
        m_holdAccumMs += dt;
        m_alpha       = 1.0f;
        m_slideOffset = 0.0f;
        if (m_holdAccumMs >= HOLD_MS) {
            m_phase        = Phase::FadeOut;
            m_phaseStartMs = now;
        }
    } else if (m_phase == Phase::FadeOut) {
        float t = static_cast<float>(now - m_phaseStartMs) / static_cast<float>(FADE_OUT_MS);
        if (t >= 1.0f) {
            Dismiss();
            return;
        }
        m_alpha       = 1.0f - t;
        m_slideOffset = 8.0f * t;
    }

    UpdatePositionAndRender();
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

    const int margin = Si(20);
    const int posX   = m_workArea.right  - W - margin + Si(TS_PAD);
    const int posY   = m_workArea.bottom - H - margin + Si(TS_PAD) + Si(m_slideOffset);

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

        const float px = S(TS_PAD);
        const float py = S(TS_PAD);
        const float pw = S(TS_PANEL_W);
        const float ph = S(TS_PANEL_H);
        const float pr = S(16);

        for (int i = 3; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 2.6f);
            float yOff   = S(static_cast<float>(i) * 1.2f);
            BYTE  alpha  = static_cast<BYTE>(14 + (4 - i) * 8);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            TsFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.25f + yOff,
                            pw + spread, ph + spread * 0.7f, pr + spread * 0.3f);
        }

        Gdiplus::SolidBrush cardBrush(TS_BG);
        TsFillRoundRect(g, cardBrush, px, py, pw, ph, pr);
        Gdiplus::Pen borderPen((m_kind == ToastKind::Error) ? TS_RED : TS_BORDER, S(1.05f));
        TsDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        // Crisp accent dot + big legible title
        Gdiplus::SolidBrush dotBrush((m_kind == ToastKind::Error) ? TS_RED : TS_GREEN);
        const float dotD = S(10);
        g.FillEllipse(&dotBrush, px + S(18), py + (ph - dotD) * 0.5f, dotD, dotD);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle(&ff, S(15.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        Gdiplus::SolidBrush priBrush(TS_TEXT_PRI);
        g.DrawString(m_title.c_str(), -1, &fTitle,
                     Gdiplus::RectF(px + S(38), py, pw - S(56), ph), &sfLeft, &priBrush);
    }

    POINT ptDst{posX, posY};
    POINT ptSrc{0, 0};
    SIZE  szWnd{W, H};
    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.BlendFlags          = 0;
    bf.SourceConstantAlpha = static_cast<BYTE>(std::max(0.0f, std::min(1.0f, m_alpha)) * 255.0f);
    bf.AlphaFormat         = AC_SRC_ALPHA;

    UpdateLayeredWindow(m_hwnd, hScreen, &ptDst, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(memDC, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDC);
    ReleaseDC(nullptr, hScreen);
}

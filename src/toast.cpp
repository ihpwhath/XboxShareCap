#include "toast.h"

#include <shellapi.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr wchar_t TOAST_WND_CLASS[] = L"XboxShareCap_DarkToastWnd";
constexpr float   TS_PAD            = 16.0f; // Drop-shadow margin
constexpr float   TS_MEDIA_W        = 380.0f;
constexpr float   TS_MEDIA_H        = 96.0f;
constexpr float   TS_COMPACT_W      = 328.0f;
constexpr float   TS_COMPACT_H      = 76.0f;

constexpr ULONGLONG FADE_IN_MS      = 220;
constexpr ULONGLONG HOLD_MEDIA_MS   = 4000;
constexpr ULONGLONG HOLD_STATUS_MS  = 3200;
constexpr ULONGLONG FADE_OUT_MS     = 240;

const Gdiplus::Color TS_BG          (240,  16,  20,  27);
const Gdiplus::Color TS_BORDER      (210,  48,  58,  74);
const Gdiplus::Color TS_BORDER_HOV  (235,  72,  86, 108);
const Gdiplus::Color TS_TEXT_PRI    (255, 245, 248, 252);
const Gdiplus::Color TS_TEXT_SEC    (255, 156, 170, 190);
const Gdiplus::Color TS_TEXT_MUTED  (255, 110, 125, 148);

const Gdiplus::Color TS_GREEN       (255,  34, 197,  94);
const Gdiplus::Color TS_GREEN_GLOW  ( 44,  34, 197,  94);
const Gdiplus::Color TS_GREEN_BG    ( 42,  34, 197,  94);
const Gdiplus::Color TS_RED         (255, 239,  68,  68);
const Gdiplus::Color TS_RED_GLOW    ( 52, 239,  68,  68);
const Gdiplus::Color TS_RED_BG      ( 48, 239,  68,  68);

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

void DrawStatusIcon(Gdiplus::Graphics& g, ToastKind kind, float x, float y, float s) {
    const bool isRed = (kind == ToastKind::Recording || kind == ToastKind::Error);
    Gdiplus::SolidBrush bg(isRed ? TS_RED_BG : TS_GREEN_BG);
    TsFillRoundRect(g, bg, x, y, s, s, s * 0.30f);

    const float cx = x + s * 0.5f;
    const float cy = y + s * 0.5f;

    if (kind == ToastKind::Recording) {
        Gdiplus::Pen ring(TS_RED, std::max(1.6f, s * 0.065f));
        float r = s * 0.28f;
        g.DrawEllipse(&ring, cx - r, cy - r, r * 2, r * 2);
        Gdiplus::SolidBrush dot(TS_RED);
        float ir = s * 0.14f;
        g.FillEllipse(&dot, cx - ir, cy - ir, ir * 2, ir * 2);
    } else if (kind == ToastKind::Error) {
        Gdiplus::Pen p(TS_RED, std::max(2.0f, s * 0.08f));
        p.SetStartCap(Gdiplus::LineCapRound);
        p.SetEndCap(Gdiplus::LineCapRound);
        g.DrawLine(&p, cx, cy - s * 0.19f, cx, cy + s * 0.04f);
        Gdiplus::SolidBrush dot(TS_RED);
        float dr = s * 0.055f;
        g.FillEllipse(&dot, cx - dr, cy + s * 0.18f - dr, dr * 2, dr * 2);
    } else {
        // Crisp emerald checkmark
        Gdiplus::Pen p(TS_GREEN, std::max(2.0f, s * 0.085f));
        p.SetStartCap(Gdiplus::LineCapRound);
        p.SetEndCap(Gdiplus::LineCapRound);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::PointF pts[3] = {
            { cx - s * 0.20f, cy + s * 0.01f },
            { cx - s * 0.04f, cy + s * 0.17f },
            { cx + s * 0.22f, cy - s * 0.14f },
        };
        g.DrawLines(&p, pts, 3);
    }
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

    // WS_EX_NOACTIVATE ensures fullscreen/borderless games never lose focus when toast appears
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
    ClearThumbnail();
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_TOAST_ANIM);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_phase = Phase::Hidden;
}

void ToastWindow::ClearThumbnail() {
    if (m_thumbBmp) {
        delete m_thumbBmp;
        m_thumbBmp = nullptr;
    }
}

void ToastWindow::LoadThumbFromPng(const std::wstring& pngPath) {
    ClearThumbnail();
    if (pngPath.empty()) return;

    // Load file-backed bitmap, immediately copy into an in-memory 240x135 ARGB bitmap,
    // and destroy the file-backed object so we NEVER hold a file lock on the user's PNG!
    Gdiplus::Bitmap* src = Gdiplus::Bitmap::FromFile(pngPath.c_str(), FALSE);
    if (!src || src->GetLastStatus() != Gdiplus::Ok || src->GetWidth() == 0 || src->GetHeight() == 0) {
        delete src;
        return;
    }

    constexpr int TW = 240;
    constexpr int TH = 135;
    auto* dst = new Gdiplus::Bitmap(TW, TH, PixelFormat32bppARGB);
    if (dst->GetLastStatus() == Gdiplus::Ok) {
        Gdiplus::Graphics g(dst);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        // Center-crop aspect-fill into 16:9 thumbnail box
        const float sw = static_cast<float>(src->GetWidth());
        const float sh = static_cast<float>(src->GetHeight());
        const float srcRatio = sw / sh;
        const float dstRatio = static_cast<float>(TW) / static_cast<float>(TH);

        float cropW = sw, cropH = sh, cropX = 0.0f, cropY = 0.0f;
        if (srcRatio > dstRatio) {
            cropW = sh * dstRatio;
            cropX = (sw - cropW) * 0.5f;
        } else {
            cropH = sw / dstRatio;
            cropY = (sh - cropH) * 0.5f;
        }
        g.DrawImage(src,
                    Gdiplus::RectF(0, 0, static_cast<float>(TW), static_cast<float>(TH)),
                    cropX, cropY, cropW, cropH, Gdiplus::UnitPixel);
        m_thumbBmp = dst;
    } else {
        delete dst;
    }
    delete src;
}

void ToastWindow::LoadThumbFromBgra(int w, int h, const std::vector<uint8_t>& bgra) {
    ClearThumbnail();
    if (w <= 0 || h <= 0 || bgra.size() < static_cast<size_t>(w) * h * 4) return;

    auto* dst = new Gdiplus::Bitmap(w, h, PixelFormat32bppARGB);
    if (dst->GetLastStatus() != Gdiplus::Ok) {
        delete dst;
        return;
    }

    Gdiplus::Rect lockRc(0, 0, w, h);
    Gdiplus::BitmapData bd{};
    if (dst->LockBits(&lockRc, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        for (int y = 0; y < h; ++y) {
            const uint8_t* srcRow = bgra.data() + static_cast<size_t>(y) * w * 4;
            uint8_t* dstRow = static_cast<uint8_t*>(bd.Scan0) + static_cast<size_t>(y) * bd.Stride;
            for (int x = 0; x < w; ++x) {
                dstRow[x * 4 + 0] = srcRow[x * 4 + 0];
                dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                dstRow[x * 4 + 2] = srcRow[x * 4 + 2];
                dstRow[x * 4 + 3] = 255; // Force opaque alpha
            }
        }
        dst->UnlockBits(&bd);
        m_thumbBmp = dst;
    } else {
        delete dst;
    }
}

void ToastWindow::ShowScreenshotSaved(const std::wstring& title,
                                      const std::wstring& subtitle,
                                      const std::wstring& pngFilePath) {
    LoadThumbFromPng(pngFilePath);
    BeginShow(ToastKind::Screenshot, title, subtitle, pngFilePath, 0);
}

void ToastWindow::ShowVideoSaved(const std::wstring& title,
                                 const std::wstring& subtitle,
                                 const std::wstring& videoFilePath,
                                 int thumbW,
                                 int thumbH,
                                 const std::vector<uint8_t>& thumbBgra,
                                 uint64_t durationSecs) {
    LoadThumbFromBgra(thumbW, thumbH, thumbBgra);
    BeginShow(ToastKind::VideoSaved, title, subtitle, videoFilePath, durationSecs);
}

void ToastWindow::ShowStatus(ToastKind kind,
                             const std::wstring& title,
                             const std::wstring& subtitle,
                             const std::wstring& clickOpenPath) {
    ClearThumbnail();
    BeginShow(kind, title, subtitle, clickOpenPath, 0);
}

void ToastWindow::BeginShow(ToastKind kind,
                            const std::wstring& title,
                            const std::wstring& subtitle,
                            const std::wstring& openPath,
                            uint64_t durationSecs) {
    if (!m_hwnd) return;

    m_kind         = kind;
    m_title        = title;
    m_subtitle     = subtitle;
    m_openPath     = openPath;
    m_videoDurSecs = durationSecs;

    // Position on active monitor work area (bottom-right)
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi = QueryToastMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    m_workArea = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) {
        m_workArea = mi.rcWork;
    }

    const ULONGLONG now = GetTickCount64();
    m_phase        = Phase::FadeIn;
    m_phaseStartMs = now;
    m_holdAccumMs  = 0;
    m_lastTickMs   = now;
    m_alpha        = 0.05f;
    m_slideOffset  = 14.0f;
    m_progress     = 1.0f;
    m_hovered      = false;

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
    ClearThumbnail();
}

void ToastWindow::OnAnimTick() {
    if (!m_hwnd || m_phase == Phase::Hidden) return;

    const ULONGLONG now = GetTickCount64();
    const ULONGLONG dt  = (now >= m_lastTickMs) ? (now - m_lastTickMs) : 0;
    m_lastTickMs = now;

    const bool hasThumb = (m_thumbBmp != nullptr);
    const ULONGLONG holdDur = hasThumb ? HOLD_MEDIA_MS : HOLD_STATUS_MS;

    if (m_phase == Phase::FadeIn) {
        float t = static_cast<float>(now - m_phaseStartMs) / static_cast<float>(FADE_IN_MS);
        if (t >= 1.0f) {
            t = 1.0f;
            m_phase        = Phase::Hold;
            m_phaseStartMs = now;
            m_holdAccumMs  = 0;
        }
        float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); // ease-out cubic
        m_alpha       = ease;
        m_slideOffset = 14.0f * (1.0f - ease);
        m_progress    = 1.0f;
    } else if (m_phase == Phase::Hold) {
        if (!m_hovered) {
            m_holdAccumMs += dt;
        }
        m_alpha       = 1.0f;
        m_slideOffset = 0.0f;
        m_progress    = std::max(0.0f, 1.0f - static_cast<float>(m_holdAccumMs) / static_cast<float>(holdDur));
        if (m_holdAccumMs >= holdDur) {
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
        m_progress    = 0.0f;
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

        case WM_MOUSEMOVE:
            if (!m_tracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_tracking = true;
            }
            if (!m_hovered) {
                m_hovered = true;
                if (m_phase == Phase::FadeOut) {
                    m_phase = Phase::Hold;
                    m_alpha = 1.0f;
                    m_slideOffset = 0.0f;
                }
                UpdatePositionAndRender();
            }
            return 0;

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hovered) {
                m_hovered = false;
                UpdatePositionAndRender();
            }
            return 0;

        case WM_LBUTTONUP: {
            std::wstring path = m_openPath;
            Dismiss();
            if (!path.empty()) {
                ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            return 0;
        }

        case WM_RBUTTONUP:
            Dismiss();
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, !m_openPath.empty() ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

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

    const bool hasThumb = (m_thumbBmp != nullptr);
    const float panelW  = hasThumb ? TS_MEDIA_W : TS_COMPACT_W;
    const float panelH  = hasThumb ? TS_MEDIA_H : TS_COMPACT_H;
    const int W         = Si(panelW + TS_PAD * 2.0f);
    const int H         = Si(panelH + TS_PAD * 2.0f);
    if (W <= 0 || H <= 0) return;

    const int margin = Si(18);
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
        const float pw = S(panelW);
        const float ph = S(panelH);
        const float pr = S(18);

        const bool isDanger = (m_kind == ToastKind::Recording || m_kind == ToastKind::Error);

        // Soft ambient drop shadow
        for (int i = 4; i >= 1; --i) {
            float spread = S(static_cast<float>(i) * 2.6f);
            float yOff   = S(static_cast<float>(i) * 1.2f);
            BYTE  alpha  = static_cast<BYTE>(12 + (5 - i) * 6);
            Gdiplus::SolidBrush sh(Gdiplus::Color(alpha, 0, 0, 0));
            TsFillRoundRect(g, sh, px - spread * 0.5f, py - spread * 0.25f + yOff,
                            pw + spread, ph + spread * 0.7f, pr + spread * 0.3f);
        }

        // Translucent obsidian card
        Gdiplus::SolidBrush cardBrush(TS_BG);
        TsFillRoundRect(g, cardBrush, px, py, pw, ph, pr);

        // Inner accent glow + bottom progress bar clipped to card
        {
            Gdiplus::GraphicsPath clip;
            TsAddRoundRect(clip, px, py, pw, ph, pr);
            g.SetClip(&clip);

            Gdiplus::GraphicsPath glowPath;
            glowPath.AddEllipse(px - S(30), py - S(45), S(200), S(120));
            Gdiplus::PathGradientBrush pgb(&glowPath);
            pgb.SetCenterColor(isDanger ? TS_RED_GLOW : TS_GREEN_GLOW);
            Gdiplus::Color edge[1] = { Gdiplus::Color(0, 16, 20, 27) };
            INT cnt = 1;
            pgb.SetSurroundColors(edge, &cnt);
            g.FillPath(&pgb, &glowPath);

            // Sleek bottom accent countdown bar
            const float barH = S(2.6f);
            Gdiplus::SolidBrush barTrack(Gdiplus::Color(55, 255, 255, 255));
            g.FillRectangle(&barTrack, px, py + ph - barH, pw, barH);
            if (m_progress > 0.005f) {
                Gdiplus::SolidBrush barFill(isDanger ? TS_RED : TS_GREEN);
                g.FillRectangle(&barFill, px, py + ph - barH, pw * m_progress, barH);
            }
            g.ResetClip();
        }

        // Crisp 1px glass border
        Gdiplus::Color brdCol = m_hovered ? TS_BORDER_HOV : TS_BORDER;
        if (isDanger) brdCol = Gdiplus::Color(165, 239, 68, 68);
        Gdiplus::Pen borderPen(brdCol, S(1.05f));
        TsDrawRoundRect(g, borderPen, px, py, pw, ph, pr);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font fTitle(&ff, S(13.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
        Gdiplus::Font fSub  (&ff, S(11.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fHint (&ff, S(10.2f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font fTag  (&ff, S( 9.5f), Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);

        Gdiplus::StringFormat sfLeft;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::SolidBrush priBrush(TS_TEXT_PRI);
        Gdiplus::SolidBrush secBrush(TS_TEXT_SEC);
        Gdiplus::SolidBrush mutedBrush(TS_TEXT_MUTED);

        if (hasThumb) {
            // Left 16:9 rounded thumbnail (120 x 68 logical px)
            const float tx = px + S(13);
            const float ty = py + S(13);
            const float tw = S(120);
            const float th = S(68);
            const float tr = S(10);

            {
                Gdiplus::GraphicsPath thumbClip;
                TsAddRoundRect(thumbClip, tx, ty, tw, th, tr);
                g.SetClip(&thumbClip);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.DrawImage(m_thumbBmp, tx, ty, tw, th);

                // Subtle bottom vignette for crisp tag legibility
                Gdiplus::LinearGradientBrush vig(
                    Gdiplus::PointF(tx, ty + th * 0.55f),
                    Gdiplus::PointF(tx, ty + th),
                    Gdiplus::Color(0, 0, 0, 0),
                    Gdiplus::Color(150, 0, 0, 0));
                g.FillRectangle(&vig, tx, ty + th * 0.55f, tw, th * 0.45f);

                // If video saved: draw frosted centered Play badge + duration pill
                if (m_kind == ToastKind::VideoSaved) {
                    const float prd = S(26);
                    const float pcx = tx + tw * 0.5f;
                    const float pcy = ty + th * 0.5f;
                    Gdiplus::SolidBrush playBg(Gdiplus::Color(165, 12, 16, 22));
                    g.FillEllipse(&playBg, pcx - prd * 0.5f, pcy - prd * 0.5f, prd, prd);
                    Gdiplus::Pen playRing(Gdiplus::Color(190, 255, 255, 255), S(1.2f));
                    g.DrawEllipse(&playRing, pcx - prd * 0.5f, pcy - prd * 0.5f, prd, prd);

                    Gdiplus::PointF tri[3] = {
                        { pcx - S(3.5f), pcy - S(5.5f) },
                        { pcx - S(3.5f), pcy + S(5.5f) },
                        { pcx + S(5.8f), pcy           }
                    };
                    Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(250, 255, 255, 255));
                    g.FillPolygon(&whiteBrush, tri, 3);
                }

                // Small corner tag pill ("PNG" or "MM:SS")
                wchar_t tagStr[24]{};
                if (m_kind == ToastKind::VideoSaved && m_videoDurSecs > 0) {
                    swprintf(tagStr, std::size(tagStr), L"%02llu:%02llu",
                             static_cast<unsigned long long>(m_videoDurSecs / 60),
                             static_cast<unsigned long long>(m_videoDurSecs % 60));
                } else if (m_kind == ToastKind::VideoSaved) {
                    wcscpy(tagStr, L"MP4");
                } else {
                    wcscpy(tagStr, L"PNG");
                }
                const float tagW = S(34);
                const float tagH = S(16);
                const float tagX = tx + tw - tagW - S(5);
                const float tagY = ty + th - tagH - S(5);
                Gdiplus::SolidBrush tagBg(Gdiplus::Color(190, 14, 18, 24));
                TsFillRoundRect(g, tagBg, tagX, tagY, tagW, tagH, S(5));
                Gdiplus::SolidBrush tagFg(Gdiplus::Color(255, 240, 245, 252));
                g.DrawString(tagStr, -1, &fTag, Gdiplus::RectF(tagX, tagY, tagW, tagH), &sfCenter, &tagFg);

                g.ResetClip();
            }

            // Crisp 1px inner highlight border on thumbnail
            Gdiplus::Pen thumbPen(Gdiplus::Color(85, 255, 255, 255), S(1.0f));
            TsDrawRoundRect(g, thumbPen, tx, ty, tw, th, tr);

            // Right text stack
            const float textX = tx + tw + S(14);
            const float textW = px + pw - textX - S(14);

            // Green status dot + title
            Gdiplus::SolidBrush dotB(TS_GREEN);
            g.FillEllipse(&dotB, textX, py + S(21), S(7), S(7));
            g.DrawString(m_title.c_str(), -1, &fTitle,
                         Gdiplus::RectF(textX + S(12), py + S(14), textW - S(12), S(21)), &sfLeft, &priBrush);

            g.DrawString(m_subtitle.c_str(), -1, &fSub,
                         Gdiplus::RectF(textX, py + S(39), textW, S(19)), &sfLeft, &secBrush);

            const wchar_t* hint = !m_openPath.empty() ? L"点击打开 · 右键关闭" : L"右键关闭";
            g.DrawString(hint, -1, &fHint,
                         Gdiplus::RectF(textX, py + S(62), textW, S(17)), &sfLeft, &mutedBrush);
        } else {
            // Compact status toast
            const float iconS = S(40);
            const float iconX = px + S(14);
            const float iconY = py + (ph - iconS) * 0.5f - S(1);
            DrawStatusIcon(g, m_kind, iconX, iconY, iconS);

            const float textX = iconX + iconS + S(13);
            const float textW = px + pw - textX - S(14);

            Gdiplus::SolidBrush titleBrush(isDanger ? TS_RED : TS_TEXT_PRI);
            g.DrawString(m_title.c_str(), -1, &fTitle,
                         Gdiplus::RectF(textX, py + S(15), textW, S(22)), &sfLeft, &titleBrush);
            g.DrawString(m_subtitle.c_str(), -1, &fSub,
                         Gdiplus::RectF(textX, py + S(39), textW, S(20)), &sfLeft, &secBrush);
        }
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

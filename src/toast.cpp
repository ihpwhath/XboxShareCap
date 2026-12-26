#include "toast.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t ISLAND_WND_CLASS[] = L"XboxShareCap_DynamicIsland2077";
constexpr float   ISLAND_CANVAS_W    = 480.0f;
constexpr float   ISLAND_CANVAS_H    = 112.0f;
constexpr float   ISLAND_TOP_PAD     = 14.0f;

// Enlarged, commanding 2077 Kiroshi Dynamic Island dimensions
constexpr float   PILL_H_BANNER      = 56.0f;
constexpr float   PILL_H_MINI        = 38.0f;
constexpr float   PILL_W_MINI        = 138.0f;
constexpr float   PILL_W_BEAD        = 88.0f;

float EstimateBannerWidth(const std::wstring& txt, bool hasTimer) {
    float units = 0.0f;
    for (wchar_t c : txt) {
        units += (c > 0x7F) ? 17.5f : 10.0f;
    }
    float w = 82.0f + units + (hasTimer ? 82.0f : 22.0f);
    return std::max(246.0f, std::min(432.0f, w));
}

void DrawCheckIcon(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(2.0f, sz * 0.14f);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.30f, cy + sz * 0.02f),
                 D2D1::Point2F(cx - sz * 0.06f, cy + sz * 0.26f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.06f, cy + sz * 0.26f),
                 D2D1::Point2F(cx + sz * 0.32f, cy - sz * 0.24f), br, sw, st);
}

void DrawDiamond(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float r, const D2D1_COLOR_F& col) {
    auto* fac = GpuEngine::Instance().D2DFactory();
    if (!fac) return;
    ID2D1PathGeometry* geo = nullptr;
    if (SUCCEEDED(fac->CreatePathGeometry(&geo)) && geo) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(geo->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(cx, cy - r), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(cx + r, cy));
            sink->AddLine(D2D1::Point2F(cx, cy + r));
            sink->AddLine(D2D1::Point2F(cx - r, cy));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            dc->FillGeometry(geo, s.Brush(col));
        }
        geo->Release();
    }
}

} // namespace

bool ToastWindow::Create(HINSTANCE hInst) {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = ISLAND_WND_CLASS;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        ISLAND_WND_CLASS,
        L"XboxShareCap Dynamic Island",
        WS_POPUP,
        0, 0, 16, 16,
        nullptr, nullptr, hInst, this);
    if (m_hwnd) m_surf.BindWindow(m_hwnd);
    return m_hwnd != nullptr;
}

void ToastWindow::Destroy() {
    SetAnimating(false);
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_TOAST_HOLD);
        KillTimer(m_hwnd, TIMER_TOAST_PULSE);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseFonts();
    m_surf.Release();
    m_state     = State::Hidden;
    m_recording = false;
}

void ToastWindow::ReleaseFonts() {
    if (m_fmtTitle) { m_fmtTitle->Release(); m_fmtTitle = nullptr; }
    if (m_fmtTimer) { m_fmtTimer->Release(); m_fmtTimer = nullptr; }
    if (m_fmtTag)   { m_fmtTag->Release();   m_fmtTag   = nullptr; }
    m_fontScale = 0.0f;
}

void ToastWindow::EnsureFonts() {
    if (m_fmtTitle && std::fabs(m_fontScale - m_scale) < 0.005f) return;
    ReleaseFonts();
    auto& eng   = GpuEngine::Instance();
    m_fontScale = m_scale;
    m_fmtTitle  = eng.CreateTextFormat(L"Microsoft YaHei UI", S(16.5f), DWRITE_FONT_WEIGHT_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtTimer  = eng.CreateTextFormat(L"Bahnschrift",        S(17.5f), DWRITE_FONT_WEIGHT_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_TRAILING);
    m_fmtTag    = eng.CreateTextFormat(L"Consolas",           S(9.5f),  DWRITE_FONT_WEIGHT_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_LEADING);
}

void ToastWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi   = GpuEngine::GetMonitorDpi(mon);
    m_scale = std::max(0.85f, static_cast<float>(m_dpi) / 96.0f);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) area = mi.rcMonitor;

    const int w = Si(ISLAND_CANVAS_W);
    const int h = Si(ISLAND_CANVAS_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top;

    m_surf.EnsureSize(w, h);
    EnsureFonts();
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void ToastWindow::SetAnimating(bool on) {
    if (m_animating == on) return;
    m_animating = on;
    if (on) {
        m_clock.Reset();
        VsyncPacer::Instance().Acquire();
    } else {
        VsyncPacer::Instance().Release();
    }
}

const std::wstring& ToastWindow::CachedDurationStr() {
    const ULONGLONG now = GetTickCount64();
    const uint64_t sec  = (now >= m_recStartMs) ? ((now - m_recStartMs) / 1000ULL) : 0ULL;
    if (sec != m_cachedSec) {
        m_cachedSec = sec;
        wchar_t buf[24]{};
        swprintf(buf, std::size(buf), L"%02llu:%02llu",
                 static_cast<unsigned long long>(sec / 60ULL),
                 static_cast<unsigned long long>(sec % 60ULL));
        m_cachedDur = buf;
    }
    return m_cachedDur;
}

void ToastWindow::ShowBanner(IslandIcon icon, const std::wstring& title, UINT holdMs) {
    if (!m_hwnd) return;
    KillTimer(m_hwnd, TIMER_TOAST_PULSE);
    m_icon  = icon;
    m_title = title;

    const bool wasHidden = (m_state == State::Hidden);
    PositionOnActiveMonitor();

    const float targetW = EstimateBannerWidth(title, false);
    if (wasHidden) {
        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.8f;
        m_wSpring.Snap(PILL_W_BEAD);
        m_hSpring.Snap(PILL_H_MINI);
        m_contentFade.Snap(0.0f);
    } else {
        m_wSpring.velocity += 280.0f;
        m_contentFade.Snap(0.35f);
    }
    m_scanSpring.Snap(0.0f);
    m_scanSpring.target  = 1.0f;

    m_state              = State::BannerExpand;
    m_openSpring.target  = 1.0f;
    m_wSpring.target     = targetW;
    m_hSpring.target     = PILL_H_BANNER;
    m_contentFade.target = 1.0f;

    if (!m_suppressed) {
        Render();
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    SetTimer(m_hwnd, TIMER_TOAST_HOLD, holdMs, nullptr);
    SetAnimating(true);
}

void ToastWindow::StartRecordingIsland(ULONGLONG recStartMs) {
    if (!m_hwnd) return;
    KillTimer(m_hwnd, TIMER_TOAST_PULSE);
    m_recording   = true;
    m_recStartMs  = recStartMs;
    m_cachedSec   = UINT64_MAX;
    m_pulseZeroMs = GetTickCount64();
    m_icon        = IslandIcon::Recording;
    m_title       = L"正在录屏";

    const bool wasHidden = (m_state == State::Hidden);
    PositionOnActiveMonitor();

    if (wasHidden) {
        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.8f;
        m_wSpring.Snap(PILL_W_BEAD);
        m_hSpring.Snap(PILL_H_MINI);
        m_contentFade.Snap(0.0f);
    } else {
        m_wSpring.velocity += 220.0f;
    }
    m_scanSpring.Snap(0.0f);
    m_scanSpring.target  = 1.0f;

    m_state              = State::RecExpanded;
    m_openSpring.target  = 1.0f;
    m_wSpring.target     = EstimateBannerWidth(m_title, true);
    m_hSpring.target     = PILL_H_BANNER;
    m_contentFade.target = 1.0f;

    if (!m_suppressed) {
        Render();
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    SetTimer(m_hwnd, TIMER_TOAST_HOLD, 2400, nullptr);
    SetAnimating(true);
}

void ToastWindow::StopRecordingIsland(const std::wstring& savedSummary) {
    m_recording = false;
    ShowBanner(IslandIcon::Check, savedSummary, 2300);
}

void ToastWindow::SetSuppressedByOverlay(bool suppressed) {
    if (m_suppressed == suppressed) return;
    m_suppressed = suppressed;
    if (!m_hwnd) return;
    if (m_suppressed) {
        KillTimer(m_hwnd, TIMER_TOAST_PULSE);
        ShowWindow(m_hwnd, SW_HIDE);
        if (m_state == State::RecMini) SetAnimating(false);
    } else if (m_state != State::Hidden) {
        PositionOnActiveMonitor();
        Render();
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (m_state == State::RecMini && m_recording) {
            SetTimer(m_hwnd, TIMER_TOAST_PULSE, 200, nullptr);
        } else if (m_recording || m_state != State::BannerHold) {
            SetAnimating(true);
        }
    }
}

void ToastWindow::Dismiss() {
    if (!m_hwnd) return;
    KillTimer(m_hwnd, TIMER_TOAST_HOLD);
    KillTimer(m_hwnd, TIMER_TOAST_PULSE);
    SetAnimating(false);
    m_recording = false;
    m_state     = State::Hidden;
    ShowWindow(m_hwnd, SW_HIDE);
}

void ToastWindow::StepAnimation() {
    if (!m_animating || !m_hwnd || m_state == State::Hidden) {
        SetAnimating(false);
        return;
    }

    const float dt = m_clock.Tick();
    bool moving = false;

    if (m_state == State::Closing) {
        KillTimer(m_hwnd, TIMER_TOAST_PULSE);
        moving |= m_openSpring.Step(dt, 0.18f, 0.95f);
        moving |= m_wSpring.Step(dt, 0.21f, 0.92f);
        moving |= m_hSpring.Step(dt, 0.21f, 0.92f);
        moving |= m_contentFade.Step(dt, 0.12f, 1.0f);
        if (m_openSpring.value <= 0.02f) {
            SetAnimating(false);
            m_state = State::Hidden;
            ShowWindow(m_hwnd, SW_HIDE);
            return;
        }
    } else {
        moving |= m_openSpring.Step(dt, 0.32f, 0.72f);
        moving |= m_wSpring.Step(dt, 0.34f, 0.72f);
        moving |= m_hSpring.Step(dt, 0.32f, 0.74f);
        moving |= m_contentFade.Step(dt, 0.20f, 0.92f);
        moving |= m_scanSpring.Step(dt, 0.42f, 0.96f);
    }

    if (!m_suppressed) {
        Render();
    }

    if (!moving && m_state != State::Closing) {
        if (m_state == State::BannerExpand) {
            m_state = State::BannerHold;
            KillTimer(m_hwnd, TIMER_TOAST_PULSE);
            SetAnimating(false);
        } else if (m_state == State::RecMini && m_recording) {
            SetAnimating(false);
            if (!m_suppressed) SetTimer(m_hwnd, TIMER_TOAST_PULSE, 200, nullptr);
        } else if (m_state != State::RecExpanded) {
            SetAnimating(false);
        }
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
        case WM_NCHITTEST:
            return HTTRANSPARENT;

        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_TIMER:
            if (wParam == TIMER_TOAST_PULSE) {
                if (m_state == State::RecMini && m_recording && !m_suppressed && !m_animating) {
                    Render();
                } else {
                    KillTimer(m_hwnd, TIMER_TOAST_PULSE);
                }
                return 0;
            }
            if (wParam == TIMER_TOAST_HOLD) {
                KillTimer(m_hwnd, TIMER_TOAST_HOLD);
                KillTimer(m_hwnd, TIMER_TOAST_PULSE);
                if (m_state == State::RecExpanded && m_recording) {
                    m_state              = State::RecMini;
                    m_wSpring.target     = PILL_W_MINI;
                    m_hSpring.target     = PILL_H_MINI;
                    m_contentFade.target = 1.0f;
                    m_scanSpring.Snap(0.0f);
                    m_scanSpring.target  = 1.0f;
                    SetAnimating(true);
                } else if (m_state == State::BannerExpand || m_state == State::BannerHold) {
                    if (m_recording) {
                        m_state              = State::RecMini;
                        m_icon               = IslandIcon::Recording;
                        m_wSpring.target     = PILL_W_MINI;
                        m_hSpring.target     = PILL_H_MINI;
                        m_contentFade.target = 1.0f;
                        m_scanSpring.Snap(0.0f);
                        m_scanSpring.target  = 1.0f;
                        SetAnimating(true);
                    } else {
                        m_state              = State::Closing;
                        m_openSpring.target  = 0.0f;
                        m_wSpring.target     = PILL_W_BEAD;
                        m_hSpring.target     = PILL_H_MINI * 0.80f;
                        m_contentFade.target = 0.0f;
                        SetAnimating(true);
                    }
                }
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void ToastWindow::Render() {
    auto* dc = m_surf.BeginDraw();
    if (!dc) return;

    const float openP  = std::max(0.0f, m_openSpring.value);
    const float alpha  = std::max(0.0f, std::min(1.0f, openP * 1.25f));
    if (alpha <= 0.01f) {
        m_surf.EndDraw();
        return;
    }

    const float pw     = S(std::max(56.0f, m_wSpring.value));
    const float ph     = S(std::max(28.0f, m_hSpring.value));
    const float cut    = std::min(S(14.0f), ph * 0.32f);
    const float cx     = static_cast<float>(m_surf.Width()) * 0.5f;
    const float slideY = (1.0f - openP) * -S(18.0f);
    const float px     = cx - pw * 0.5f;
    const float py     = S(ISLAND_TOP_PAD) + slideY;

    const bool isErr = (m_icon == IslandIcon::Error);
    const bool isRec = (m_state == State::RecExpanded || m_state == State::RecMini);
    const bool isCam = (m_icon == IslandIcon::Camera);
    const bool isPad = (m_icon == IslandIcon::Gamepad);

    const D2D1_COLOR_F priCol = (isErr || isRec) ? Theme::CyberRed
                              : isCam            ? Theme::CyberYellow
                                                 : Theme::CyberCyan;
    const D2D1_COLOR_F secCol = isRec ? Theme::CyberYellow
                              : isPad ? Theme::CyberYellow
                                      : Theme::CyberRed;

    // 1. Chamfered ambient drop shadow + subtle neon edge bloom
    for (int i = 3; i >= 1; --i) {
        float sp = S(static_cast<float>(i) * 3.0f);
        float yo = S(static_cast<float>(i) * 1.6f);
        Gfx::FillChamfer(dc, m_surf, px - sp * 0.45f, py - sp * 0.2f + yo, pw + sp * 0.9f, ph + sp * 0.7f,
                         cut + sp * 0.3f, 0.0f, cut + sp * 0.3f, 0.0f,
                         Theme::Rgba(0, 0, 0, (0.09f + (4 - i) * 0.05f) * alpha));
    }

    // 2. Signature 2077 Deep Crimson-Obsidian Chamfered Chassis
    Gfx::FillVertGradChamfer(dc, px, py, pw, ph, cut, 0.0f, cut, 0.0f,
                             Theme::Rgba(24, 10, 17, 0.975f * alpha),
                             Theme::Rgba( 9,  6, 11, 0.990f * alpha));

    // 3. GPU-tiled scanlines + horizontal holographic beam sweep on pop/morph!
    if (auto* geo = Gfx::CreateChamferGeo(px, py, pw, ph, cut, 0.0f, cut, 0.0f)) {
        if (auto* scanBr = m_surf.ScanlineBrush()) {
            scanBr->SetOpacity(alpha);
            dc->FillGeometry(geo, scanBr);
        }
        const float sp = m_scanSpring.value;
        if (sp > 0.01f && sp < 0.99f) {
            const float bx = px + pw * sp;
            const float bw = S(42.0f);
            const float ba = std::sin(sp * 3.14159265f) * 0.34f * alpha;
            D2D1_GRADIENT_STOP st[3] = {
                { 0.0f, Theme::WithAlpha(priCol, 0.0f) },
                { 0.5f, Theme::WithAlpha(priCol, ba) },
                { 1.0f, Theme::WithAlpha(priCol, 0.0f) }
            };
            ID2D1GradientStopCollection* sc = nullptr;
            if (SUCCEEDED(dc->CreateGradientStopCollection(st, 3, &sc)) && sc) {
                ID2D1LinearGradientBrush* lb = nullptr;
                if (SUCCEEDED(dc->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(bx - bw, py), D2D1::Point2F(bx + bw, py)),
                        sc, &lb)) && lb) {
                    dc->FillGeometry(geo, lb);
                    lb->Release();
                }
                sc->Release();
            }
        }
        dc->DrawGeometry(geo, m_surf.Brush(Theme::WithAlpha(priCol, 0.85f * alpha)), S(1.4f));
        geo->Release();
    }

    // 4. Glowing Top-Left & Bottom-Right Energy Accent Rails
    dc->FillRectangle(D2D1::RectF(px + cut, py, px + std::min(pw - S(8), cut + S(58)), py + S(2.8f)),
                      m_surf.Brush(Theme::WithAlpha(priCol, alpha)));
    dc->FillRectangle(D2D1::RectF(px + std::max(S(8), pw - cut - S(46)), py + ph - S(2.8f), px + pw - cut, py + ph),
                      m_surf.Brush(Theme::WithAlpha(secCol, alpha)));

    // 5. Crisp Content Clipped Inside Capsule
    const float cf = std::max(0.0f, std::min(1.0f, m_contentFade.value * alpha));
    if (cf > 0.03f) {
        dc->PushAxisAlignedClip(D2D1::RectF(px + S(6), py, px + pw - S(6), py + ph), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        const float cy = py + ph * 0.5f;

        if (m_state == State::RecMini) {
            // Enlarged Compact Live Recording HUD Chip (◆ 00:14)
            const double sec   = static_cast<double>(GetTickCount64() - m_pulseZeroMs) / 1000.0;
            const float breath = 0.5f + 0.5f * static_cast<float>(std::sin(sec * 3.8));
            const float dotX   = px + S(24);
            DrawDiamond(dc, m_surf, dotX, cy, S(8.5f), Theme::WithAlpha(Theme::CyberRed, (0.16f + 0.24f * breath) * cf));
            DrawDiamond(dc, m_surf, dotX, cy, S(5.2f), Theme::WithAlpha(Theme::CyberRed, (0.82f + 0.18f * breath) * cf));

            Gfx::DrawTextStr(dc, m_surf, CachedDurationStr(), m_fmtTimer,
                             px + S(38), py, pw - S(58), ph, Theme::WithAlpha(Theme::CyberYellow, cf));
        } else {
            // Enlarged Expanded Dynamic Island: Chamfered Icon Badge + Micro Tag + Bold Title + Optional Timer
            const float badgeSz = S(34.0f);
            const float bx      = px + S(18.0f);
            const float by      = cy - badgeSz * 0.5f;
            const float icX     = bx + badgeSz * 0.5f;
            const float icY     = cy;

            Gfx::FillChamfer(dc, m_surf, bx, by, badgeSz, badgeSz, S(6), 0.0f, S(6), 0.0f,
                             Theme::WithAlpha(priCol, 0.16f * cf));
            Gfx::DrawChamfer(dc, m_surf, bx, by, badgeSz, badgeSz, S(6), 0.0f, S(6), 0.0f,
                             Theme::WithAlpha(priCol, 0.55f * cf), S(1.0f));

            const wchar_t* microTag = L"KIROSHI // SYS";
            switch (m_icon) {
                case IslandIcon::Camera:
                    microTag = L"CAPTURE // FRAME";
                    Gfx::Icons::Camera(dc, m_surf, icX, icY, S(21), Theme::WithAlpha(Theme::CyberYellow, cf));
                    break;
                case IslandIcon::Recording: {
                    microTag = L"REC // ACTIVE";
                    const double sec   = static_cast<double>(GetTickCount64() - m_pulseZeroMs) / 1000.0;
                    const float breath = 0.5f + 0.5f * static_cast<float>(std::sin(sec * 4.4));
                    DrawDiamond(dc, m_surf, icX, icY, S(10.0f), Theme::WithAlpha(Theme::CyberRed, (0.20f + 0.28f * breath) * cf));
                    DrawDiamond(dc, m_surf, icX, icY, S(6.0f),  Theme::WithAlpha(Theme::CyberRed, cf));
                    break;
                }
                case IslandIcon::Check:
                    microTag = L"SYS // COMPLETE";
                    DrawCheckIcon(dc, m_surf, icX, icY, S(18), Theme::WithAlpha(Theme::CyberCyan, cf));
                    break;
                case IslandIcon::Gamepad:
                    microTag = L"NEURAL LINK // ONLINE";
                    Gfx::Icons::Gamepad(dc, m_surf, icX, icY, S(22), Theme::WithAlpha(Theme::CyberCyan, cf));
                    break;
                case IslandIcon::Error:
                    microTag = L"ALERT // ERROR";
                    Gfx::Icons::CloseX(dc, m_surf, icX, icY, S(15), Theme::WithAlpha(Theme::CyberRed, cf));
                    break;
                default:
                    DrawDiamond(dc, m_surf, icX, icY, S(6.5f), Theme::WithAlpha(Theme::CyberCyan, cf));
                    break;
            }

            const bool showRecTimer  = (m_state == State::RecExpanded && m_recording);
            const float rightReserve = showRecTimer ? S(86.0f) : S(18.0f);
            const float tx           = bx + badgeSz + S(14.0f);
            const float tw           = pw - (tx - px) - rightReserve;

            Gfx::DrawTextStr(dc, m_surf, microTag, m_fmtTag, tx, py + S(8.0f), tw, S(14.0f),
                             Theme::WithAlpha(priCol, 0.90f * cf));
            Gfx::DrawTextStr(dc, m_surf, m_title, m_fmtTitle, tx, py + S(21.0f), tw, S(28.0f),
                             Theme::WithAlpha(Theme::TextPri, cf));

            if (showRecTimer) {
                Gfx::DrawTextStr(dc, m_surf, CachedDurationStr(), m_fmtTimer,
                                 px + pw - S(82.0f), py, S(64.0f), ph,
                                 Theme::WithAlpha(Theme::CyberYellow, cf));
            }
        }

        dc->PopAxisAlignedClip();
    }

    m_surf.EndDraw();
}

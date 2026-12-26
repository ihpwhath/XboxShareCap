#include "toast.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t ISLAND_WND_CLASS[] = L"XboxShareCap_DynamicIslandWnd";
constexpr float   ISLAND_CANVAS_W    = 360.0f;
constexpr float   ISLAND_CANVAS_H    = 88.0f;
constexpr float   ISLAND_TOP_PAD     = 14.0f;

constexpr float   PILL_H_BANNER      = 42.0f;
constexpr float   PILL_H_MINI        = 30.0f;
constexpr float   PILL_W_MINI        = 104.0f;
constexpr float   PILL_W_BEAD        = 68.0f;

std::wstring FormatRecDuration(ULONGLONG elapsedMs) {
    uint64_t totalSec = elapsedMs / 1000ULL;
    uint64_t mins     = totalSec / 60ULL;
    uint64_t secs     = totalSec % 60ULL;
    wchar_t buf[24]{};
    swprintf(buf, std::size(buf), L"%02llu:%02llu",
             static_cast<unsigned long long>(mins),
             static_cast<unsigned long long>(secs));
    return buf;
}

float EstimateBannerWidth(const std::wstring& txt, bool hasTimer) {
    float units = 0.0f;
    for (wchar_t c : txt) {
        units += (c > 0x7F) ? 14.5f : 8.2f;
    }
    float w = 58.0f + units + (hasTimer ? 60.0f : 14.0f);
    return std::max(168.0f, std::min(316.0f, w));
}

void DrawCheckIcon(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.8f, sz * 0.13f);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.28f, cy + sz * 0.02f),
                 D2D1::Point2F(cx - sz * 0.06f, cy + sz * 0.24f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.06f, cy + sz * 0.24f),
                 D2D1::Point2F(cx + sz * 0.30f, cy - sz * 0.22f), br, sw, st);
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

    // WS_EX_TRANSPARENT + WS_EX_NOACTIVATE: 100% click-through & never steals focus from games!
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
    m_fontScale = 0.0f;
}

void ToastWindow::EnsureFonts() {
    if (m_fmtTitle && std::fabs(m_fontScale - m_scale) < 0.005f) return;
    ReleaseFonts();
    auto& eng   = GpuEngine::Instance();
    m_fontScale = m_scale;
    m_fmtTitle  = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtTimer  = eng.CreateTextFormat(L"Segoe UI", S(13.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                       DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void ToastWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_dpi   = GpuEngine::GetMonitorDpi(mon);
    m_scale = static_cast<float>(m_dpi) / 96.0f;
    if (m_scale < 0.85f) m_scale = 0.85f;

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
        m_openSpring.velocity = 1.6f;
        m_wSpring.Snap(PILL_W_BEAD);
        m_hSpring.Snap(PILL_H_MINI);
        m_contentFade.Snap(0.0f);
    } else {
        // Live Dynamic Island elastic morph pulse!
        m_wSpring.velocity += 220.0f;
        m_contentFade.Snap(0.35f);
    }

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
    m_pulseZeroMs = GetTickCount64();
    m_icon        = IslandIcon::Recording;
    m_title       = L"正在录屏";

    const bool wasHidden = (m_state == State::Hidden);
    PositionOnActiveMonitor();

    if (wasHidden) {
        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.6f;
        m_wSpring.Snap(PILL_W_BEAD);
        m_hSpring.Snap(PILL_H_MINI);
        m_contentFade.Snap(0.0f);
    } else {
        m_wSpring.velocity += 180.0f;
    }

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
    // Expand for 2.2s so user sees "● 正在录屏 00:00", then morph down into compact live mini-pill
    SetTimer(m_hwnd, TIMER_TOAST_HOLD, 2200, nullptr);
    SetAnimating(true);
}

void ToastWindow::StopRecordingIsland(const std::wstring& savedSummary) {
    m_recording = false;
    ShowBanner(IslandIcon::Check, savedSummary, 2100);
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
        moving |= m_openSpring.Step(dt, 0.19f, 0.96f);
        moving |= m_wSpring.Step(dt, 0.22f, 0.92f);
        moving |= m_hSpring.Step(dt, 0.22f, 0.92f);
        moving |= m_contentFade.Step(dt, 0.12f, 1.0f);
        if (m_openSpring.value <= 0.02f) {
            SetAnimating(false);
            m_state = State::Hidden;
            ShowWindow(m_hwnd, SW_HIDE);
            return;
        }
    } else {
        // Silky iPhone Dynamic Island spring bounce!
        moving |= m_openSpring.Step(dt, 0.34f, 0.74f);
        moving |= m_wSpring.Step(dt, 0.36f, 0.74f);
        moving |= m_hSpring.Step(dt, 0.34f, 0.76f);
        moving |= m_contentFade.Step(dt, 0.22f, 0.92f);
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
            // Once liquid morph finishes, release 144Hz VSync pacer and switch to ultra-low-power
            // 5Hz pulse timer so long recordings incur ~0.01% CPU/GPU overhead during gameplay!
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
                    // Morph smoothly into unobtrusive mini live recording Dynamic Island pill!
                    m_state              = State::RecMini;
                    m_wSpring.target     = PILL_W_MINI;
                    m_hSpring.target     = PILL_H_MINI;
                    m_contentFade.target = 1.0f;
                    SetAnimating(true);
                } else if (m_state == State::BannerExpand || m_state == State::BannerHold) {
                    if (m_recording) {
                        // Return gracefully back to live recording mini pill!
                        m_state              = State::RecMini;
                        m_icon               = IslandIcon::Recording;
                        m_wSpring.target     = PILL_W_MINI;
                        m_hSpring.target     = PILL_H_MINI;
                        m_contentFade.target = 1.0f;
                        SetAnimating(true);
                    } else {
                        m_state              = State::Closing;
                        m_openSpring.target  = 0.0f;
                        m_wSpring.target     = PILL_W_BEAD;
                        m_hSpring.target     = PILL_H_MINI * 0.85f;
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
    const float pw     = S(std::max(44.0f, m_wSpring.value));
    const float ph     = S(std::max(22.0f, m_hSpring.value));
    const float pr     = ph * 0.5f;
    const float cx     = static_cast<float>(m_surf.Width()) * 0.5f;
    const float slideY = (1.0f - openP) * -S(14.0f);
    const float px     = cx - pw * 0.5f;
    const float py     = S(ISLAND_TOP_PAD) + slideY;

    // 1. Soft GPU contact + ambient shadow beneath Dynamic Island
    for (int i = 4; i >= 1; --i) {
        float sp = S(static_cast<float>(i) * 2.8f);
        float yo = S(static_cast<float>(i) * 1.6f);
        float sa = (0.04f + (5 - i) * 0.045f) * alpha;
        Gfx::FillRR(dc, m_surf, px - sp * 0.4f, py - sp * 0.1f + yo, pw + sp * 0.8f, ph + sp * 0.6f,
                    pr + sp * 0.3f, Theme::Rgba(0, 0, 0, sa));
    }

    // 2. Signature Jet-Black Apple Dynamic Island Capsule (deep obsidian top-to-bottom)
    Gfx::FillVertGradRR(dc, px, py, pw, ph, pr,
                        Theme::Rgba(18, 20, 25, 0.97f * alpha),
                        Theme::Rgba( 7,  8, 11, 0.99f * alpha));

    // Subtle specular glass rim (very refined, never loud)
    const bool isErr = (m_icon == IslandIcon::Error);
    const bool isRec = (m_state == State::RecExpanded || m_state == State::RecMini);
    D2D1_COLOR_F rimCol = isErr ? Theme::WithAlpha(Theme::Crimson, 0.65f * alpha)
                        : isRec ? Theme::WithAlpha(Theme::Crimson, 0.38f * alpha)
                                : Theme::Rgba(255, 255, 255, 0.16f * alpha);
    Gfx::DrawRR(dc, m_surf, px + S(0.5f), py + S(0.5f), pw - S(1.0f), ph - S(1.0f), pr, rimCol, S(1.0f));
    dc->DrawLine(D2D1::Point2F(px + pr, py + S(1.0f)), D2D1::Point2F(px + pw - pr, py + S(1.0f)),
                 m_surf.Brush(Theme::Rgba(255, 255, 255, 0.24f * alpha)), S(0.9f));

    // 3. Content clipped gracefully inside the morphing pill
    const float cf = std::max(0.0f, std::min(1.0f, m_contentFade.value * alpha));
    if (cf > 0.03f) {
        dc->PushAxisAlignedClip(D2D1::RectF(px + S(4), py, px + pw - S(4), py + ph), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        const float cy = py + ph * 0.5f;

        if (m_state == State::RecMini) {
            // Compact Live Recording Island: breathing crimson dot + crisp MM:SS
            const double sec = static_cast<double>(GetTickCount64() - m_pulseZeroMs) / 1000.0;
            const float breath = 0.5f + 0.5f * static_cast<float>(std::sin(sec * 3.8));
            const float dotX   = px + S(20);
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, cy), S(7.5f), S(7.5f)),
                            m_surf.Brush(Theme::WithAlpha(Theme::Crimson, (0.14f + 0.24f * breath) * cf)));
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, cy), S(4.0f), S(4.0f)),
                            m_surf.Brush(Theme::WithAlpha(Theme::Crimson, (0.78f + 0.22f * breath) * cf)));

            std::wstring dur = FormatRecDuration(GetTickCount64() - m_recStartMs);
            Gfx::DrawTextStr(dc, m_surf, dur, m_fmtTimer, px + S(32), py, pw - S(48), ph,
                             Theme::WithAlpha(Theme::TextPri, cf));
        } else {
            // Expanded Dynamic Island: Icon (left) + Title + Optional Live Timer (right)
            const float icX = px + S(23);
            switch (m_icon) {
                case IslandIcon::Camera:
                    Gfx::Icons::Camera(dc, m_surf, icX, cy, S(18), Theme::WithAlpha(Theme::Emerald, cf));
                    break;
                case IslandIcon::Recording: {
                    const double sec = static_cast<double>(GetTickCount64() - m_pulseZeroMs) / 1000.0;
                    const float breath = 0.5f + 0.5f * static_cast<float>(std::sin(sec * 4.2));
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icX, cy), S(9.0f), S(9.0f)),
                                    m_surf.Brush(Theme::WithAlpha(Theme::Crimson, (0.16f + 0.26f * breath) * cf)));
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icX, cy), S(4.8f), S(4.8f)),
                                    m_surf.Brush(Theme::WithAlpha(Theme::Crimson, cf)));
                    break;
                }
                case IslandIcon::Check:
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icX, cy), S(9.5f), S(9.5f)),
                                    m_surf.Brush(Theme::WithAlpha(Theme::Emerald, 0.20f * cf)));
                    DrawCheckIcon(dc, m_surf, icX, cy, S(14), Theme::WithAlpha(Theme::Emerald, cf));
                    break;
                case IslandIcon::Error:
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icX, cy), S(9.5f), S(9.5f)),
                                    m_surf.Brush(Theme::WithAlpha(Theme::Crimson, 0.22f * cf)));
                    Gfx::Icons::CloseX(dc, m_surf, icX, cy, S(12), Theme::WithAlpha(Theme::Crimson, cf));
                    break;
                default:
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icX, cy), S(8.5f), S(8.5f)),
                                    m_surf.Brush(Theme::WithAlpha(Theme::Emerald, 0.22f * cf)));
                    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icX, cy), S(4.2f), S(4.2f)),
                                    m_surf.Brush(Theme::WithAlpha(Theme::Emerald, cf)));
                    break;
            }

            const bool showRecTimer = (m_state == State::RecExpanded && m_recording);
            const float rightReserve = showRecTimer ? S(64) : S(16);
            Gfx::DrawTextStr(dc, m_surf, m_title, m_fmtTitle, px + S(42), py, pw - S(42) - rightReserve, ph,
                             Theme::WithAlpha(Theme::TextPri, cf));

            if (showRecTimer) {
                std::wstring dur = FormatRecDuration(GetTickCount64() - m_recStartMs);
                Gfx::DrawTextStr(dc, m_surf, dur, m_fmtTimer, px + pw - S(62), py, S(46), ph,
                                 Theme::WithAlpha(Theme::Crimson, cf));
            }
        }

        dc->PopAxisAlignedClip();
    }

    m_surf.EndDraw();
}

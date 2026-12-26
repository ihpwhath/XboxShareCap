#include "ui_window.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace {

constexpr wchar_t UI_WND_CLASS[] = L"XboxShareCap_GpuSettingsWnd";
constexpr float   UI_PAD         = 28.0f;
constexpr float   UI_PANEL_W     = 424.0f;
constexpr float   UI_PANEL_H     = 568.0f;
constexpr float   UI_LOGICAL_W   = UI_PANEL_W + UI_PAD * 2.0f;
constexpr float   UI_LOGICAL_H   = UI_PANEL_H + UI_PAD * 2.0f;

void SafeReleaseFmt(IDWriteTextFormat*& f) {
    if (f) { f->Release(); f = nullptr; }
}

} // namespace

int SettingsWindow::LongPressMsToIdx(int ms) {
    if (ms <= 450) return 0;
    if (ms <= 700) return 1;
    if (ms <= 900) return 2;
    return 3;
}

int SettingsWindow::IdxToLongPressMs(int idx) {
    static constexpr int kVals[4] = { 400, 600, 800, 1000 };
    return kVals[std::max(0, std::min(3, idx))];
}

bool SettingsWindow::Create(HINSTANCE hInst, HWND /*ownerOrParent*/, HICON appIcon,
                            const AppConfig& cfg, UiCallbacks callbacks) {
    m_hInst = hInst;
    m_cfg   = cfg;
    m_cb    = std::move(callbacks);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hIcon         = appIcon;
    wc.hIconSm       = appIcon;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = UI_WND_CLASS;
    RegisterClassExW(&wc);

    m_dpi   = GpuEngine::GetMonitorDpi(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    m_scale = std::max(0.85f, static_cast<float>(m_dpi) / 96.0f);

    const int w = Si(UI_LOGICAL_W);
    const int h = Si(UI_LOGICAL_H);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    // WS_EX_APPWINDOW + WS_EX_NOREDIRECTIONBITMAP: appears cleanly in Taskbar + 100% GPU DirectComposition!
    m_hwnd = CreateWindowExW(
        WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        UI_WND_CLASS,
        APP_TITLE,
        WS_POPUP | WS_MINIMIZEBOX,
        x, y, w, h,
        nullptr, nullptr, hInst, this);
    if (!m_hwnd) return false;

    m_surf.BindWindow(m_hwnd);
    m_surf.EnsureSize(w, h);
    EnsureFonts();

    if (appIcon) {
        SendMessageW(m_hwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(appIcon));
        SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIcon));
    }

    SyncSpringTargets(true);
    return true;
}

void SettingsWindow::Destroy() {
    SetAnimating(false);
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseFonts();
    m_surf.Release();
    m_visible = false;
    m_closing = false;
}

void SettingsWindow::ReleaseFonts() {
    SafeReleaseFmt(m_fmtBrand);
    SafeReleaseFmt(m_fmtNavTitle);
    SafeReleaseFmt(m_fmtHeroTitle);
    SafeReleaseFmt(m_fmtBadge);
    SafeReleaseFmt(m_fmtRow);
    SafeReleaseFmt(m_fmtSection);
    SafeReleaseFmt(m_fmtSeg);
    SafeReleaseFmt(m_fmtBtn);
    m_fontScale = 0.0f;
}

void SettingsWindow::EnsureFonts() {
    if (m_fmtBrand && std::fabs(m_fontScale - m_scale) < 0.005f) return;
    ReleaseFonts();
    auto& eng   = GpuEngine::Instance();
    m_fontScale = m_scale;
    m_fmtBrand     = eng.CreateTextFormat(L"Segoe UI",           S(16.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtNavTitle  = eng.CreateTextFormat(L"Microsoft YaHei UI", S(15.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtHeroTitle = eng.CreateTextFormat(L"Microsoft YaHei UI", S(15.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtBadge     = eng.CreateTextFormat(L"Microsoft YaHei UI", S(11.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtRow       = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.0f), DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtSection   = eng.CreateTextFormat(L"Microsoft YaHei UI", S(12.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtSeg       = eng.CreateTextFormat(L"Microsoft YaHei UI", S(13.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtBtn       = eng.CreateTextFormat(L"Microsoft YaHei UI", S(13.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void SettingsWindow::UpdateDpi(UINT newDpi, bool reposition) {
    if (newDpi < 72) newDpi = 96;
    m_dpi   = newDpi;
    m_scale = std::max(0.85f, static_cast<float>(m_dpi) / 96.0f);
    const int w = Si(UI_LOGICAL_W);
    const int h = Si(UI_LOGICAL_H);
    m_surf.EnsureSize(w, h);
    EnsureFonts();
    if (m_hwnd && reposition) {
        SetWindowPos(m_hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void SettingsWindow::SetAnimating(bool on) {
    if (m_animating == on) return;
    m_animating = on;
    if (on) {
        m_clock.Reset();
        VsyncPacer::Instance().Acquire();
    } else {
        VsyncPacer::Instance().Release();
    }
}

void SettingsWindow::SyncSpringTargets(bool instant) {
    const float tVals[5] = {
        m_cfg.enableLongPressRec ? 1.0f : 0.0f,
        m_cfg.pauseGameOnOverlay ? 1.0f : 0.0f,
        m_cfg.autoStart          ? 1.0f : 0.0f,
        m_cfg.showNotifications  ? 1.0f : 0.0f,
        m_cfg.enableHaptics      ? 1.0f : 0.0f,
    };
    const float pageT  = m_advancedPage ? 1.0f : 0.0f;
    const float fbSegT = static_cast<float>(std::max(0, std::min(2, m_cfg.fallbackMode)));
    const float lpSegT = static_cast<float>(LongPressMsToIdx(m_cfg.longPressMs));

    if (instant) {
        for (int i = 0; i < 5; ++i) m_toggleSpring[i].Snap(tVals[i]);
        m_pageSpring.Snap(pageT);
        m_fbSegSpring.Snap(fbSegT);
        m_lpSegSpring.Snap(lpSegT);
        m_btnPress[0].Snap(0.0f);
        m_btnPress[1].Snap(0.0f);
    } else {
        for (int i = 0; i < 5; ++i) m_toggleSpring[i].target = tVals[i];
        m_pageSpring.target  = pageT;
        m_fbSegSpring.target = fbSegT;
        m_lpSegSpring.target = lpSegT;
    }
}

void SettingsWindow::ShowAndActivate() {
    if (!m_hwnd) return;
    const UINT curDpi = GpuEngine::GetWindowDpi(m_hwnd);
    if (curDpi != m_dpi) UpdateDpi(curDpi, true);

    const bool wasHidden = !m_visible;
    m_visible = true;
    m_closing = false;

    if (wasHidden) {
        // Center smoothly on the monitor containing the cursor
        POINT pt{};
        GetCursorPos(&pt);
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (GetMonitorInfoW(mon, &mi)) area = mi.rcWork;
        const int w = Si(UI_LOGICAL_W);
        const int h = Si(UI_LOGICAL_H);
        const int x = area.left + ((area.right - area.left) - w) / 2;
        const int y = area.top  + ((area.bottom - area.top) - h) / 2;
        SetWindowPos(m_hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);

        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.8f;
    }
    m_openSpring.target = 1.0f;
    SyncSpringTargets(wasHidden);

    Render();
    ShowWindow(m_hwnd, IsIconic(m_hwnd) ? SW_RESTORE : SW_SHOWNORMAL);
    SetForegroundWindow(m_hwnd);
    SetAnimating(true);
}

void SettingsWindow::HideToTray() {
    if (!m_hwnd || !m_visible || m_closing) return;
    m_closing           = true;
    m_openSpring.target = 0.0f;
    SetAnimating(true);
}

void SettingsWindow::FinishHide() {
    SetAnimating(false);
    m_visible      = false;
    m_closing      = false;
    m_hoverId      = HitId::None;
    m_downId       = HitId::None;
    ShowWindow(m_hwnd, SW_HIDE);
}

void SettingsWindow::UpdateState(const AppConfig& cfg, const ControllerStatus& status) {
    m_cfg    = cfg;
    m_status = status;
    SyncSpringTargets(!m_visible);
    if (m_visible && !m_closing) {
        SetAnimating(true);
        Render();
    }
}

void SettingsWindow::StepAnimation() {
    if (!m_animating || !m_visible) {
        SetAnimating(false);
        return;
    }

    const float dt = m_clock.Tick();
    bool moving = false;

    if (m_closing) {
        moving |= m_openSpring.Step(dt, 0.16f, 0.96f);
        if (m_openSpring.value <= 0.02f) {
            FinishHide();
            return;
        }
    } else {
        moving |= m_openSpring.Step(dt, 0.28f, 0.82f);
    }

    moving |= m_pageSpring.Step(dt, 0.30f, 0.84f);
    moving |= m_fbSegSpring.Step(dt, 0.22f, 0.82f);
    moving |= m_lpSegSpring.Step(dt, 0.22f, 0.82f);
    for (int i = 0; i < 5; ++i) {
        moving |= m_toggleSpring[i].Step(dt, 0.23f, 0.80f);
    }
    moving |= m_btnPress[0].Step(dt, 0.15f, 0.86f);
    moving |= m_btnPress[1].Step(dt, 0.15f, 0.86f);

    Render();

    if (!moving && !m_closing) {
        SetAnimating(false);
    }
}

SettingsWindow::HitId SettingsWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) return it->id;
    }
    return HitId::None;
}

void SettingsWindow::OnClick(HitId id) {
    bool cfgChanged = false;

    switch (id) {
        case HitId::BtnMinimize:
            ShowWindow(m_hwnd, SW_MINIMIZE);
            return;
        case HitId::BtnClose:
        case HitId::BtnHideTray:
            if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
            else HideToTray();
            return;
        case HitId::BtnExit:
            if (m_advancedPage) {
                m_advancedPage = false;
                SyncSpringTargets(false);
                SetAnimating(true);
                return;
            }
            if (m_cb.onExitApp) m_cb.onExitApp();
            return;
        case HitId::BtnNavBack:
            m_advancedPage = false;
            SyncSpringTargets(false);
            SetAnimating(true);
            return;
        case HitId::RowOpenAdvanced:
            m_advancedPage = true;
            SyncSpringTargets(false);
            SetAnimating(true);
            return;
        case HitId::RowToggleRec:
            m_cfg.enableLongPressRec = !m_cfg.enableLongPressRec;
            cfgChanged = true;
            break;
        case HitId::RowTogglePauseGame:
            m_cfg.pauseGameOnOverlay = !m_cfg.pauseGameOnOverlay;
            cfgChanged = true;
            break;
        case HitId::RowToggleAutoStart:
            m_cfg.autoStart = !m_cfg.autoStart;
            cfgChanged = true;
            break;
        case HitId::RowToggleNotify:
            m_cfg.showNotifications = !m_cfg.showNotifications;
            cfgChanged = true;
            break;
        case HitId::RowToggleHaptics:
            m_cfg.enableHaptics = !m_cfg.enableHaptics;
            cfgChanged = true;
            break;
        case HitId::SegFbNone:
            if (m_cfg.fallbackMode != FALLBACK_NONE)      { m_cfg.fallbackMode = FALLBACK_NONE;      cfgChanged = true; }
            break;
        case HitId::SegFbViewMenu:
            if (m_cfg.fallbackMode != FALLBACK_VIEW_MENU) { m_cfg.fallbackMode = FALLBACK_VIEW_MENU; cfgChanged = true; }
            break;
        case HitId::SegFbGuide:
            if (m_cfg.fallbackMode != FALLBACK_GUIDE)     { m_cfg.fallbackMode = FALLBACK_GUIDE;     cfgChanged = true; }
            break;
        case HitId::SegLp400:
        case HitId::SegLp600:
        case HitId::SegLp800:
        case HitId::SegLp1000: {
            int ms = IdxToLongPressMs(static_cast<int>(id) - static_cast<int>(HitId::SegLp400));
            if (m_cfg.longPressMs != ms) { m_cfg.longPressMs = ms; cfgChanged = true; }
            break;
        }
        case HitId::BtnPreviewOverlay:
            if (m_cb.onPreviewOverlay) m_cb.onPreviewOverlay();
            return;
        default:
            return;
    }

    if (cfgChanged) {
        SyncSpringTargets(false);
        SetAnimating(true);
        if (m_cb.onConfigChanged) m_cb.onConfigChanged(m_cfg);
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
        case WM_NCHITTEST: {
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &pt);
            const int px = Si(UI_PAD);
            const int py = Si(UI_PAD);
            if (pt.x < px || pt.x > px + Si(UI_PANEL_W) ||
                pt.y < py || pt.y > py + Si(UI_PANEL_H)) {
                return HTTRANSPARENT;
            }
            return HTCLIENT;
        }

        case WM_PAINT:
            ValidateRect(m_hwnd, nullptr);
            if (m_visible) Render();
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE && m_visible) {
                Render();
            }
            return 0;

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            UpdateDpi(newDpi, true);
            if (m_visible) Render();
            return 0;
        }

        case WM_CLOSE:
            if (m_cb.onMinimizeToTray) m_cb.onMinimizeToTray();
            else HideToTray();
            return 0;

        case WM_CAPTURECHANGED:
            m_downId = HitId::None;
            m_btnPress[0].target = 0.0f;
            m_btnPress[1].target = 0.0f;
            return 0;

        case WM_MOUSEMOVE: {
            if (!m_trackingMouse) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_trackingMouse = true;
            }
            HitId hit = HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (hit != m_hoverId) {
                m_hoverId = hit;
                if (m_visible) Render();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_trackingMouse = false;
            if (m_hoverId != HitId::None) {
                m_hoverId = HitId::None;
                if (m_visible) Render();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const int mx = GET_X_LPARAM(lParam);
            const int my = GET_Y_LPARAM(lParam);
            HitId hit = HitTest(mx, my);
            if (hit == HitId::None) {
                POINT pt{mx, my};
                if (PtInRect(&m_headerDragRect, pt)) {
                    ReleaseCapture();
                    SendMessageW(m_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    return 0;
                }
            }
            m_downId = hit;
            if (hit == HitId::BtnExit)     { m_btnPress[0].target = 1.0f; SetAnimating(true); }
            if (hit == HitId::BtnHideTray) { m_btnPress[1].target = 1.0f; SetAnimating(true); }
            if (m_visible) Render();
            return 0;
        }

        case WM_LBUTTONUP: {
            HitId hit     = HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            HitId wasDown = m_downId;
            m_downId      = HitId::None;
            m_btnPress[0].target = 0.0f;
            m_btnPress[1].target = 0.0f;
            SetAnimating(true);
            if (hit != HitId::None && hit == wasDown) {
                OnClick(hit);
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (m_advancedPage) {
                    m_advancedPage = false;
                    SyncSpringTargets(false);
                    SetAnimating(true);
                } else if (m_cb.onMinimizeToTray) {
                    m_cb.onMinimizeToTray();
                } else {
                    HideToTray();
                }
                return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void SettingsWindow::Render() {
    auto* dc = m_surf.BeginDraw();
    if (!dc) return;

    m_hits.clear();
    const int bufW    = m_surf.Width();
    const int bufH    = m_surf.Height();
    const float openP = m_openSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, openP * 1.22f));
    if (alpha <= 0.01f) {
        m_surf.EndDraw();
        return;
    }

    const float sc = 0.955f + 0.045f * openP;
    const float cx = static_cast<float>(bufW) * 0.5f;
    const float cy = static_cast<float>(bufH) * 0.5f;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(cx, cy)));

    const float px = S(UI_PAD);
    const float py = S(UI_PAD);
    const float pw = S(UI_PANEL_W);
    const float ph = S(UI_PANEL_H);
    const float pr = S(26.0f);

    Gfx::DrawGlassPanel(dc, m_surf, px, py, pw, ph, pr, m_scale, false);

    auto addHit = [&](HitId id, float x, float y, float w, float h) {
        m_hits.push_back({ id, { static_cast<LONG>(x), static_cast<LONG>(y),
                                 static_cast<LONG>(x + w), static_cast<LONG>(y + h) } });
    };

    const float pageP = std::max(0.0f, std::min(1.0f, m_pageSpring.value));

    // ------------------------------------------------------------------------
    // Header (y = 14..58)
    // ------------------------------------------------------------------------
    const float hdrY = py + S(14.0f);
    const float hdrH = S(36.0f);
    m_headerDragRect = {
        static_cast<LONG>(px), static_cast<LONG>(py),
        static_cast<LONG>(px + pw), static_cast<LONG>(py + S(58.0f))
    };

    // Main page branding (cross-fades cleanly with NavigationStack)
    if (pageP < 0.96f) {
        const float a0 = (1.0f - pageP) * alpha;
        if (auto* ico = m_surf.GetAppIcon(m_hInst, Si(24.0f))) {
            const float ix = px + S(20.0f);
            const float iy = hdrY + (hdrH - S(24.0f)) * 0.5f;
            dc->DrawBitmap(ico, D2D1::RectF(ix, iy, ix + S(24.0f), iy + S(24.0f)), a0);
        }
        Gfx::DrawTextStr(dc, m_surf, L"XboxShareCap", m_fmtBrand,
                         px + S(52.0f), hdrY, S(180.0f), hdrH, Theme::WithAlpha(Theme::TextPri, a0));
    }

    // Advanced page iOS "< 返回" + centered "高级设置"
    if (pageP > 0.04f) {
        const float a1 = pageP * alpha;
        const float bx = px + S(16.0f);
        const float by = hdrY + S(3.0f);
        const float bw = S(68.0f);
        const float bh = S(30.0f);
        if (m_advancedPage) addHit(HitId::BtnNavBack, bx, by, bw, bh);
        const bool bkHov = (m_hoverId == HitId::BtnNavBack);
        if (bkHov) {
            Gfx::FillRR(dc, m_surf, bx, by, bw, bh, bh * 0.5f, Theme::WithAlpha(Theme::Emerald, 0.14f * a1));
        }
        Gfx::Icons::ChevronLeft(dc, m_surf, bx + S(14.0f), by + bh * 0.5f, S(13.0f), Theme::WithAlpha(Theme::Emerald, a1));
        Gfx::DrawTextStr(dc, m_surf, L"返回", m_fmtBtn, bx + S(18.0f), by, S(44.0f), bh, Theme::WithAlpha(Theme::Emerald, a1));
        Gfx::DrawTextStr(dc, m_surf, L"高级设置", m_fmtNavTitle,
                         px + S(100.0f), hdrY, pw - S(200.0f), hdrH, Theme::WithAlpha(Theme::TextPri, a1));
    }

    // Window controls (Minimize & Close-to-Tray)
    const float ctlSz = S(28.0f);
    const float clX   = px + pw - S(20.0f) - ctlSz;
    const float mnX   = clX - S(8.0f) - ctlSz;
    const float ctlY  = hdrY + (hdrH - ctlSz) * 0.5f;

    addHit(HitId::BtnMinimize, mnX, ctlY, ctlSz, ctlSz);
    addHit(HitId::BtnClose,    clX, ctlY, ctlSz, ctlSz);

    Gfx::FillRR(dc, m_surf, mnX, ctlY, ctlSz, ctlSz, ctlSz * 0.5f,
                Theme::Rgba(255, 255, 255, (m_hoverId == HitId::BtnMinimize ? 0.14f : 0.055f) * alpha));
    Gfx::Icons::MinimizeDash(dc, m_surf, mnX + ctlSz * 0.5f, ctlY + ctlSz * 0.5f, S(12.0f),
                             Theme::WithAlpha(m_hoverId == HitId::BtnMinimize ? Theme::TextPri : Theme::TextSec, alpha));

    Gfx::FillRR(dc, m_surf, clX, ctlY, ctlSz, ctlSz, ctlSz * 0.5f,
                Theme::Rgba(255, 255, 255, (m_hoverId == HitId::BtnClose ? 0.14f : 0.055f) * alpha));
    Gfx::Icons::CloseX(dc, m_surf, clX + ctlSz * 0.5f, ctlY + ctlSz * 0.5f, S(11.5f),
                       Theme::WithAlpha(m_hoverId == HitId::BtnClose ? Theme::TextPri : Theme::TextSec, alpha));

    dc->DrawLine(D2D1::Point2F(px + S(20.0f), py + S(58.0f)),
                 D2D1::Point2F(px + pw - S(20.0f), py + S(58.0f)),
                 m_surf.Brush(Theme::WithAlpha(Theme::Divider, alpha)), S(1.0f));

    // ------------------------------------------------------------------------
    // Body Viewport — Clipped for Smooth iOS NavigationStack Slide!
    // ------------------------------------------------------------------------
    const float bodyX = px + S(20.0f);
    const float bodyY = py + S(70.0f);
    const float bodyW = pw - S(40.0f);
    const float bodyH = ph - S(142.0f);

    dc->PushAxisAlignedClip(D2D1::RectF(px + S(4.0f), bodyY - S(4.0f), px + pw - S(4.0f), bodyY + bodyH + S(4.0f)),
                            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // ==================== PAGE 0: MAIN SETTINGS ====================
    if (pageP < 0.99f) {
        const float ox = bodyX - pageP * bodyW * 0.30f;
        const float a0 = (1.0f - pageP * 0.85f) * alpha;
        const bool interact0 = (!m_advancedPage && pageP < 0.25f);

        // 1. Hero Controller Status Card
        const float heroY = bodyY;
        const float heroH = S(70.0f);
        const float heroR = S(18.0f);
        const D2D1_COLOR_F heroBorder = m_status.connected
            ? Theme::WithAlpha(Theme::Emerald, 0.30f * a0)
            : Theme::WithAlpha(Theme::CardBorder, a0);
        Gfx::DrawGlassCard(dc, m_surf, ox, heroY, bodyW, heroH, heroR, heroBorder, S(1.0f));

        if (m_status.connected) {
            D2D1_GRADIENT_STOP st[2] = {
                { 0.0f, Theme::WithAlpha(Theme::Emerald, 0.14f * a0) },
                { 1.0f, Theme::WithAlpha(Theme::Emerald, 0.00f) }
            };
            ID2D1GradientStopCollection* scCol = nullptr;
            if (SUCCEEDED(dc->CreateGradientStopCollection(st, 2, &scCol)) && scCol) {
                ID2D1RadialGradientBrush* rb = nullptr;
                if (SUCCEEDED(dc->CreateRadialGradientBrush(
                        D2D1::RadialGradientBrushProperties(
                            D2D1::Point2F(ox + S(36.0f), heroY + heroH * 0.5f),
                            D2D1::Point2F(0, 0), S(140.0f), heroH),
                        scCol, &rb)) && rb) {
                    dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(ox, heroY, ox + bodyW, heroY + heroH), heroR, heroR), rb);
                    rb->Release();
                }
                scCol->Release();
            }
        }

        const float iwSz = S(40.0f);
        const float iwX  = ox + S(14.0f);
        const float iwY  = heroY + (heroH - iwSz) * 0.5f;
        Gfx::FillRR(dc, m_surf, iwX, iwY, iwSz, iwSz, S(12.0f),
                    m_status.connected ? Theme::WithAlpha(Theme::Emerald, 0.18f * a0)
                                       : Theme::Rgba(255, 255, 255, 0.06f * a0));
        Gfx::Icons::Gamepad(dc, m_surf, iwX + iwSz * 0.5f, iwY + iwSz * 0.5f, S(22.0f),
                            Theme::WithAlpha(m_status.connected ? Theme::Emerald : Theme::TextMuted, a0));

        const std::wstring statusLabel = m_status.connected ? L"Xbox 手柄已连接" : L"等待手柄连接";
        Gfx::DrawTextStr(dc, m_surf, statusLabel, m_fmtHeroTitle,
                         iwX + iwSz + S(14.0f), heroY, bodyW - S(156.0f), heroH,
                         Theme::WithAlpha(m_status.connected ? Theme::TextPri : Theme::TextSec, a0));

        const std::wstring badgeTxt = !m_status.connected ? L"未连接"
                                    : (m_status.viaBluetooth ? L"蓝牙"
                                       : (m_status.viaUsbOrAdapter ? L"USB" : L"已就绪"));
        const float bgW = S(62.0f);
        const float bgH = S(24.0f);
        const float bgX = ox + bodyW - bgW - S(14.0f);
        const float bgY = heroY + (heroH - bgH) * 0.5f;
        Gfx::FillRR(dc, m_surf, bgX, bgY, bgW, bgH, bgH * 0.5f,
                    m_status.connected ? Theme::WithAlpha(Theme::Emerald, 0.16f * a0)
                                       : Theme::Rgba(255, 255, 255, 0.06f * a0));
        Gfx::DrawTextStr(dc, m_surf, badgeTxt, m_fmtBadge, bgX, bgY, bgW, bgH,
                         Theme::WithAlpha(m_status.connected ? Theme::Emerald : Theme::TextMuted, a0));

        // 2. Grouped Inset Switches Card (5 tactile Apple Settings rows)
        const float grpY = heroY + heroH + S(14.0f);
        const float rowH = S(52.0f);
        const float grpH = rowH * 5.0f;
        Gfx::DrawGlassCard(dc, m_surf, ox, grpY, bodyW, grpH, S(18.0f), Theme::WithAlpha(Theme::CardBorder, a0), S(1.0f));

        struct SwitchRow {
            HitId        id;
            const wchar_t* label;
            D2D1_COLOR_F badgeTint;
        };
        const SwitchRow rows[5] = {
            { HitId::RowToggleRec,       L"长按分享键录屏", Theme::Crimson },
            { HitId::RowTogglePauseGame, L"浮层时暂停游戏", Theme::Emerald },
            { HitId::RowToggleAutoStart, L"开机自动启动",   Theme::Rgba( 10, 132, 255, 1.0f) },
            { HitId::RowToggleNotify,    L"灵动岛提示",     Theme::Rgba(191,  90, 242, 1.0f) },
            { HitId::RowToggleHaptics,   L"手柄触觉反馈",   Theme::Rgba(255, 159,  10, 1.0f) },
        };

        for (int i = 0; i < 5; ++i) {
            const float ry = grpY + i * rowH;
            if (interact0) addHit(rows[i].id, ox, ry, bodyW, rowH);

            if (m_hoverId == rows[i].id) {
                Gfx::FillRR(dc, m_surf, ox + S(4.0f), ry + S(2.0f), bodyW - S(8.0f), rowH - S(4.0f), S(12.0f),
                            Theme::Rgba(255, 255, 255, 0.045f * a0));
            }
            if (i > 0) {
                dc->DrawLine(D2D1::Point2F(ox + S(56.0f), ry), D2D1::Point2F(ox + bodyW - S(14.0f), ry),
                             m_surf.Brush(Theme::WithAlpha(Theme::Divider, a0)), S(1.0f));
            }

            // Apple Settings rounded square SF-Symbol badge
            const float bSz = S(28.0f);
            const float bX  = ox + S(14.0f);
            const float bY  = ry + (rowH - bSz) * 0.5f;
            Gfx::FillRR(dc, m_surf, bX, bY, bSz, bSz, S(8.0f), Theme::WithAlpha(rows[i].badgeTint, 0.18f * a0));
            const D2D1_COLOR_F icCol = Theme::WithAlpha(rows[i].badgeTint, a0);
            const float icX = bX + bSz * 0.5f;
            const float icY = bY + bSz * 0.5f;
            const float icS = S(16.0f);
            switch (i) {
                case 0: Gfx::Icons::Record     (dc, m_surf, icX, icY, icS, icCol); break;
                case 1: Gfx::Icons::ShieldPause(dc, m_surf, icX, icY, icS, icCol); break;
                case 2: Gfx::Icons::Bolt       (dc, m_surf, icX, icY, icS, icCol); break;
                case 3: Gfx::Icons::Bell       (dc, m_surf, icX, icY, icS, icCol); break;
                case 4: Gfx::Icons::HapticWaves(dc, m_surf, icX, icY, icS, icCol); break;
            }

            Gfx::DrawTextStr(dc, m_surf, rows[i].label, m_fmtRow,
                             ox + S(54.0f), ry, bodyW - S(124.0f), rowH, Theme::WithAlpha(Theme::TextPri, a0));

            const float swW = S(44.0f);
            const float swH = S(25.0f);
            const float swX = ox + bodyW - swW - S(14.0f);
            const float swY = ry + (rowH - swH) * 0.5f;
            Gfx::DrawIosSwitch(dc, m_surf, swX, swY, swW, swH,
                               m_toggleSpring[i].value, m_toggleSpring[i].velocity, m_downId == rows[i].id);
        }

        // 3. Advanced Navigation Row Card
        const float advY = grpY + grpH + S(14.0f);
        const float advH = S(50.0f);
        if (interact0) addHit(HitId::RowOpenAdvanced, ox, advY, bodyW, advH);
        const bool advHov = (m_hoverId == HitId::RowOpenAdvanced);
        Gfx::DrawGlassCard(dc, m_surf, ox, advY, bodyW, advH, S(16.0f),
                           Theme::Rgba(255, 255, 255, (advHov ? 0.16f : 0.085f) * a0), S(1.0f));

        const float bSz = S(28.0f);
        const float bX  = ox + S(14.0f);
        const float bY  = advY + (advH - bSz) * 0.5f;
        Gfx::FillRR(dc, m_surf, bX, bY, bSz, bSz, S(8.0f), Theme::Rgba(255, 255, 255, 0.08f * a0));
        Gfx::Icons::Sliders(dc, m_surf, bX + bSz * 0.5f, bY + bSz * 0.5f, S(16.0f), Theme::WithAlpha(Theme::TextPri, a0));
        Gfx::DrawTextStr(dc, m_surf, L"高级设置与预览", m_fmtRow,
                         ox + S(54.0f), advY, bodyW - S(96.0f), advH, Theme::WithAlpha(Theme::TextPri, a0));
        Gfx::Icons::ChevronRight(dc, m_surf, ox + bodyW - S(22.0f), advY + advH * 0.5f, S(13.0f),
                                 Theme::WithAlpha(advHov ? Theme::TextPri : Theme::TextMuted, a0));
    }

    // ==================== PAGE 1: ADVANCED & PREVIEW ====================
    if (pageP > 0.01f) {
        const float ox = bodyX + (1.0f - pageP) * bodyW;
        const float a1 = pageP * alpha;
        const bool interact1 = (m_advancedPage && pageP > 0.75f);

        // Card 1: Fallback Trigger (关闭 / 双键 / 西瓜键)
        const float c1Y = bodyY;
        const float c1H = S(98.0f);
        Gfx::DrawGlassCard(dc, m_surf, ox, c1Y, bodyW, c1H, S(18.0f), Theme::WithAlpha(Theme::CardBorder, a1), S(1.0f));
        Gfx::DrawTextStr(dc, m_surf, L"分享键替代触发", m_fmtSection,
                         ox + S(16.0f), c1Y + S(12.0f), bodyW - S(32.0f), S(24.0f), Theme::WithAlpha(Theme::TextSec, a1));

        const float s1X = ox + S(14.0f);
        const float s1Y = c1Y + S(44.0f);
        const float s1W = bodyW - S(28.0f);
        const float s1H = S(38.0f);
        Gfx::FillRR(dc, m_surf, s1X, s1Y, s1W, s1H, S(11.0f), Theme::Rgba(0, 0, 0, 0.30f * a1));

        const float seg1W = (s1W - S(6.0f)) / 3.0f;
        const float g1X   = s1X + S(3.0f) + m_fbSegSpring.value * seg1W;
        Gfx::FillVertGradRR(dc, g1X, s1Y + S(3.0f), seg1W, s1H - S(6.0f), S(8.5f),
                            Theme::Rgba(255, 255, 255, 0.16f * a1), Theme::Rgba(255, 255, 255, 0.09f * a1));
        Gfx::DrawRR(dc, m_surf, g1X, s1Y + S(3.0f), seg1W, s1H - S(6.0f), S(8.5f),
                    Theme::Rgba(255, 255, 255, 0.18f * a1), S(0.9f));

        const wchar_t* fbNames[3] = { L"关闭", L"双键", L"西瓜键" };
        const HitId    fbIds[3]   = { HitId::SegFbNone, HitId::SegFbViewMenu, HitId::SegFbGuide };
        for (int i = 0; i < 3; ++i) {
            const float x = s1X + S(3.0f) + i * seg1W;
            if (interact1) addHit(fbIds[i], x, s1Y, seg1W, s1H);
            const bool active = (m_cfg.fallbackMode == i);
            Gfx::DrawTextStr(dc, m_surf, fbNames[i], m_fmtSeg, x, s1Y, seg1W, s1H,
                             Theme::WithAlpha(active ? Theme::TextPri : Theme::TextSec, a1));
        }

        // Card 2: Long-Press Duration (0.4s / 0.6s / 0.8s / 1.0s)
        const float c2Y = c1Y + c1H + S(14.0f);
        const float c2H = S(98.0f);
        Gfx::DrawGlassCard(dc, m_surf, ox, c2Y, bodyW, c2H, S(18.0f), Theme::WithAlpha(Theme::CardBorder, a1), S(1.0f));
        Gfx::DrawTextStr(dc, m_surf, L"长按录屏时长", m_fmtSection,
                         ox + S(16.0f), c2Y + S(12.0f), bodyW - S(32.0f), S(24.0f), Theme::WithAlpha(Theme::TextSec, a1));

        const float s2X = ox + S(14.0f);
        const float s2Y = c2Y + S(44.0f);
        const float s2W = bodyW - S(28.0f);
        const float s2H = S(38.0f);
        Gfx::FillRR(dc, m_surf, s2X, s2Y, s2W, s2H, S(11.0f), Theme::Rgba(0, 0, 0, 0.30f * a1));

        const float seg2W = (s2W - S(6.0f)) / 4.0f;
        const float g2X   = s2X + S(3.0f) + m_lpSegSpring.value * seg2W;
        Gfx::FillVertGradRR(dc, g2X, s2Y + S(3.0f), seg2W, s2H - S(6.0f), S(8.5f),
                            Theme::Rgba(255, 255, 255, 0.16f * a1), Theme::Rgba(255, 255, 255, 0.09f * a1));
        Gfx::DrawRR(dc, m_surf, g2X, s2Y + S(3.0f), seg2W, s2H - S(6.0f), S(8.5f),
                    Theme::Rgba(255, 255, 255, 0.18f * a1), S(0.9f));

        const wchar_t* lpNames[4] = { L"0.4s", L"0.6s", L"0.8s", L"1.0s" };
        const HitId    lpIds[4]   = { HitId::SegLp400, HitId::SegLp600, HitId::SegLp800, HitId::SegLp1000 };
        const int curLp = LongPressMsToIdx(m_cfg.longPressMs);
        for (int i = 0; i < 4; ++i) {
            const float x = s2X + S(3.0f) + i * seg2W;
            if (interact1) addHit(lpIds[i], x, s2Y, seg2W, s2H);
            Gfx::DrawTextStr(dc, m_surf, lpNames[i], m_fmtSeg, x, s2Y, seg2W, s2H,
                             Theme::WithAlpha(curLp == i ? Theme::TextPri : Theme::TextSec, a1));
        }

        // Card 3: 1-Click Live Preview of Xbox Floating HUD
        const float c3Y = c2Y + c2H + S(14.0f);
        const float c3H = S(54.0f);
        if (interact1) addHit(HitId::BtnPreviewOverlay, ox, c3Y, bodyW, c3H);
        const bool pvHov = (m_hoverId == HitId::BtnPreviewOverlay);
        Gfx::DrawGlassCard(dc, m_surf, ox, c3Y, bodyW, c3H, S(16.0f),
                           Theme::WithAlpha(pvHov ? Theme::Emerald : Theme::CardBorder, (pvHov ? 0.45f : 1.0f) * a1), S(1.0f));
        const float pSz = S(30.0f);
        const float pX  = ox + S(14.0f);
        const float pY  = c3Y + (c3H - pSz) * 0.5f;
        Gfx::FillRR(dc, m_surf, pX, pY, pSz, pSz, S(9.0f), Theme::WithAlpha(Theme::Emerald, 0.18f * a1));
        Gfx::Icons::Gamepad(dc, m_surf, pX + pSz * 0.5f, pY + pSz * 0.5f, S(17.0f), Theme::WithAlpha(Theme::Emerald, a1));
        Gfx::DrawTextStr(dc, m_surf, L"预览 Xbox 浮层", m_fmtHeroTitle,
                         ox + S(56.0f), c3Y, bodyW - S(96.0f), c3H, Theme::WithAlpha(Theme::TextPri, a1));
        Gfx::Icons::ChevronRight(dc, m_surf, ox + bodyW - S(22.0f), c3Y + c3H * 0.5f, S(13.0f),
                                 Theme::WithAlpha(pvHov ? Theme::Emerald : Theme::TextMuted, a1));
    }

    dc->PopAxisAlignedClip();

    // ------------------------------------------------------------------------
    // Bottom Action Bar (y = ph - 64)
    // ------------------------------------------------------------------------
    const float btnY  = py + ph - S(62.0f);
    const float btnH  = S(42.0f);
    const float bGap  = S(10.0f);
    const float leftW = (bodyW - bGap) * 0.42f;
    const float rgtW  = (bodyW - bGap) - leftW;
    const float rgtX  = bodyX + leftW + bGap;

    addHit(HitId::BtnExit,     bodyX, btnY, leftW, btnH);
    addHit(HitId::BtnHideTray, rgtX,  btnY, rgtW,  btnH);

    // Left button: 退出程序 (Main) / 返回 (Advanced)
    {
        const float dip = m_btnPress[0].value * S(1.6f);
        const bool hov  = (m_hoverId == HitId::BtnExit);
        const bool isDanger = !m_advancedPage;
        const D2D1_COLOR_F bg = (hov && isDanger)
            ? Theme::WithAlpha(Theme::Crimson, 0.18f * alpha)
            : Theme::Rgba(255, 255, 255, (hov ? 0.11f : 0.055f) * alpha);
        const D2D1_COLOR_F bd = (hov && isDanger)
            ? Theme::WithAlpha(Theme::Crimson, 0.46f * alpha)
            : Theme::Rgba(255, 255, 255, 0.10f * alpha);
        Gfx::FillRR(dc, m_surf, bodyX + dip * 0.5f, btnY + dip * 0.5f, leftW - dip, btnH - dip, S(13.0f), bg);
        Gfx::DrawRR(dc, m_surf, bodyX + dip * 0.5f, btnY + dip * 0.5f, leftW - dip, btnH - dip, S(13.0f), bd, S(1.0f));
        Gfx::DrawTextStr(dc, m_surf, m_advancedPage ? L"返回" : L"退出程序", m_fmtBtn,
                         bodyX, btnY, leftW, btnH,
                         Theme::WithAlpha((hov && isDanger) ? Theme::Crimson : Theme::TextPri, alpha));
    }

    // Right primary button: Signature Apple Emerald Pill (隐藏到托盘)
    {
        const float dip = m_btnPress[1].value * S(1.6f);
        const bool hov  = (m_hoverId == HitId::BtnHideTray);
        const float bx  = rgtX + dip * 0.5f;
        const float by  = btnY + dip * 0.5f;
        const float bw  = rgtW - dip;
        const float bh  = btnH - dip;
        Gfx::FillVertGradRR(dc, bx, by, bw, bh, S(13.0f),
                            Theme::WithAlpha(hov ? Theme::Emerald : Theme::EmeraldTop, alpha),
                            Theme::WithAlpha(Theme::EmeraldDeep, alpha));
        dc->DrawLine(D2D1::Point2F(bx + S(12.0f), by + S(1.0f)),
                     D2D1::Point2F(bx + bw - S(12.0f), by + S(1.0f)),
                     m_surf.Brush(Theme::Rgba(255, 255, 255, 0.30f * alpha)), S(0.9f));
        Gfx::DrawTextStr(dc, m_surf, L"隐藏到托盘", m_fmtBtn, bx, by, bw, bh,
                         Theme::Rgba(255, 255, 255, alpha));
    }

    m_surf.EndDraw();
}

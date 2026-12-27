#include "ui_window.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace {

constexpr wchar_t UI_WND_CLASS[] = L"XboxShareCap_CyberdeckSettings2077";
constexpr float   UI_PAD         = 30.0f;
constexpr float   UI_PANEL_W     = 446.0f;
constexpr float   UI_PANEL_H     = 546.0f;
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

bool SettingsWindow::Create(HINSTANCE hInst, HWND ownerOrParent, HICON appIcon,
                            const AppConfig& cfg, UiCallbacks callbacks) {
    m_hInst   = hInst;
    m_hostWnd = ownerOrParent;
    m_cfg     = cfg;
    m_cb      = std::move(callbacks);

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
    SafeReleaseFmt(m_fmtMicro);
    SafeReleaseFmt(m_fmtMicroLeft);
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
    m_fmtBrand     = eng.CreateTextFormat(L"Bahnschrift",        S(17.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtMicro     = eng.CreateTextFormat(L"Consolas",           S(10.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtMicroLeft = eng.CreateTextFormat(L"Consolas",           S(10.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtNavTitle  = eng.CreateTextFormat(L"Microsoft YaHei UI", S(15.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtHeroTitle = eng.CreateTextFormat(L"Microsoft YaHei UI", S(16.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtBadge     = eng.CreateTextFormat(L"Bahnschrift",        S(12.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtRow       = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtSection   = eng.CreateTextFormat(L"Microsoft YaHei UI", S(13.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtSeg       = eng.CreateTextFormat(L"Microsoft YaHei UI", S(13.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtBtn       = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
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

void SettingsWindow::TriggerCyberPulse(float cx, float cy, const D2D1_COLOR_F& col, bool scanSweep) {
    m_fxX   = cx;
    m_fxY   = cy;
    m_fxCol = col;
    m_fxSpring.Snap(0.0f);
    m_fxSpring.target = 1.0f;
    if (scanSweep) {
        m_scanSpring.Snap(0.0f);
        m_scanSpring.target = 1.0f;
    }
    SetAnimating(true);
}

void SettingsWindow::SyncSpringTargets(bool instant) {
    const float tVals[4] = {
        m_cfg.enableLongPressRec ? 1.0f : 0.0f,
        m_cfg.autoStart          ? 1.0f : 0.0f,
        m_cfg.showNotifications  ? 1.0f : 0.0f,
        m_cfg.enableHaptics      ? 1.0f : 0.0f,
    };
    const float pageT  = m_advancedPage ? 1.0f : 0.0f;
    const float fbSegT = static_cast<float>(std::max(0, std::min(2, m_cfg.fallbackMode)));
    const float lpSegT = static_cast<float>(LongPressMsToIdx(m_cfg.longPressMs));

    if (instant) {
        for (int i = 0; i < 4; ++i) m_toggleSpring[i].Snap(tVals[i]);
        m_pageSpring.Snap(pageT);
        m_fbSegSpring.Snap(fbSegT);
        m_lpSegSpring.Snap(lpSegT);
        m_btnPress[0].Snap(0.0f);
        m_btnPress[1].Snap(0.0f);
    } else {
        for (int i = 0; i < 4; ++i) m_toggleSpring[i].target = tVals[i];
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
        m_scanSpring.Snap(0.0f);
        m_scanSpring.target = 1.0f;
        m_fxSpring.Snap(1.0f);
    }
    m_openSpring.target = 1.0f;
    SyncSpringTargets(wasHidden);

    Render();
    ShowWindow(m_hwnd, IsIconic(m_hwnd) ? SW_RESTORE : SW_SHOWNORMAL);
    ForceForegroundWindow(m_hwnd);
    if (m_hostWnd) {
        PostMessageW(m_hostWnd, WM_APP_UI_ACTIVATE, WA_ACTIVE, 0);
    }
    SetAnimating(true);
}

void SettingsWindow::HideToTray() {
    if (!m_hwnd || !m_visible || m_closing) return;
    m_closing           = true;
    m_closeStartMs      = GetTickCount64();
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
    if (m_cb.onClosed) m_cb.onClosed();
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
            m_openSpring.Snap(0.0f);
            Render();
            const bool padHeld = (m_cb.areGamepadButtonsDown && m_cb.areGamepadButtonsDown());
            if (padHeld && (GetTickCount64() - m_closeStartMs < 420)) {
                return;
            }
            FinishHide();
            return;
        }
    } else {
        moving |= m_openSpring.Step(dt, 0.27f, 0.80f);
    }

    moving |= m_pageSpring.Step(dt, 0.28f, 0.84f);
    moving |= m_fbSegSpring.Step(dt, 0.20f, 0.80f);
    moving |= m_lpSegSpring.Step(dt, 0.20f, 0.80f);
    for (int i = 0; i < 4; ++i) {
        moving |= m_toggleSpring[i].Step(dt, 0.21f, 0.78f);
    }
    moving |= m_btnPress[0].Step(dt, 0.14f, 0.85f);
    moving |= m_btnPress[1].Step(dt, 0.14f, 0.85f);
    moving |= m_scanSpring.Step(dt, 0.44f, 0.96f);
    moving |= m_fxSpring.Step(dt, 0.34f, 0.94f);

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

void SettingsWindow::OnClick(HitId id, int clickX, int clickY) {
    bool cfgChanged = false;
    D2D1_COLOR_F pulseCol = Theme::CyberCyan;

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
                TriggerCyberPulse(static_cast<float>(clickX), static_cast<float>(clickY), Theme::CyberCyan, true);
                return;
            }
            if (m_cb.onExitApp) m_cb.onExitApp();
            return;
        case HitId::BtnNavBack:
            m_advancedPage = false;
            SyncSpringTargets(false);
            TriggerCyberPulse(static_cast<float>(clickX), static_cast<float>(clickY), Theme::CyberCyan, true);
            return;
        case HitId::RowOpenAdvanced:
            m_advancedPage = true;
            SyncSpringTargets(false);
            TriggerCyberPulse(static_cast<float>(clickX), static_cast<float>(clickY), Theme::CyberYellow, true);
            return;
        case HitId::RowToggleRec:
            m_cfg.enableLongPressRec = !m_cfg.enableLongPressRec;
            pulseCol = m_cfg.enableLongPressRec ? Theme::CyberCyan : Theme::CyberRed;
            cfgChanged = true;
            break;
        case HitId::RowToggleAutoStart:
            m_cfg.autoStart = !m_cfg.autoStart;
            pulseCol = m_cfg.autoStart ? Theme::CyberCyan : Theme::CyberRed;
            cfgChanged = true;
            break;
        case HitId::RowToggleNotify:
            m_cfg.showNotifications = !m_cfg.showNotifications;
            pulseCol = m_cfg.showNotifications ? Theme::CyberYellow : Theme::CyberRed;
            cfgChanged = true;
            break;
        case HitId::RowToggleHaptics:
            m_cfg.enableHaptics = !m_cfg.enableHaptics;
            pulseCol = m_cfg.enableHaptics ? Theme::CyberCyan : Theme::CyberRed;
            cfgChanged = true;
            break;
        case HitId::SegFbNone:
            if (m_cfg.fallbackMode != FALLBACK_NONE)      { m_cfg.fallbackMode = FALLBACK_NONE;      pulseCol = Theme::CyberYellow; cfgChanged = true; }
            break;
        case HitId::SegFbViewMenu:
            if (m_cfg.fallbackMode != FALLBACK_VIEW_MENU) { m_cfg.fallbackMode = FALLBACK_VIEW_MENU; pulseCol = Theme::CyberYellow; cfgChanged = true; }
            break;
        case HitId::SegFbGuide:
            if (m_cfg.fallbackMode != FALLBACK_GUIDE)     { m_cfg.fallbackMode = FALLBACK_GUIDE;     pulseCol = Theme::CyberYellow; cfgChanged = true; }
            break;
        case HitId::SegLp400:
        case HitId::SegLp600:
        case HitId::SegLp800:
        case HitId::SegLp1000: {
            int ms = IdxToLongPressMs(static_cast<int>(id) - static_cast<int>(HitId::SegLp400));
            if (m_cfg.longPressMs != ms) { m_cfg.longPressMs = ms; pulseCol = Theme::CyberYellow; cfgChanged = true; }
            break;
        }
        case HitId::BtnPreviewOverlay:
            TriggerCyberPulse(static_cast<float>(clickX), static_cast<float>(clickY), Theme::CyberYellow, true);
            if (m_cb.onPreviewOverlay) m_cb.onPreviewOverlay();
            return;
        default:
            return;
    }

    if (cfgChanged) {
        SyncSpringTargets(false);
        TriggerCyberPulse(static_cast<float>(clickX), static_cast<float>(clickY), pulseCol, false);
        if (m_cb.onConfigChanged) m_cb.onConfigChanged(m_cfg);
    }
}

void SettingsWindow::EmitHaptic(HapticCue cue) {
    if (m_cb.onHaptic) m_cb.onHaptic(cue);
}

void SettingsWindow::TriggerHitPulse(HitId id, const D2D1_COLOR_F& col, bool scanSweep) {
    for (const auto& h : m_hits) {
        if (h.id == id) {
            TriggerCyberPulse((h.rc.left + h.rc.right) * 0.5f, (h.rc.top + h.rc.bottom) * 0.5f, col, scanSweep);
            return;
        }
    }
    TriggerCyberPulse(S(UI_LOGICAL_W * 0.5f), S(UI_LOGICAL_H * 0.5f), col, scanSweep);
}

SettingsWindow::HitId SettingsWindow::CurrentPadFocusId() const {
    if (!m_advancedPage) {
        switch (m_padRow) {
            case 0: return HitId::RowToggleRec;
            case 1: return HitId::RowToggleAutoStart;
            case 2: return HitId::RowToggleNotify;
            case 3: return HitId::RowToggleHaptics;
            case 4: return HitId::RowOpenAdvanced;
            default: return (m_padBottomCol == 0) ? HitId::BtnExit : HitId::BtnHideTray;
        }
    } else {
        switch (m_padRow) {
            case 0: {
                const HitId fbIds[3] = { HitId::SegFbNone, HitId::SegFbViewMenu, HitId::SegFbGuide };
                return fbIds[std::max(0, std::min(2, m_cfg.fallbackMode))];
            }
            case 1: {
                const HitId lpIds[4] = { HitId::SegLp400, HitId::SegLp600, HitId::SegLp800, HitId::SegLp1000 };
                return lpIds[LongPressMsToIdx(m_cfg.longPressMs)];
            }
            case 2: return HitId::BtnPreviewOverlay;
            default: return (m_padBottomCol == 0) ? HitId::BtnExit : HitId::BtnHideTray;
        }
    }
}

void SettingsWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible || m_closing) return;

    auto centerOf = [&](HitId id, int& outX, int& outY) {
        for (const auto& h : m_hits) {
            if (h.id == id) {
                outX = (h.rc.left + h.rc.right) / 2;
                outY = (h.rc.top + h.rc.bottom) / 2;
                return;
            }
        }
        outX = Si(UI_LOGICAL_W * 0.5f);
        outY = Si(UI_LOGICAL_H * 0.5f);
    };

    const int rowCount = m_advancedPage ? 4 : 6;
    m_padRow = std::max(0, std::min(rowCount - 1, m_padRow));

    if (key == OVNAV_UP) {
        m_padRow  = (m_padRow - 1 + rowCount) % rowCount;
        m_hoverId = CurrentPadFocusId();
        EmitHaptic(HapticCue::Tick);
        TriggerHitPulse(m_hoverId, Theme::CyberCyan, false);
        return;
    }
    if (key == OVNAV_DOWN) {
        m_padRow  = (m_padRow + 1) % rowCount;
        m_hoverId = CurrentPadFocusId();
        EmitHaptic(HapticCue::Tick);
        TriggerHitPulse(m_hoverId, Theme::CyberCyan, false);
        return;
    }
    if (key == OVNAV_RB && !m_advancedPage) {
        m_advancedPage = true;
        m_padRow       = 0;
        SyncSpringTargets(false);
        m_hoverId = CurrentPadFocusId();
        EmitHaptic(HapticCue::Tick);
        TriggerCyberPulse(S(UI_LOGICAL_W * 0.5f), S(UI_LOGICAL_H * 0.5f), Theme::CyberYellow, true);
        return;
    }
    if (key == OVNAV_LB && m_advancedPage) {
        m_advancedPage = false;
        m_padRow       = 4;
        SyncSpringTargets(false);
        m_hoverId = CurrentPadFocusId();
        EmitHaptic(HapticCue::Tick);
        TriggerCyberPulse(S(UI_LOGICAL_W * 0.5f), S(UI_LOGICAL_H * 0.5f), Theme::CyberCyan, true);
        return;
    }
    if (key == OVNAV_B) {
        EmitHaptic(HapticCue::Tick);
        if (m_advancedPage) {
            m_advancedPage = false;
            m_padRow       = 4;
            SyncSpringTargets(false);
            m_hoverId = CurrentPadFocusId();
            TriggerCyberPulse(S(UI_LOGICAL_W * 0.5f), S(UI_LOGICAL_H * 0.5f), Theme::CyberCyan, true);
        } else if (m_cb.onMinimizeToTray) {
            m_cb.onMinimizeToTray();
        } else {
            HideToTray();
        }
        return;
    }

    if (key == OVNAV_LEFT || key == OVNAV_RIGHT) {
        const int dir = (key == OVNAV_RIGHT) ? 1 : -1;
        if (m_padRow == rowCount - 1) {
            m_padBottomCol = 1 - m_padBottomCol;
            m_hoverId      = CurrentPadFocusId();
            EmitHaptic(HapticCue::Tick);
            TriggerHitPulse(m_hoverId, m_padBottomCol == 1 ? Theme::CyberYellow : Theme::CyberRed, false);
            return;
        }
        if (m_advancedPage && m_padRow == 0) {
            const int next = (std::max(0, std::min(2, m_cfg.fallbackMode)) + dir + 3) % 3;
            const HitId fbIds[3] = { HitId::SegFbNone, HitId::SegFbViewMenu, HitId::SegFbGuide };
            int cx = 0, cy = 0;
            centerOf(fbIds[next], cx, cy);
            EmitHaptic(HapticCue::Tick);
            OnClick(fbIds[next], cx, cy);
            m_hoverId = CurrentPadFocusId();
            return;
        }
        if (m_advancedPage && m_padRow == 1) {
            const int next = (LongPressMsToIdx(m_cfg.longPressMs) + dir + 4) % 4;
            const HitId lpIds[4] = { HitId::SegLp400, HitId::SegLp600, HitId::SegLp800, HitId::SegLp1000 };
            int cx = 0, cy = 0;
            centerOf(lpIds[next], cx, cy);
            EmitHaptic(HapticCue::Tick);
            OnClick(lpIds[next], cx, cy);
            m_hoverId = CurrentPadFocusId();
            return;
        }
        if (!m_advancedPage && m_padRow == 4 && dir > 0) {
            int cx = 0, cy = 0;
            centerOf(HitId::RowOpenAdvanced, cx, cy);
            EmitHaptic(HapticCue::Tick);
            OnClick(HitId::RowOpenAdvanced, cx, cy);
            m_padRow  = 0;
            m_hoverId = CurrentPadFocusId();
            return;
        }
        return;
    }

    if (key == OVNAV_A) {
        if (m_advancedPage && m_padRow == 0) {
            const int next = (std::max(0, std::min(2, m_cfg.fallbackMode)) + 1) % 3;
            const HitId fbIds[3] = { HitId::SegFbNone, HitId::SegFbViewMenu, HitId::SegFbGuide };
            int cx = 0, cy = 0;
            centerOf(fbIds[next], cx, cy);
            EmitHaptic(HapticCue::Tick);
            OnClick(fbIds[next], cx, cy);
            m_hoverId = CurrentPadFocusId();
            return;
        }
        if (m_advancedPage && m_padRow == 1) {
            const int next = (LongPressMsToIdx(m_cfg.longPressMs) + 1) % 4;
            const HitId lpIds[4] = { HitId::SegLp400, HitId::SegLp600, HitId::SegLp800, HitId::SegLp1000 };
            int cx = 0, cy = 0;
            centerOf(lpIds[next], cx, cy);
            EmitHaptic(HapticCue::Tick);
            OnClick(lpIds[next], cx, cy);
            m_hoverId = CurrentPadFocusId();
            return;
        }
        HitId id = CurrentPadFocusId();
        m_hoverId = id;
        int cx = 0, cy = 0;
        centerOf(id, cx, cy);
        EmitHaptic(HapticCue::Confirm);
        const bool enteringAdv = (!m_advancedPage && id == HitId::RowOpenAdvanced);
        const bool leavingAdv  = (m_advancedPage && id == HitId::BtnExit);
        OnClick(id, cx, cy);
        if (enteringAdv) {
            m_padRow  = 0;
            m_hoverId = CurrentPadFocusId();
        } else if (leavingAdv) {
            m_padRow  = 4;
            m_hoverId = CurrentPadFocusId();
        }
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

        case WM_INPUT:
            if (m_hostWnd) {
                SendMessageW(m_hostWnd, msg, wParam, lParam);
            }
            return DefWindowProcW(m_hwnd, msg, wParam, lParam);

        case WM_INPUT_DEVICE_CHANGE:
            if (m_hostWnd) {
                return SendMessageW(m_hostWnd, msg, wParam, lParam);
            }
            break;

        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE && m_visible) {
                Render();
            }
            if (m_hostWnd) {
                PostMessageW(m_hostWnd, WM_APP_UI_ACTIVATE, LOWORD(wParam), 0);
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
            const int mx  = GET_X_LPARAM(lParam);
            const int my  = GET_Y_LPARAM(lParam);
            HitId hit     = HitTest(mx, my);
            HitId wasDown = m_downId;
            m_downId      = HitId::None;
            m_btnPress[0].target = 0.0f;
            m_btnPress[1].target = 0.0f;
            SetAnimating(true);
            if (hit != HitId::None && hit == wasDown) {
                OnClick(hit, mx, my);
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (m_cb.isGamepadActiveRecently && m_cb.isGamepadActiveRecently()) {
                return 0;
            }
            switch (wParam) {
                case VK_UP:     HandleNav(OVNAV_UP);    return 0;
                case VK_DOWN:   HandleNav(OVNAV_DOWN);  return 0;
                case VK_LEFT:   HandleNav(OVNAV_LEFT);  return 0;
                case VK_RIGHT:  HandleNav(OVNAV_RIGHT); return 0;
                case VK_RETURN:
                case VK_SPACE:  HandleNav(OVNAV_A);     return 0;
                case VK_ESCAPE: HandleNav(OVNAV_B);     return 0;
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

    const float px  = S(UI_PAD);
    const float py  = S(UI_PAD);
    const float pw  = S(UI_PANEL_W);
    const float ph  = S(UI_PANEL_H);
    const float cut = S(26.0f);

    Gfx::DrawCyberPanel(dc, m_surf, px, py, pw, ph, cut, m_scale, alpha,
                        Theme::CyberRed, Theme::CyberCyan,
                        L"CYBERDECK // OS.6", m_fmtMicro, false, m_scanSpring.value);

    auto addHit = [&](HitId id, float x, float y, float w, float h) {
        m_hits.push_back({ id, { static_cast<LONG>(x), static_cast<LONG>(y),
                                 static_cast<LONG>(x + w), static_cast<LONG>(y + h) } });
    };

    const float pageP = std::max(0.0f, std::min(1.0f, m_pageSpring.value));

    // ------------------------------------------------------------------------
    // Header
    // ------------------------------------------------------------------------
    const float hdrY = py + S(16.0f);
    const float hdrH = S(36.0f);
    m_headerDragRect = {
        static_cast<LONG>(px), static_cast<LONG>(py),
        static_cast<LONG>(px + pw), static_cast<LONG>(py + S(60.0f))
    };

    if (pageP < 0.96f) {
        const float a0 = (1.0f - pageP) * alpha;
        if (auto* ico = m_surf.GetAppIcon(m_hInst, Si(24.0f))) {
            const float ix = px + S(22.0f);
            const float iy = hdrY + (hdrH - S(24.0f)) * 0.5f;
            dc->DrawBitmap(ico, D2D1::RectF(ix, iy, ix + S(24.0f), iy + S(24.0f)), a0);
        }
        Gfx::DrawTextStr(dc, m_surf, L"XBOXSHARECAP", m_fmtBrand,
                         px + S(54.0f), hdrY, S(200.0f), hdrH, Theme::WithAlpha(Theme::TextPri, a0));
    }

    if (pageP > 0.04f) {
        const float a1 = pageP * alpha;
        const float bx = px + S(18.0f);
        const float by = hdrY + S(3.0f);
        const float bw = S(72.0f);
        const float bh = S(30.0f);
        if (m_advancedPage) addHit(HitId::BtnNavBack, bx, by, bw, bh);
        const bool bkHov = (m_hoverId == HitId::BtnNavBack);
        if (bkHov) {
            Gfx::FillChamfer(dc, m_surf, bx, by, bw, bh, S(6), 0, S(6), 0, Theme::WithAlpha(Theme::CyberCyan, 0.20f * a1));
        }
        Gfx::Icons::ChevronLeft(dc, m_surf, bx + S(14.0f), by + bh * 0.5f, S(13.0f), Theme::WithAlpha(Theme::CyberCyan, a1));
        Gfx::DrawTextStr(dc, m_surf, L"返回", m_fmtBtn, bx + S(20.0f), by, S(46.0f), bh, Theme::WithAlpha(Theme::CyberCyan, a1));
        Gfx::DrawTextStr(dc, m_surf, L"高级设置", m_fmtNavTitle,
                         px + S(108.0f), hdrY, pw - S(216.0f), hdrH, Theme::WithAlpha(Theme::CyberYellow, a1));
    }

    // Chamfered Window Controls (Minimize / Close-to-Tray)
    const float ctlSz = S(28.0f);
    const float clX   = px + pw - S(24.0f) - ctlSz;
    const float mnX   = clX - S(8.0f) - ctlSz;
    const float ctlY  = hdrY + (hdrH - ctlSz) * 0.5f;

    addHit(HitId::BtnMinimize, mnX, ctlY, ctlSz, ctlSz);
    addHit(HitId::BtnClose,    clX, ctlY, ctlSz, ctlSz);

    const bool mnHov = (m_hoverId == HitId::BtnMinimize);
    Gfx::FillChamfer(dc, m_surf, mnX, ctlY, ctlSz, ctlSz, S(5), 0, S(5), 0,
                     mnHov ? Theme::WithAlpha(Theme::CyberCyan, 0.28f * alpha) : Theme::WithAlpha(Theme::SlotFill, alpha));
    Gfx::DrawChamfer(dc, m_surf, mnX, ctlY, ctlSz, ctlSz, S(5), 0, S(5), 0,
                     Theme::WithAlpha(Theme::CyberCyan, (mnHov ? 0.95f : 0.40f) * alpha), S(1.0f));
    Gfx::Icons::MinimizeDash(dc, m_surf, mnX + ctlSz * 0.5f, ctlY + ctlSz * 0.5f, S(12.0f),
                             Theme::WithAlpha(mnHov ? Theme::CyberCyan : Theme::TextSec, alpha));

    const bool clHov = (m_hoverId == HitId::BtnClose);
    Gfx::FillChamfer(dc, m_surf, clX, ctlY, ctlSz, ctlSz, S(5), 0, S(5), 0,
                     clHov ? Theme::WithAlpha(Theme::CyberRed, 0.85f * alpha) : Theme::WithAlpha(Theme::SlotFill, alpha));
    Gfx::DrawChamfer(dc, m_surf, clX, ctlY, ctlSz, ctlSz, S(5), 0, S(5), 0,
                     Theme::WithAlpha(Theme::CyberRed, (clHov ? 1.0f : 0.45f) * alpha), S(1.0f));
    Gfx::Icons::CloseX(dc, m_surf, clX + ctlSz * 0.5f, ctlY + ctlSz * 0.5f, S(11.5f),
                       Theme::WithAlpha(clHov ? Theme::TextPri : Theme::CyberRed, alpha));

    const float divY = py + S(60.0f);
    dc->DrawLine(D2D1::Point2F(px + S(22.0f), divY), D2D1::Point2F(px + pw - S(22.0f), divY),
                 m_surf.Brush(Theme::WithAlpha(Theme::Divider, alpha)), S(1.0f));
    dc->FillRectangle(D2D1::RectF(px + S(22.0f), divY - S(1.0f), px + S(124.0f), divY + S(1.5f)),
                      m_surf.Brush(Theme::WithAlpha(Theme::CyberCyan, alpha)));

    // ------------------------------------------------------------------------
    // Body Viewport — Clipped for Smooth 144Hz NavigationStack Horizontal Slide
    // ------------------------------------------------------------------------
    const float bodyX = px + S(22.0f);
    const float bodyY = py + S(74.0f);
    const float bodyW = pw - S(44.0f);
    const float bodyH = ph - S(156.0f);

    dc->PushAxisAlignedClip(D2D1::RectF(px + S(4.0f), bodyY - S(4.0f), px + pw - S(4.0f), bodyY + bodyH + S(4.0f)),
                            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // ==================== PAGE 0: MAIN CYBERDECK ====================
    if (pageP < 0.99f) {
        const float ox        = bodyX - pageP * bodyW * 0.30f;
        const float a0        = (1.0f - pageP * 0.85f) * alpha;
        const bool  interact0 = (!m_advancedPage && pageP < 0.25f);

        // 1. Hero NEURAL LINK Controller Card
        const float heroY = bodyY;
        const float heroH = S(78.0f);
        const float hCut  = S(14.0f);
        const D2D1_COLOR_F linkCol = m_status.connected ? Theme::CyberCyan : Theme::CyberRed;

        Gfx::DrawCyberCard(dc, m_surf, ox, heroY, bodyW, heroH, hCut,
                           Theme::WithAlpha(m_status.connected ? Theme::CardCyanTint : Theme::CardRedTint, a0),
                           Theme::WithAlpha(linkCol, (m_status.connected ? 0.85f : 0.45f) * a0), S(1.2f));
        dc->FillRectangle(D2D1::RectF(ox, heroY, ox + S(4.0f), heroY + heroH - hCut),
                          m_surf.Brush(Theme::WithAlpha(linkCol, a0)));

        const float iwSz = S(42.0f);
        const float iwX  = ox + S(16.0f);
        const float iwY  = heroY + (heroH - iwSz) * 0.5f;
        Gfx::FillChamfer(dc, m_surf, iwX, iwY, iwSz, iwSz, S(7), 0, S(7), 0, Theme::WithAlpha(linkCol, 0.16f * a0));
        Gfx::DrawChamfer(dc, m_surf, iwX, iwY, iwSz, iwSz, S(7), 0, S(7), 0, Theme::WithAlpha(linkCol, 0.55f * a0), S(1.0f));
        Gfx::Icons::Gamepad(dc, m_surf, iwX + iwSz * 0.5f, iwY + iwSz * 0.5f, S(24.0f), Theme::WithAlpha(linkCol, a0));

        Gfx::DrawTextStr(dc, m_surf, m_status.connected ? L"NEURAL LINK // ONLINE" : L"NEURAL LINK // STANDBY",
                         m_fmtMicroLeft, iwX + iwSz + S(14.0f), heroY + S(15.0f), bodyW - S(160.0f), S(16.0f),
                         Theme::WithAlpha(linkCol, a0));
        Gfx::DrawTextStr(dc, m_surf, m_status.connected ? L"Xbox 手柄已连接" : L"等待手柄连接",
                         m_fmtHeroTitle, iwX + iwSz + S(14.0f), heroY + S(33.0f), bodyW - S(160.0f), S(28.0f),
                         Theme::WithAlpha(Theme::TextPri, a0));

        const std::wstring badgeTxt = !m_status.connected ? L"OFF"
                                    : (m_status.viaBluetooth ? L"BT"
                                       : (m_status.viaUsbOrAdapter ? L"USB" : L"ON"));
        const float bgW = S(62.0f);
        const float bgH = S(28.0f);
        const float bgX = ox + bodyW - bgW - S(16.0f);
        const float bgY = heroY + (heroH - bgH) * 0.5f;
        Gfx::FillChamfer(dc, m_surf, bgX, bgY, bgW, bgH, S(6), 0, S(6), 0, Theme::WithAlpha(linkCol, 0.18f * a0));
        Gfx::DrawChamfer(dc, m_surf, bgX, bgY, bgW, bgH, S(6), 0, S(6), 0, Theme::WithAlpha(linkCol, 0.78f * a0), S(1.0f));
        Gfx::DrawTextStr(dc, m_surf, badgeTxt, m_fmtBadge, bgX, bgY, bgW, bgH, Theme::WithAlpha(linkCol, a0));

        // 2. 4 Chamfered Armor Switch Rows
        struct SwitchRow {
            HitId          id;
            const wchar_t* label;
            D2D1_COLOR_F   accent;
        };
        const SwitchRow rows[4] = {
            { HitId::RowToggleRec,       L"长按分享键录屏", Theme::CyberRed    },
            { HitId::RowToggleAutoStart, L"开机自动启动",   Theme::CyberCyan   },
            { HitId::RowToggleNotify,    L"灵动岛提示",     Theme::CyberYellow },
            { HitId::RowToggleHaptics,   L"手柄触觉反馈",   Theme::CyberCyan   },
        };

        const float listY = heroY + heroH + S(14.0f);
        const float rowH  = S(52.0f);
        const float rGap  = S(7.0f);

        for (int i = 0; i < 4; ++i) {
            const float ry = listY + i * (rowH + rGap);
            if (interact0) addHit(rows[i].id, ox, ry, bodyW, rowH);
            const bool hov = (m_hoverId == rows[i].id);

            Gfx::DrawCyberCard(dc, m_surf, ox, ry, bodyW, rowH, S(10.0f),
                               Theme::WithAlpha(hov ? Theme::SlotHover : Theme::SlotFill, a0),
                               Theme::WithAlpha(hov ? Theme::CyberCyan : Theme::CyberRed, (hov ? 0.80f : 0.34f) * a0),
                               S(1.0f));

            dc->FillRectangle(D2D1::RectF(ox + S(12.0f), ry + S(14.0f), ox + S(16.0f), ry + rowH - S(14.0f)),
                              m_surf.Brush(Theme::WithAlpha(rows[i].accent, a0)));

            const float icX = ox + S(34.0f);
            const float icY = ry + rowH * 0.5f;
            const float icS = S(17.5f);
            const D2D1_COLOR_F icCol = Theme::WithAlpha(rows[i].accent, 0.92f * a0);
            switch (i) {
                case 0: Gfx::Icons::Record     (dc, m_surf, icX, icY, icS, icCol); break;
                case 1: Gfx::Icons::Bolt       (dc, m_surf, icX, icY, icS, icCol); break;
                case 2: Gfx::Icons::Bell       (dc, m_surf, icX, icY, icS, icCol); break;
                case 3: Gfx::Icons::HapticWaves(dc, m_surf, icX, icY, icS, icCol); break;
            }

            Gfx::DrawTextStr(dc, m_surf, rows[i].label, m_fmtRow,
                             ox + S(54.0f), ry, bodyW - S(132.0f), rowH, Theme::WithAlpha(Theme::TextPri, a0));

            const float swW = S(50.0f);
            const float swH = S(25.0f);
            const float swX = ox + bodyW - swW - S(14.0f);
            const float swY = ry + (rowH - swH) * 0.5f;
            Gfx::DrawCyberSwitch(dc, m_surf, swX, swY, swW, swH,
                                 m_toggleSpring[i].value, m_toggleSpring[i].velocity, m_downId == rows[i].id, a0);
        }

        // 3. Advanced Navigation Row Card
        const float advY = listY + 4.0f * (rowH + rGap) + S(4.0f);
        const float advH = S(50.0f);
        if (interact0) addHit(HitId::RowOpenAdvanced, ox, advY, bodyW, advH);
        const bool advHov = (m_hoverId == HitId::RowOpenAdvanced);
        Gfx::DrawCyberCard(dc, m_surf, ox, advY, bodyW, advH, S(12.0f),
                           Theme::WithAlpha(advHov ? Theme::CardCyanTint : Theme::SlotFill, a0),
                           Theme::WithAlpha(Theme::CyberCyan, (advHov ? 0.95f : 0.48f) * a0), S(1.1f));
        Gfx::Icons::Sliders(dc, m_surf, ox + S(26.0f), advY + advH * 0.5f, S(17.0f), Theme::WithAlpha(Theme::CyberCyan, a0));
        Gfx::DrawTextStr(dc, m_surf, L"高级设置与 HUD 预览", m_fmtRow,
                         ox + S(50.0f), advY, bodyW - S(90.0f), advH, Theme::WithAlpha(Theme::CyberCyan, a0));
        Gfx::Icons::ChevronRight(dc, m_surf, ox + bodyW - S(22.0f), advY + advH * 0.5f, S(14.0f),
                                 Theme::WithAlpha(Theme::CyberYellow, a0));
    }

    // ==================== PAGE 1: ADVANCED & HUD PREVIEW ====================
    if (pageP > 0.01f) {
        const float ox        = bodyX + (1.0f - pageP) * bodyW;
        const float a1        = pageP * alpha;
        const bool  interact1 = (m_advancedPage && pageP > 0.75f);

        // Card 1: Fallback Trigger
        const float c1Y  = bodyY;
        const float c1H  = S(104.0f);
        const bool  c1Hov = (m_hoverId == HitId::SegFbNone || m_hoverId == HitId::SegFbViewMenu || m_hoverId == HitId::SegFbGuide);
        Gfx::DrawCyberCard(dc, m_surf, ox, c1Y, bodyW, c1H, S(14.0f),
                           Theme::WithAlpha(c1Hov ? Theme::SlotHover : Theme::SlotFill, a1),
                           Theme::WithAlpha(c1Hov ? Theme::CyberCyan : Theme::CyberRed, (c1Hov ? 0.88f : 0.42f) * a1), S(1.1f));
        Gfx::DrawTextStr(dc, m_surf, L"分享键替代触发 // FALLBACK", m_fmtSection,
                         ox + S(16.0f), c1Y + S(14.0f), bodyW - S(32.0f), S(24.0f), Theme::WithAlpha(Theme::CyberCyan, a1));

        const float s1X   = ox + S(14.0f);
        const float s1Y   = c1Y + S(48.0f);
        const float s1W   = bodyW - S(28.0f);
        const float s1H   = S(40.0f);
        Gfx::FillChamfer(dc, m_surf, s1X, s1Y, s1W, s1H, S(8), 0, S(8), 0, Theme::WithAlpha(Theme::CardDark, a1));

        const float seg1W = (s1W - S(6.0f)) / 3.0f;
        const float g1X   = s1X + S(3.0f) + m_fbSegSpring.value * seg1W;
        Gfx::FillChamfer(dc, m_surf, g1X, s1Y + S(3.0f), seg1W, s1H - S(6.0f), S(6), 0, S(6), 0,
                         Theme::WithAlpha(Theme::CyberYellow, a1));

        const wchar_t* fbNames[3] = { L"关闭", L"双键", L"西瓜键" };
        const HitId    fbIds[3]   = { HitId::SegFbNone, HitId::SegFbViewMenu, HitId::SegFbGuide };
        for (int i = 0; i < 3; ++i) {
            const float x = s1X + S(3.0f) + i * seg1W;
            if (interact1) addHit(fbIds[i], x, s1Y, seg1W, s1H);
            const bool active = (m_cfg.fallbackMode == i);
            Gfx::DrawTextStr(dc, m_surf, fbNames[i], m_fmtSeg, x, s1Y, seg1W, s1H,
                             Theme::WithAlpha(active ? Theme::CyberInk : Theme::TextPri, a1));
        }

        // Card 2: Long-Press Duration
        const float c2Y  = c1Y + c1H + S(16.0f);
        const float c2H  = S(104.0f);
        const bool  c2Hov = (m_hoverId >= HitId::SegLp400 && m_hoverId <= HitId::SegLp1000);
        Gfx::DrawCyberCard(dc, m_surf, ox, c2Y, bodyW, c2H, S(14.0f),
                           Theme::WithAlpha(c2Hov ? Theme::SlotHover : Theme::SlotFill, a1),
                           Theme::WithAlpha(c2Hov ? Theme::CyberCyan : Theme::CyberRed, (c2Hov ? 0.88f : 0.42f) * a1), S(1.1f));
        Gfx::DrawTextStr(dc, m_surf, L"长按录屏时长 // HOLD DELAY", m_fmtSection,
                         ox + S(16.0f), c2Y + S(14.0f), bodyW - S(32.0f), S(24.0f), Theme::WithAlpha(Theme::CyberCyan, a1));

        const float s2X   = ox + S(14.0f);
        const float s2Y   = c2Y + S(48.0f);
        const float s2W   = bodyW - S(28.0f);
        const float s2H   = S(40.0f);
        Gfx::FillChamfer(dc, m_surf, s2X, s2Y, s2W, s2H, S(8), 0, S(8), 0, Theme::WithAlpha(Theme::CardDark, a1));

        const float seg2W = (s2W - S(6.0f)) / 4.0f;
        const float g2X   = s2X + S(3.0f) + m_lpSegSpring.value * seg2W;
        Gfx::FillChamfer(dc, m_surf, g2X, s2Y + S(3.0f), seg2W, s2H - S(6.0f), S(6), 0, S(6), 0,
                         Theme::WithAlpha(Theme::CyberYellow, a1));

        const wchar_t* lpNames[4] = { L"0.4s", L"0.6s", L"0.8s", L"1.0s" };
        const HitId    lpIds[4]   = { HitId::SegLp400, HitId::SegLp600, HitId::SegLp800, HitId::SegLp1000 };
        const int curLp = LongPressMsToIdx(m_cfg.longPressMs);
        for (int i = 0; i < 4; ++i) {
            const float x = s2X + S(3.0f) + i * seg2W;
            if (interact1) addHit(lpIds[i], x, s2Y, seg2W, s2H);
            Gfx::DrawTextStr(dc, m_surf, lpNames[i], m_fmtSeg, x, s2Y, seg2W, s2H,
                             Theme::WithAlpha(curLp == i ? Theme::CyberInk : Theme::TextPri, a1));
        }

        // Card 3: 1-Click Live Preview of 2077 Kiroshi Floating HUD
        const float c3Y = c2Y + c2H + S(16.0f);
        const float c3H = S(58.0f);
        if (interact1) addHit(HitId::BtnPreviewOverlay, ox, c3Y, bodyW, c3H);
        const bool pvHov = (m_hoverId == HitId::BtnPreviewOverlay);
        Gfx::DrawCyberCard(dc, m_surf, ox, c3Y, bodyW, c3H, S(14.0f),
                           Theme::WithAlpha(pvHov ? Theme::CyberCyan : Theme::CardCyanTint, (pvHov ? 0.25f : 1.0f) * a1),
                           Theme::WithAlpha(Theme::CyberCyan, 0.90f * a1), S(1.3f));
        Gfx::Icons::Gamepad(dc, m_surf, ox + S(30.0f), c3Y + c3H * 0.5f, S(22.0f), Theme::WithAlpha(Theme::CyberYellow, a1));
        Gfx::DrawTextStr(dc, m_surf, L"启动 2077 浮层预览", m_fmtHeroTitle,
                         ox + S(56.0f), c3Y, bodyW - S(96.0f), c3H, Theme::WithAlpha(Theme::TextPri, a1));
        Gfx::Icons::ChevronRight(dc, m_surf, ox + bodyW - S(22.0f), c3Y + c3H * 0.5f, S(14.0f),
                                 Theme::WithAlpha(Theme::CyberYellow, a1));
    }

    dc->PopAxisAlignedClip();

    // Kinetic "神力" Shockwave Ripple clipped inside chassis
    const float fp = m_fxSpring.value;
    if (fp > 0.01f && fp < 0.98f && m_fxX > 0.0f) {
        const float fa = (1.0f - fp) * 0.60f * alpha;
        const float rw = S(28.0f) + fp * S(150.0f);
        const float rh = S(24.0f) + fp * S(90.0f);
        const float rc = S(10.0f) + fp * S(8.0f);
        if (auto* pGeo = m_surf.GetPanelGeo(px, py, pw, ph, cut)) {
            dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pGeo), nullptr);
            Gfx::DrawChamfer(dc, m_surf, m_fxX - rw * 0.5f, m_fxY - rh * 0.5f, rw, rh, 0, rc, 0, rc,
                             Theme::WithAlpha(m_fxCol, fa), S(1.8f));
            dc->PopLayer();
        }
    }

    // ------------------------------------------------------------------------
    // Bottom Action Bar (Crimson Exit | Electric Cyber Yellow Hide-to-Tray)
    // ------------------------------------------------------------------------
    const float btnY  = py + ph - S(66.0f);
    const float btnH  = S(46.0f);
    const float bGap  = S(12.0f);
    const float leftW = (bodyW - bGap) * 0.40f;
    const float rgtW  = (bodyW - bGap) - leftW;
    const float rgtX  = bodyX + leftW + bGap;

    addHit(HitId::BtnExit,     bodyX, btnY, leftW, btnH);
    addHit(HitId::BtnHideTray, rgtX,  btnY, rgtW,  btnH);

    // Left: 退出程序 / 返回
    {
        const float dip = m_btnPress[0].value * S(2.0f);
        const bool hov  = (m_hoverId == HitId::BtnExit);
        const bool isDanger = !m_advancedPage;
        const D2D1_COLOR_F accent = isDanger ? Theme::CyberRed : Theme::CyberCyan;
        Gfx::FillChamfer(dc, m_surf, bodyX + dip * 0.5f, btnY + dip * 0.5f, leftW - dip, btnH - dip, 0, S(12), 0, S(12),
                         Theme::WithAlpha(hov ? accent : (isDanger ? Theme::CardRedTint : Theme::CardCyanTint),
                                          (hov ? 0.30f : 0.95f) * alpha));
        Gfx::DrawChamfer(dc, m_surf, bodyX + dip * 0.5f, btnY + dip * 0.5f, leftW - dip, btnH - dip, 0, S(12), 0, S(12),
                         Theme::WithAlpha(accent, (hov ? 1.0f : 0.65f) * alpha), S(1.2f));
        Gfx::DrawTextStr(dc, m_surf, m_advancedPage ? L"返回" : L"退出程序", m_fmtBtn,
                         bodyX, btnY, leftW, btnH, Theme::WithAlpha(hov ? Theme::TextPri : accent, alpha));
    }

    // Right: Signature CP2077 ELECTRIC YELLOW (#FCEE0A) Primary CTA!
    {
        const float dip = m_btnPress[1].value * S(2.0f);
        const bool hov  = (m_hoverId == HitId::BtnHideTray);
        const float bx  = rgtX + dip * 0.5f;
        const float by  = btnY + dip * 0.5f;
        const float bw  = rgtW - dip;
        const float bh  = btnH - dip;
        if (hov) {
            Gfx::FillChamfer(dc, m_surf, bx - S(3), by - S(3), bw + S(6), bh + S(6), 0, S(15), 0, S(15),
                             Theme::WithAlpha(Theme::CyberYellow, 0.25f * alpha));
        }
        Gfx::FillVertGradChamfer(dc, bx, by, bw, bh, 0, S(13), 0, S(13),
                                 Theme::WithAlpha(Theme::CyberYellow, alpha),
                                 Theme::WithAlpha(Theme::CyberYelDeep, alpha));
        dc->FillRectangle(D2D1::RectF(bx, by, bx + S(26.0f), by + S(3.0f)),
                          m_surf.Brush(Theme::WithAlpha(Theme::CyberCyan, alpha)));
        Gfx::DrawTextStr(dc, m_surf, L"隐藏到托盘", m_fmtBtn, bx, by, bw, bh, Theme::WithAlpha(Theme::CyberInk, alpha));
    }

    // v6.3.7 small version label, bottom-right corner
    {
        std::wstring ver = std::wstring(L"v") + APP_VERSION;
        Gfx::DrawTextStr(dc, m_surf, ver, m_fmtMicro,
                         px + pw - S(76.0f), py + ph - S(18.0f), S(62.0f), S(14.0f),
                         Theme::WithAlpha(Theme::TextMuted, 0.85f * alpha));
    }
    m_surf.EndDraw();
}

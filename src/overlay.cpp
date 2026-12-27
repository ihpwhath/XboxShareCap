#include "overlay.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t OVERLAY_WND_CLASS[] = L"XboxShareCap_KiroshiOverlay2077";
constexpr float   OV_PAD              = 36.0f;
constexpr float   OV_PANEL_W          = 624.0f;
constexpr float   OV_PANEL_H          = 258.0f;
constexpr float   OV_LOGICAL_W        = OV_PANEL_W + OV_PAD * 2.0f;
constexpr float   OV_LOGICAL_H        = OV_PANEL_H + OV_PAD * 2.0f;

void SafeReleaseFmt(IDWriteTextFormat*& f) {
    if (f) { f->Release(); f = nullptr; }
}

void FillSlantedCell(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float skew,
                     const D2D1_COLOR_F& col) {
    auto* fac = GpuEngine::Instance().D2DFactory();
    if (!fac) return;
    ID2D1PathGeometry* geo = nullptr;
    if (SUCCEEDED(fac->CreatePathGeometry(&geo)) && geo) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(geo->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(x + skew, y), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(x + w + skew, y));
            sink->AddLine(D2D1::Point2F(x + w, y + h));
            sink->AddLine(D2D1::Point2F(x, y + h));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            dc->FillGeometry(geo, s.Brush(col));
        }
        geo->Release();
    }
}

} // namespace

bool OverlayWindow::Create(HINSTANCE hInst, HWND hostWnd, HICON appIcon, OverlayCallbacks cb) {
    m_hInst   = hInst;
    m_hostWnd = hostWnd;
    m_cb      = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hIcon         = appIcon;
    wc.hIconSm       = appIcon;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = OVERLAY_WND_CLASS;
    RegisterClassExW(&wc);

    // WS_EX_APPWINDOW (instead of WS_EX_TOOLWINDOW) ensures Steam Big Picture Mode, Steam Input,
    // Chromium/CEF, and DirectX/SDL games recognize this HUD as a real foreground application.
    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        OVERLAY_WND_CLASS,
        L"XboxShareCap Overlay",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);
    if (m_hwnd) {
        m_surf.BindWindow(m_hwnd);
        if (appIcon) {
            SendMessageW(m_hwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(appIcon));
            SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIcon));
        }
    }
    return m_hwnd != nullptr;
}

void OverlayWindow::Destroy() {
    SetAnimating(false);
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_OVERLAY_CLOCK);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseFonts();
    m_surf.Release();
    m_visible = false;
    m_closing = false;
}

void OverlayWindow::ReleaseFonts() {
    SafeReleaseFmt(m_fmtTitle);
    SafeReleaseFmt(m_fmtClock);
    SafeReleaseFmt(m_fmtMicro);
    SafeReleaseFmt(m_fmtRecPill);
    SafeReleaseFmt(m_fmtLabel);
    SafeReleaseFmt(m_fmtVol);
    SafeReleaseFmt(m_fmtDlgTitle);
    SafeReleaseFmt(m_fmtDlgBtn);
    m_fontScale = 0.0f;
}

void OverlayWindow::EnsureFonts() {
    if (m_fmtTitle && std::fabs(m_fontScale - m_scale) < 0.005f) return;
    ReleaseFonts();
    auto& eng   = GpuEngine::Instance();
    m_fontScale = m_scale;
    m_fmtTitle    = eng.CreateTextFormat(L"Bahnschrift",        S(17.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtClock    = eng.CreateTextFormat(L"Bahnschrift",        S(24.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_TRAILING);
    m_fmtMicro    = eng.CreateTextFormat(L"Consolas",           S(10.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtRecPill  = eng.CreateTextFormat(L"Bahnschrift",        S(13.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtLabel    = eng.CreateTextFormat(L"Microsoft YaHei UI", S(12.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtVol      = eng.CreateTextFormat(L"Bahnschrift",        S(14.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_TRAILING);
    m_fmtDlgTitle = eng.CreateTextFormat(L"Microsoft YaHei UI", S(18.0f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtDlgBtn   = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.5f), DWRITE_FONT_WEIGHT_BOLD,      DWRITE_TEXT_ALIGNMENT_CENTER);
}

void OverlayWindow::SetAnimating(bool on) {
    if (m_animating == on) return;
    m_animating = on;
    if (on) {
        m_clock.Reset();
        VsyncPacer::Instance().Acquire();
    } else {
        VsyncPacer::Instance().Release();
    }
}

const std::wstring& OverlayWindow::CachedClockStr() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const int key = st.wHour * 60 + st.wMinute;
    if (key != m_cachedMin) {
        m_cachedMin = key;
        wchar_t buf[16]{};
        swprintf(buf, std::size(buf), L"%02u:%02u", st.wHour, st.wMinute);
        m_cachedClock = buf;
    }
    return m_cachedClock;
}

const std::wstring& OverlayWindow::CachedRecDurStr() {
    const ULONGLONG now = GetTickCount64();
    const uint64_t sec  = (now >= m_recStartMs) ? ((now - m_recStartMs) / 1000ULL) : 0ULL;
    if (sec != m_cachedRecS) {
        m_cachedRecS = sec;
        wchar_t buf[24]{};
        swprintf(buf, std::size(buf), L"%02llu:%02llu",
                 static_cast<unsigned long long>(sec / 60ULL),
                 static_cast<unsigned long long>(sec % 60ULL));
        m_cachedRec = buf;
    }
    return m_cachedRec;
}

void OverlayWindow::TriggerCyberPulse(float cx, float cy, const D2D1_COLOR_F& col, bool strongGlitch) {
    m_fxX   = cx;
    m_fxY   = cy;
    m_fxCol = col;
    m_fxSpring.Snap(0.0f);
    m_fxSpring.target = 1.0f;
    m_glitchSpring.Snap(strongGlitch ? 1.0f : 0.45f);
    m_glitchSpring.target = 0.0f;
    SetAnimating(true);
}

void OverlayWindow::TriggerTilePulse(int idx) {
    if (idx < 0 || idx >= ACT_COUNT) return;
    const RECT& r = m_tileRects[idx];
    if (r.right <= r.left) return;
    const D2D1_COLOR_F col = (idx == ACT_RECORD && m_isRecording) ? Theme::CyberRed : Theme::CyberYellow;
    TriggerCyberPulse((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, col, false);
}

void OverlayWindow::TriggerPowerPulse(int idx) {
    if (idx < 0 || idx >= PWR_COUNT) return;
    const RECT& r = m_powerRects[idx];
    if (r.right <= r.left) return;
    TriggerCyberPulse((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f,
                      idx == PWR_SHUTDOWN ? Theme::CyberRed : Theme::CyberYellow, false);
}

void OverlayWindow::SetForegroundTarget(const ForegroundTargetInfo& target) {
    m_target = target;
}

void OverlayWindow::SetRecordingState(bool recording, ULONGLONG recStartMs) {
    m_isRecording = recording;
    m_recStartMs  = recStartMs;
    m_cachedRecS  = UINT64_MAX;
    if (m_visible && !m_closing) {
        if (m_isRecording) SetAnimating(true);
        Render();
    }
}

void OverlayWindow::PositionOnActiveMonitor() {
    if (!m_hwnd) return;
    HWND fg = GetForegroundWindow();
    HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
                      : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    m_activeMon = mon;
    m_dpi       = GpuEngine::GetMonitorDpi(mon);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) area = mi.rcMonitor;

    const float monW = static_cast<float>(area.right - area.left);
    const float monH = static_cast<float>(area.bottom - area.top);
    float dpiScale   = static_cast<float>(m_dpi) / 96.0f;

    m_scale = std::min(dpiScale, std::min((monW * 0.90f) / OV_LOGICAL_W, (monH * 0.65f) / OV_LOGICAL_H));
    if (m_scale < 0.75f) m_scale = 0.75f;

    const int w = Si(OV_LOGICAL_W);
    const int h = Si(OV_LOGICAL_H);
    const int x = area.left + ((area.right - area.left) - w) / 2;
    const int y = area.top  + std::max<int>(Si(24.0f), static_cast<int>(((area.bottom - area.top) - h) / 7));

    m_surf.EnsureSize(w, h);
    EnsureFonts();
    SetWindowPos(m_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
}

void OverlayWindow::ShowInternal(Mode startMode) {
    if (!m_hwnd) return;

    const bool wasClosing = m_closing;
    if (!m_visible) {
        PositionOnActiveMonitor();
        m_openSpring.Snap(1.0f); // v6.3.7 static frame; DComp animates enter
        m_openSpring.velocity = 0.0f;
    }

    m_visible     = true;
    m_closing     = false;
    m_showTickMs  = GetTickCount64();
    m_mode        = startMode;
    m_selected    = 0;
    m_confirmSel  = 0;
    m_powerSel    = 0;
    m_hoverIdx    = -1;
    m_downIdx     = -1;
    m_volHover    = false;
    m_volDragging = false;

    m_volState = SystemVolumeControl::Query();
    m_volSpring.Snap(m_volState.muted ? 0.0f : m_volState.level);

    m_openSpring.target = 1.0f;
    m_selSpring.Snap(static_cast<float>(m_selected));
    m_confirmSpring.Snap(static_cast<float>(m_confirmSel));
    m_powerSpring.Snap(static_cast<float>(m_powerSel));
    m_modeSpring.Snap(1.0f);
    m_pressSpring.Snap(0.0f);
    m_scanSpring.Snap(0.0f);
    m_scanSpring.target = 1.0f;
    m_fxSpring.Snap(1.0f);
    m_glitchSpring.Snap(0.85f);
    m_glitchSpring.target = 0.0f;
    for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].Snap(i == m_selected ? 1.0f : 0.0f);
    for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].Snap(i == m_powerSel ? 1.0f : 0.0f);

    m_openSpring.Snap(1.0f);
    Render();
    ShowWindow(m_hwnd, SW_SHOW);
    m_compAnimActive = m_surf.AnimateEnterExit(true, m_surf.Width() * 0.5f,
                                               m_surf.Height() * 0.5f, -S(14.0f));
    m_compAnimEndMs = GetTickCount64() + 280;
    ForceForegroundWindow(m_hwnd);
    if (!wasClosing) {
        SetTimer(m_hwnd, TIMER_OVERLAY_CLOCK, 1000, nullptr);
    }
    SetAnimating(true);
}

void OverlayWindow::Show()                { ShowInternal(Mode::MainMenu); }
void OverlayWindow::ShowPowerMenu()       { ShowInternal(Mode::PowerMenu); }
void OverlayWindow::ShowShutdownConfirm() { ShowInternal(Mode::ConfirmShutdown); }

void OverlayWindow::Hide() {
    if (!m_hwnd || !m_visible || m_closing) return;
    if (m_volDragging) {
        m_volDragging = false;
        ReleaseCapture();
    }
    m_closing           = true;
    m_closeStartMs      = GetTickCount64();
    m_openSpring.Snap(1.0f);
    Render(); // one static frame, then compositor drives the exit
    m_compAnimActive = m_surf.AnimateEnterExit(false, m_surf.Width() * 0.5f,
                                               m_surf.Height() * 0.5f, -S(14.0f));
    m_compAnimEndMs = GetTickCount64() + 180;
    if (!m_compAnimActive) m_openSpring.target = 0.0f; // fallback spring path
    SetAnimating(true);
}

void OverlayWindow::HideImmediate() {
    if (!m_hwnd || !m_visible) return;
    if (m_volDragging) {
        m_volDragging = false;
        ReleaseCapture();
    }
    FinishHide();
}

void OverlayWindow::FinishHide() {
    SetAnimating(false);
    KillTimer(m_hwnd, TIMER_OVERLAY_CLOCK);
    m_visible     = false;
    m_closing     = false;
    m_hoverIdx    = -1;
    m_downIdx     = -1;
    m_volHover    = false;
    m_volDragging = false;
    m_compAnimActive = false;
    m_surf.ResetVisualTransform();
    ShowWindow(m_hwnd, SW_HIDE);
    if (m_cb.onClosed) m_cb.onClosed();
}

void OverlayWindow::StepAnimation() {
    if (!m_animating || !m_visible) {
        SetAnimating(false);
        return;
    }

    const float dt = m_clock.Tick();
    bool moving = false;

    if (m_closing && m_compAnimActive) {
        if (GetTickCount64() < m_compAnimEndMs) return; // DWM interpolates; no redraw
        m_compAnimActive = false;
        m_surf.ResetVisualTransform();
        const bool padHeld = (m_cb.areGamepadButtonsDown && m_cb.areGamepadButtonsDown());
        if (padHeld && (GetTickCount64() - m_closeStartMs < 420)) return;
        FinishHide();
        return;
    }
    if (!m_closing && m_compAnimActive) {
        if (GetTickCount64() < m_compAnimEndMs) return;
        m_compAnimActive = false;
        m_surf.ResetVisualTransform();
        Render();
    }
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
        m_openSpring.Snap(1.0f);
    }

    moving |= m_selSpring.Step(dt, 0.17f, 0.78f);
    moving |= m_confirmSpring.Step(dt, 0.17f, 0.80f);
    moving |= m_powerSpring.Step(dt, 0.17f, 0.78f);
    moving |= m_modeSpring.Step(dt, 0.22f, 0.84f);
    moving |= m_pressSpring.Step(dt, 0.13f, 0.85f);
    moving |= m_volSpring.Step(dt, 0.16f, 0.86f);
    moving |= m_scanSpring.Step(dt, 0.44f, 0.96f);
    moving |= m_fxSpring.Step(dt, 0.34f, 0.94f);
    moving |= m_glitchSpring.Step(dt, 0.14f, 0.85f);

    for (int i = 0; i < ACT_COUNT; ++i) {
        m_tileFocus[i].target = (m_mode == Mode::MainMenu && (i == m_selected || i == m_hoverIdx)) ? 1.0f : 0.0f;
        moving |= m_tileFocus[i].Step(dt, 0.18f, 0.82f);
    }
    for (int i = 0; i < PWR_COUNT; ++i) {
        m_powerFocus[i].target = (m_mode == Mode::PowerMenu && (i == m_powerSel || i == m_hoverIdx)) ? 1.0f : 0.0f;
        moving |= m_powerFocus[i].Step(dt, 0.18f, 0.82f);
    }

    Render();

    const bool keepBreathing = (m_isRecording && !m_closing && m_mode == Mode::MainMenu);
    if (!moving && !m_closing && !keepBreathing) {
        SetAnimating(false);
    }
}

void OverlayWindow::EmitHaptic(HapticCue cue) {
    if (m_cb.onHaptic) m_cb.onHaptic(cue);
}

void OverlayWindow::AdjustVolume(float delta01) {
    auto fresh = SystemVolumeControl::Step(delta01);
    if (!fresh.available) return;
    m_volState         = fresh;
    m_volSpring.target = fresh.muted ? 0.0f : fresh.level;
    EmitHaptic(HapticCue::Tick);
    const float vx = m_volTrackRect.left + (m_volTrackRect.right - m_volTrackRect.left) * m_volSpring.target;
    const float vy = (m_volTrackRect.top + m_volTrackRect.bottom) * 0.5f;
    TriggerCyberPulse(vx, vy, fresh.muted ? Theme::CyberRed : Theme::CyberCyan, false);
}

void OverlayWindow::SetVolumeFromMouseX(int mouseX) {
    const int w = m_volTrackRect.right - m_volTrackRect.left;
    if (w <= 0) return;
    float frac = static_cast<float>(mouseX - m_volTrackRect.left) / static_cast<float>(w);
    frac = std::max(0.0f, std::min(1.0f, frac));
    auto fresh = SystemVolumeControl::SetLevel(frac);
    if (!fresh.available) return;
    m_volState         = fresh;
    m_volSpring.target = fresh.muted ? 0.0f : fresh.level;
    SetAnimating(true);
}

void OverlayWindow::ToggleMute() {
    auto fresh = SystemVolumeControl::ToggleMute();
    if (!fresh.available) return;
    m_volState         = fresh;
    m_volSpring.target = fresh.muted ? 0.0f : fresh.level;
    EmitHaptic(HapticCue::Tick);
    TriggerCyberPulse((m_volMuteRect.left + m_volMuteRect.right) * 0.5f,
                      (m_volMuteRect.top + m_volMuteRect.bottom) * 0.5f,
                      fresh.muted ? Theme::CyberRed : Theme::CyberCyan, true);
}

void OverlayWindow::HandleBack() {
    if (!m_visible || m_closing) return;
    EmitHaptic(HapticCue::Tick);
    if (m_mode == Mode::ConfirmShutdown) {
        m_mode = Mode::PowerMenu;
        m_modeSpring.Snap(0.0f);
        m_modeSpring.target = 1.0f;
        m_scanSpring.Snap(0.0f);
        m_scanSpring.target = 1.0f;
        m_hoverIdx = -1;
        SetAnimating(true);
        return;
    }
    if (m_mode != Mode::MainMenu) {
        m_mode = Mode::MainMenu;
        m_modeSpring.Snap(0.0f);
        m_modeSpring.target = 1.0f;
        m_scanSpring.Snap(0.0f);
        m_scanSpring.target = 1.0f;
        m_hoverIdx = -1;
        SetAnimating(true);
        return;
    }
    Hide();
}

void OverlayWindow::HandleNav(OverlayNavKey key) {
    if (!m_visible || m_closing) return;

    if (key == OVNAV_LB) { AdjustVolume(-0.05f); return; }
    if (key == OVNAV_RB) { AdjustVolume( 0.05f); return; }
    if (key == OVNAV_X)  { ToggleMute();         return; }

    if (m_mode == Mode::MainMenu) {
        switch (key) {
            case OVNAV_LEFT:
            case OVNAV_UP:
                m_selected = (m_selected - 1 + ACT_COUNT) % ACT_COUNT;
                m_selSpring.target = static_cast<float>(m_selected);
                EmitHaptic(HapticCue::Tick);
                TriggerTilePulse(m_selected);
                break;
            case OVNAV_RIGHT:
            case OVNAV_DOWN:
                m_selected = (m_selected + 1) % ACT_COUNT;
                m_selSpring.target = static_cast<float>(m_selected);
                EmitHaptic(HapticCue::Tick);
                TriggerTilePulse(m_selected);
                break;
            case OVNAV_A:
                m_pressSpring.Snap(1.0f);
                m_pressSpring.target = 0.0f;
                TriggerTilePulse(m_selected);
                ExecuteMainAction(m_selected);
                break;
            case OVNAV_B:
                HandleBack();
                break;
            default: break;
        }
        return;
    }

    if (m_mode == Mode::PowerMenu) {
        switch (key) {
            case OVNAV_LEFT:
            case OVNAV_UP:
                m_powerSel = (m_powerSel - 1 + PWR_COUNT) % PWR_COUNT;
                m_powerSpring.target = static_cast<float>(m_powerSel);
                EmitHaptic(HapticCue::Tick);
                TriggerPowerPulse(m_powerSel);
                break;
            case OVNAV_RIGHT:
            case OVNAV_DOWN:
                m_powerSel = (m_powerSel + 1) % PWR_COUNT;
                m_powerSpring.target = static_cast<float>(m_powerSel);
                EmitHaptic(HapticCue::Tick);
                TriggerPowerPulse(m_powerSel);
                break;
            case OVNAV_A:
                ExecutePowerAction(m_powerSel);
                break;
            case OVNAV_B:
                HandleBack();
                break;
            default: break;
        }
        return;
    }

    if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
        switch (key) {
            case OVNAV_LEFT:
            case OVNAV_RIGHT:
            case OVNAV_UP:
            case OVNAV_DOWN:
                m_confirmSel = 1 - m_confirmSel;
                m_confirmSpring.target = static_cast<float>(m_confirmSel);
                EmitHaptic(HapticCue::Tick);
                TriggerCyberPulse((m_confirmRects[m_confirmSel].left + m_confirmRects[m_confirmSel].right) * 0.5f,
                                  (m_confirmRects[m_confirmSel].top + m_confirmRects[m_confirmSel].bottom) * 0.5f,
                                  m_confirmSel == 1 ? Theme::CyberRed : Theme::CyberYellow, false);
                break;
            case OVNAV_A:
                if (m_mode == Mode::ConfirmKill) ExecuteConfirmKillAction(m_confirmSel);
                else                             ExecuteConfirmShutdownAction(m_confirmSel);
                break;
            case OVNAV_B:
                HandleBack();
                break;
            default: break;
        }
        return;
    }

    if (m_mode == Mode::KillUnavailable) {
        if (key == OVNAV_A || key == OVNAV_B) HandleBack();
    }
}

void OverlayWindow::ExecuteMainAction(int idx) {
    switch (idx) {
        case ACT_SCREENSHOT:
            EmitHaptic(HapticCue::Shutter);
            HideImmediate();
            if (m_cb.onScreenshot) m_cb.onScreenshot();
            break;
        case ACT_RECORD:
            EmitHaptic(HapticCue::DoublePulse);
            HideImmediate();
            if (m_cb.onToggleRecording) m_cb.onToggleRecording();
            break;
        case ACT_STEAM_BP:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onLaunchSteamBigPicture) m_cb.onLaunchSteamBigPicture();
            break;
        case ACT_FILE_MANAGER:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onOpenFileManager) m_cb.onOpenFileManager();
            break;
        case ACT_KILL_GAME:
            m_hoverIdx = -1;
            m_modeSpring.Snap(0.0f);
            m_modeSpring.target = 1.0f;
            m_scanSpring.Snap(0.0f);
            m_scanSpring.target = 1.0f;
            m_glitchSpring.Snap(1.0f);
            m_glitchSpring.target = 0.0f;
            if (m_target.killable && m_target.pid != 0) {
                EmitHaptic(HapticCue::Warning);
                m_mode       = Mode::ConfirmKill;
                m_confirmSel = 0;
                m_confirmSpring.Snap(0.0f);
            } else {
                EmitHaptic(HapticCue::Tick);
                m_mode = Mode::KillUnavailable;
            }
            SetAnimating(true);
            break;
        case ACT_POWER:
            EmitHaptic(HapticCue::Confirm);
            m_hoverIdx = -1;
            m_mode     = Mode::PowerMenu;
            m_powerSel = 0;
            m_powerSpring.Snap(0.0f);
            for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].Snap(i == 0 ? 1.0f : 0.0f);
            m_modeSpring.Snap(0.0f);
            m_modeSpring.target = 1.0f;
            m_scanSpring.Snap(0.0f);
            m_scanSpring.target = 1.0f;
            m_glitchSpring.Snap(0.8f);
            m_glitchSpring.target = 0.0f;
            SetAnimating(true);
            break;
        case ACT_CLOSE_OVERLAY:
            EmitHaptic(HapticCue::Tick);
            Hide();
            break;
    }
}

void OverlayWindow::ExecuteConfirmKillAction(int idx) {
    if (idx == 1 && m_target.killable && m_target.pid != 0) {
        EmitHaptic(HapticCue::Warning);
        DWORD pid         = m_target.pid;
        std::wstring name = !m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle;
        HideImmediate();
        if (m_cb.onKillGame) m_cb.onKillGame(pid, name);
    } else {
        HandleBack();
    }
}

void OverlayWindow::ExecutePowerAction(int idx) {
    switch (idx) {
        case PWR_CANCEL:
            HandleBack();
            break;
        case PWR_SLEEP:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onSleep) m_cb.onSleep();
            break;
        case PWR_HIBERNATE:
            EmitHaptic(HapticCue::Confirm);
            HideImmediate();
            if (m_cb.onHibernate) m_cb.onHibernate();
            break;
        case PWR_SHUTDOWN:
            EmitHaptic(HapticCue::Warning);
            m_hoverIdx   = -1;
            m_mode       = Mode::ConfirmShutdown;
            m_confirmSel = 0;
            m_confirmSpring.Snap(0.0f);
            m_modeSpring.Snap(0.0f);
            m_modeSpring.target = 1.0f;
            m_scanSpring.Snap(0.0f);
            m_scanSpring.target = 1.0f;
            m_glitchSpring.Snap(1.0f);
            m_glitchSpring.target = 0.0f;
            SetAnimating(true);
            break;
    }
}

void OverlayWindow::ExecuteConfirmShutdownAction(int idx) {
    if (idx == 1) {
        EmitHaptic(HapticCue::Warning);
        HideImmediate();
        if (m_cb.onShutdown) m_cb.onShutdown();
    } else {
        HandleBack();
    }
}

int OverlayWindow::HitTestButton(int x, int y) const {
    POINT pt{x, y};
    if (m_mode == Mode::MainMenu) {
        for (int i = 0; i < ACT_COUNT; ++i) {
            if (PtInRect(&m_tileRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::PowerMenu) {
        for (int i = 0; i < PWR_COUNT; ++i) {
            if (PtInRect(&m_powerRects[i], pt)) return i;
        }
    } else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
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
        case WM_NCHITTEST: {
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &pt);
            const int px = Si(OV_PAD);
            const int py = Si(OV_PAD);
            if (pt.x < px || pt.x > px + Si(OV_PANEL_W) ||
                pt.y < py || pt.y > py + Si(OV_PANEL_H)) {
                return HTTRANSPARENT;
            }
            return HTCLIENT;
        }

        case WM_PAINT:
            ValidateRect(m_hwnd, nullptr);
            if (m_visible) Render();
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_OVERLAY_CLOCK && m_visible && !m_closing) {
                auto fresh = SystemVolumeControl::Query();
                if (fresh.available) {
                    const float targetVol = fresh.muted ? 0.0f : fresh.level;
                    if (!m_volDragging && (std::fabs(m_volSpring.target - targetVol) > 0.005f || m_volState.muted != fresh.muted)) {
                        m_volState = fresh;
                        m_volSpring.target = targetVol;
                        SetAnimating(true);
                    } else {
                        m_volState = fresh;
                    }
                }
                Render();
                return 0;
            }
            break;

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
            if (LOWORD(wParam) == WA_INACTIVE && m_visible && !m_closing) {
                HWND newWnd = reinterpret_cast<HWND>(lParam);
                DWORD newPid = 0;
                if (newWnd) GetWindowThreadProcessId(newWnd, &newPid);
                if (newPid == GetCurrentProcessId() && newWnd != nullptr) {
                    return 0;
                }

                const bool userKeySwitch =
                    ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) ||
                    ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                    ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

                bool userMouseOutside = false;
                if ((GetTickCount64() - m_showTickMs > 320) &&
                    (((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
                     ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0))) {
                    POINT pt{};
                    RECT  wr{};
                    if (GetCursorPos(&pt) && GetWindowRect(m_hwnd, &wr) && !PtInRect(&wr, pt)) {
                        userMouseOutside = true;
                    }
                }

                if (userKeySwitch || userMouseOutside) {
                    Hide();
                } else if (m_hostWnd) {
                    // Programmatic focus steal (e.g. Steam Guide-release hook or game loop):
                    // reclaim real OS foreground in <1ms so background never hears the controller!
                    PostMessageW(m_hostWnd, WM_APP_ENFORCE_FOCUS, 0, 0);
                }
            }
            return 0;

        case WM_CAPTURECHANGED:
            m_volDragging = false;
            m_downIdx     = -1;
            return 0;

        case WM_MOUSEWHEEL:
            if (m_visible && !m_closing && m_mode == Mode::MainMenu) {
                const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                AdjustVolume(delta > 0 ? 0.05f : -0.05f);
                return 0;
            }
            break;

        case WM_MOUSEMOVE: {
            if (!m_tracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_tracking = true;
            }
            const int mx = GET_X_LPARAM(lParam);
            const int my = GET_Y_LPARAM(lParam);
            if (m_volDragging) {
                SetVolumeFromMouseX(mx);
                return 0;
            }
            POINT pt{mx, my};
            const bool vHov = (m_mode == Mode::MainMenu) &&
                              (PtInRect(&m_volTrackRect, pt) || PtInRect(&m_volMuteRect, pt));
            const int hit = HitTestButton(mx, my);
            if (hit != m_hoverIdx || vHov != m_volHover) {
                m_hoverIdx = hit;
                m_volHover = vHov;
                if (hit >= 0) {
                    if (m_mode == Mode::MainMenu && m_selected != hit) {
                        m_selected = hit;
                        m_selSpring.target = static_cast<float>(hit);
                        TriggerTilePulse(hit);
                    } else if (m_mode == Mode::PowerMenu && m_powerSel != hit) {
                        m_powerSel = hit;
                        m_powerSpring.target = static_cast<float>(hit);
                        TriggerPowerPulse(hit);
                    } else if ((m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) && m_confirmSel != hit) {
                        m_confirmSel = hit;
                        m_confirmSpring.target = static_cast<float>(hit);
                        TriggerCyberPulse((m_confirmRects[hit].left + m_confirmRects[hit].right) * 0.5f,
                                          (m_confirmRects[hit].top + m_confirmRects[hit].bottom) * 0.5f,
                                          hit == 1 ? Theme::CyberRed : Theme::CyberYellow, false);
                    } else {
                        SetAnimating(true);
                    }
                } else {
                    SetAnimating(true);
                }
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_tracking = false;
            if (m_hoverIdx != -1 || m_volHover) {
                m_hoverIdx = -1;
                m_volHover = false;
                SetAnimating(true);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const int mx = GET_X_LPARAM(lParam);
            const int my = GET_Y_LPARAM(lParam);
            POINT pt{mx, my};
            if (m_mode == Mode::MainMenu) {
                if (PtInRect(&m_volMuteRect, pt)) {
                    ToggleMute();
                    return 0;
                }
                if (PtInRect(&m_volTrackRect, pt)) {
                    m_volDragging = true;
                    SetCapture(m_hwnd);
                    SetVolumeFromMouseX(mx);
                    TriggerCyberPulse(static_cast<float>(mx), static_cast<float>(my), Theme::CyberCyan, false);
                    return 0;
                }
            }
            m_downIdx = HitTestButton(mx, my);
            if (m_downIdx >= 0) {
                m_pressSpring.target = 1.0f;
                TriggerCyberPulse(static_cast<float>(mx), static_cast<float>(my), Theme::CyberYellow, true);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (m_volDragging) {
                m_volDragging = false;
                ReleaseCapture();
                return 0;
            }
            const int hit = HitTestButton(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            const int wasDown = m_downIdx;
            m_downIdx = -1;
            m_pressSpring.target = 0.0f;
            SetAnimating(true);

            if (hit >= 0 && hit == wasDown) {
                if (m_mode == Mode::MainMenu)             ExecuteMainAction(hit);
                else if (m_mode == Mode::PowerMenu)       ExecutePowerAction(hit);
                else if (m_mode == Mode::ConfirmKill)     ExecuteConfirmKillAction(hit);
                else if (m_mode == Mode::ConfirmShutdown) ExecuteConfirmShutdownAction(hit);
                else if (m_mode == Mode::KillUnavailable) HandleBack();
            }
            return 0;
        }

        case WM_RBUTTONUP:
            HandleBack();
            return 0;

        case WM_KEYDOWN:
            if (m_cb.isGamepadActiveRecently && m_cb.isGamepadActiveRecently()) {
                return 0;
            }
            switch (wParam) {
                case VK_LEFT:   HandleNav(OVNAV_LEFT);  return 0;
                case VK_RIGHT:  HandleNav(OVNAV_RIGHT); return 0;
                case VK_UP:     HandleNav(OVNAV_UP);    return 0;
                case VK_DOWN:   HandleNav(OVNAV_DOWN);  return 0;
                case VK_RETURN:
                case VK_SPACE:  HandleNav(OVNAV_A);     return 0;
                case VK_ESCAPE: HandleBack();           return 0;
            }
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void OverlayWindow::Render() {
    auto* dc = m_surf.BeginDraw();
    if (!dc) return;

    const int bufW    = m_surf.Width();
    const int bufH    = m_surf.Height();
    const float openP = m_openSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, openP * 1.18f));
    if (alpha <= 0.01f) {
        m_surf.EndDraw();
        return;
    }

    const float sc     = 0.94f + 0.06f * openP;
    const float slideY = (1.0f - openP) * -S(14.0f);
    const float cx     = static_cast<float>(bufW) * 0.5f;
    const float cy     = static_cast<float>(bufH) * 0.5f;

    dc->SetTransform(
        D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(cx, cy)) *
        D2D1::Matrix3x2F::Translation(0.0f, slideY));

    const float px  = S(OV_PAD);
    const float py  = S(OV_PAD);
    const float pw  = S(OV_PANEL_W);
    const float ph  = S(OV_PANEL_H);
    const float cut = S(24.0f);

    const bool dangerMode = (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown);
    const D2D1_COLOR_F priAccent = dangerMode ? Theme::CyberRed : Theme::CyberRed;
    const D2D1_COLOR_F secAccent = dangerMode ? Theme::CyberYellow : Theme::CyberCyan;

    Gfx::DrawCyberPanel(dc, m_surf, px, py, pw, ph, cut, m_scale, alpha,
                        priAccent, secAccent,
                        dangerMode ? L"ALERT // CONFIRM" : L"KIROSHI // HUD",
                        m_fmtMicro, dangerMode, m_scanSpring.value);

    // ------------------------------------------------------------------------
    // Header: Xbox Icon + XBOXSHARECAP // 2077 + Live Rec Chip + Kiroshi Cyan Clock
    // ------------------------------------------------------------------------
    const float hdrY   = py + S(16.0f);
    const float hdrH   = S(34.0f);
    const float glitch = m_glitchSpring.value * S(2.4f);

    if (auto* ico = m_surf.GetAppIcon(m_hInst, Si(24.0f))) {
        const float ix = px + S(22.0f);
        const float iy = hdrY + (hdrH - S(24.0f)) * 0.5f;
        dc->DrawBitmap(ico, D2D1::RectF(ix, iy, ix + S(24.0f), iy + S(24.0f)), alpha);
    }

    // Subtle RGB chromatic split accent when kinetic glitch fires!
    if (glitch > 0.25f) {
        Gfx::DrawTextStr(dc, m_surf, L"XBOXSHARECAP // 2077", m_fmtTitle,
                         px + S(54.0f) - glitch, hdrY, S(220.0f), hdrH, Theme::WithAlpha(Theme::CyberCyan, 0.50f * alpha));
        Gfx::DrawTextStr(dc, m_surf, L"XBOXSHARECAP // 2077", m_fmtTitle,
                         px + S(54.0f) + glitch, hdrY, S(220.0f), hdrH, Theme::WithAlpha(Theme::CyberRed, 0.50f * alpha));
    }
    Gfx::DrawTextStr(dc, m_surf, L"XBOXSHARECAP // 2077", m_fmtTitle,
                     px + S(54.0f), hdrY, S(220.0f), hdrH, Theme::WithAlpha(Theme::TextPri, alpha));

    if (m_isRecording) {
        const float rpW = S(92.0f);
        const float rpH = S(26.0f);
        const float rpX = px + pw - S(194.0f);
        const float rpY = hdrY + (hdrH - rpH) * 0.5f;
        Gfx::FillChamfer(dc, m_surf, rpX, rpY, rpW, rpH, S(7), 0, S(7), 0, Theme::WithAlpha(Theme::CyberRed, 0.20f * alpha));
        Gfx::DrawChamfer(dc, m_surf, rpX, rpY, rpW, rpH, S(7), 0, S(7), 0, Theme::WithAlpha(Theme::CyberRed, 0.90f * alpha), S(1.1f));

        const double sec   = static_cast<double>(GetTickCount64() - m_recStartMs) / 1000.0;
        const float breath = 0.5f + 0.5f * static_cast<float>(std::sin(sec * 4.4));
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rpX + S(16.0f), rpY + rpH * 0.5f), S(4.2f), S(4.2f)),
                        m_surf.Brush(Theme::WithAlpha(Theme::CyberRed, (0.65f + 0.35f * breath) * alpha)));
        Gfx::DrawTextStr(dc, m_surf, CachedRecDurStr(), m_fmtRecPill,
                         rpX + S(24.0f), rpY, rpW - S(28.0f), rpH, Theme::WithAlpha(Theme::CyberYellow, alpha));
    }

    Gfx::DrawTextStr(dc, m_surf, CachedClockStr(), m_fmtClock,
                     px + pw - S(104.0f), hdrY - S(1.0f), S(80.0f), hdrH + S(2.0f),
                     Theme::WithAlpha(Theme::CyberCyan, alpha));

    // Tactical divider bar with glowing crimson energy segment
    const float divY = py + S(58.0f);
    dc->DrawLine(D2D1::Point2F(px + S(22.0f), divY), D2D1::Point2F(px + pw - S(22.0f), divY),
                 m_surf.Brush(Theme::WithAlpha(Theme::Divider, alpha)), S(1.0f));
    dc->FillRectangle(D2D1::RectF(px + S(22.0f), divY - S(1.0f), px + S(114.0f) + glitch * 2.0f, divY + S(1.5f)),
                      m_surf.Brush(Theme::WithAlpha(Theme::CyberRed, alpha)));

    const float mFade = std::max(0.0f, std::min(1.0f, m_modeSpring.value)) * alpha;

    // ------------------------------------------------------------------------
    // Mode 0: Main Control Deck (7 Chamfered Armor Tiles + 22-Cell Audio Gauge)
    // ------------------------------------------------------------------------
    if (m_mode == Mode::MainMenu) {
        const float dockX = px + S(22.0f);
        const float dockY = py + S(74.0f);
        const float dockW = pw - S(44.0f);
        const float tileH = S(96.0f);
        const float gap   = S(8.0f);
        const float tileW = (dockW - gap * static_cast<float>(ACT_COUNT - 1)) / static_cast<float>(ACT_COUNT);
        const float tCut  = S(12.0f);

        for (int i = 0; i < ACT_COUNT; ++i) {
            const float tx = dockX + i * (tileW + gap);
            m_tileRects[i] = {
                static_cast<LONG>(tx), static_cast<LONG>(dockY),
                static_cast<LONG>(tx + tileW), static_cast<LONG>(dockY + tileH)
            };

            const bool recTile = (i == ACT_RECORD && m_isRecording);
            Gfx::DrawCyberCard(dc, m_surf, tx, dockY, tileW, tileH, tCut,
                               recTile ? Theme::WithAlpha(Theme::CardRedTint, mFade)
                                       : Theme::WithAlpha(Theme::SlotFill, mFade),
                               recTile ? Theme::WithAlpha(Theme::CyberRed, 0.85f * mFade)
                                       : Theme::WithAlpha(Theme::CyberRed, 0.34f * mFade),
                               recTile ? S(1.4f) : S(1.0f));
            if (recTile) {
                Gfx::DrawHazardStripes(dc, m_surf, tx + S(2), dockY + tileH - S(9), tileW - tCut - S(4), S(7),
                                       S(3.0f), S(5.0f), Theme::WithAlpha(Theme::CyberRed, 0.48f * mFade));
            }
        }

        // Gliding ELECTRIC CYBER YELLOW (#FCEE0A) Armor Selection Block (or Critical Crimson on StopRec)
        {
            const float gx       = dockX + m_selSpring.value * (tileW + gap);
            const float dip      = m_pressSpring.value * S(2.5f);
            const float bx       = gx + dip * 0.5f;
            const float by       = dockY + dip * 0.5f;
            const float bw       = tileW - dip;
            const float bh       = tileH - dip;
            const bool onRecStop = (m_isRecording && std::fabs(m_selSpring.value - static_cast<float>(ACT_RECORD)) < 0.5f);

            const D2D1_COLOR_F glowCol = onRecStop ? Theme::CyberRed : Theme::CyberYellow;
            // Outer energy aura
            Gfx::FillChamfer(dc, m_surf, bx - S(3), by - S(3), bw + S(6), bh + S(6),
                             0, tCut + S(2), 0, tCut + S(2), Theme::WithAlpha(glowCol, 0.24f * mFade));

            Gfx::FillVertGradChamfer(dc, bx, by, bw, bh, 0, tCut, 0, tCut,
                                     Theme::WithAlpha(onRecStop ? Theme::CyberRed : Theme::CyberYellow, mFade),
                                     Theme::WithAlpha(onRecStop ? Theme::CyberRedDeep : Theme::CyberYelDeep, mFade));

            // Top-left Electric Cyan energy notch + bottom-right dark tactical trim
            dc->FillRectangle(D2D1::RectF(bx, by, bx + S(20.0f), by + S(3.0f)),
                              m_surf.Brush(Theme::WithAlpha(onRecStop ? Theme::CyberYellow : Theme::CyberCyan, mFade)));
            dc->FillRectangle(D2D1::RectF(bx + bw - S(16.0f), by + bh - S(3.0f), bx + bw, by + bh),
                              m_surf.Brush(Theme::WithAlpha(Theme::CyberInk, 0.85f * mFade)));
        }

        const wchar_t* labels[ACT_COUNT] = {
            L"截图",
            m_isRecording ? L"停止录屏" : L"录屏",
            L"STEAM",
            L"文件管理",
            L"结束游戏",
            L"电源",
            L"关闭"
        };

        for (int i = 0; i < ACT_COUNT; ++i) {
            const float tx        = dockX + i * (tileW + gap);
            const float foc       = std::max(0.0f, std::min(1.0f, m_tileFocus[i].value));
            const bool isSelTile  = (i == m_selected);
            const bool recActive  = (i == ACT_RECORD && m_isRecording);
            const bool dim        = (i == ACT_KILL_GAME && !m_target.killable);

            // Razor jet-black text/icon on Electric Yellow! Crisp white on Crimson StopRec! Cyan icons on dark slots!
            D2D1_COLOR_F icCol = (isSelTile && !recActive) ? Theme::CyberInk
                               : (isSelTile && recActive)  ? Theme::TextPri
                               : recActive                 ? Theme::CyberRed
                               : dim                       ? Theme::TextMuted
                                                           : Theme::CyberCyan;
            D2D1_COLOR_F txCol = (isSelTile && !recActive) ? Theme::CyberInk
                               : (isSelTile && recActive)  ? Theme::TextPri
                               : recActive                 ? Theme::CyberRed
                               : dim                       ? Theme::TextMuted
                                                           : Theme::TextPri;
            icCol.a *= mFade;
            txCol.a *= mFade;

            const float icSz = S(24.0f) * (1.0f + 0.08f * foc);
            const float icX  = tx + tileW * 0.5f;
            const float icY  = dockY + S(34.0f) - S(1.5f) * foc;

            switch (i) {
                case ACT_SCREENSHOT:    Gfx::Icons::Camera         (dc, m_surf, icX, icY, icSz, icCol); break;
                case ACT_RECORD:
                    if (m_isRecording)  Gfx::Icons::StopRecord     (dc, m_surf, icX, icY, icSz, icCol);
                    else                Gfx::Icons::Record         (dc, m_surf, icX, icY, icSz, icCol);
                    break;
                case ACT_STEAM_BP:      Gfx::Icons::SteamBigPicture(dc, m_surf, icX, icY, icSz, icCol); break;
                case ACT_FILE_MANAGER:  Gfx::Icons::DualPane       (dc, m_surf, icX, icY, icSz, icCol); break;
                case ACT_KILL_GAME:     Gfx::Icons::KillGame       (dc, m_surf, icX, icY, icSz, icCol); break;
                case ACT_POWER:         Gfx::Icons::Power          (dc, m_surf, icX, icY, icSz, icCol); break;
                case ACT_CLOSE_OVERLAY: Gfx::Icons::CloseX         (dc, m_surf, icX, icY, icSz * 0.80f, icCol); break;
            }

            Gfx::DrawTextStr(dc, m_surf, labels[i], m_fmtLabel,
                             tx + S(2.0f), dockY + S(58.0f), tileW - S(4.0f), S(24.0f), txCol);
        }

        // 2077 22-Cell Slanted Parallelogram Audio Telemetry Bar
        const float vpX = px + S(22.0f);
        const float vpY = py + S(188.0f);
        const float vpW = pw - S(44.0f);
        const float vpH = S(46.0f);
        const float vCut = S(11.0f);

        Gfx::DrawCyberCard(dc, m_surf, vpX, vpY, vpW, vpH, vCut,
                           Theme::WithAlpha(Theme::CardDark, mFade),
                           Theme::WithAlpha(m_volHover || m_volDragging ? Theme::CyberCyan : Theme::DividerCyan,
                                            (m_volHover || m_volDragging ? 0.90f : 0.45f) * mFade),
                           S(1.1f));

        m_volMuteRect = {
            static_cast<LONG>(vpX + S(6.0f)),  static_cast<LONG>(vpY + S(2.0f)),
            static_cast<LONG>(vpX + S(48.0f)), static_cast<LONG>(vpY + vpH - S(2.0f))
        };

        const float dispVol = std::max(0.0f, std::min(1.0f, m_volSpring.value));
        Gfx::Icons::Speaker(dc, m_surf, vpX + S(26.0f), vpY + vpH * 0.5f, S(19.0f), dispVol, m_volState.muted,
                            Theme::WithAlpha(m_volState.muted ? Theme::CyberRed : Theme::CyberCyan, mFade));

        const float trX = vpX + S(56.0f);
        const float trW = vpW - S(124.0f);
        const float cellH = S(18.0f);
        const float cellY = vpY + (vpH - cellH) * 0.5f;
        m_volTrackRect = {
            static_cast<LONG>(trX - S(6.0f)),       static_cast<LONG>(vpY),
            static_cast<LONG>(trX + trW + S(6.0f)), static_cast<LONG>(vpY + vpH)
        };

        constexpr int kCells = 22;
        const float cGap   = S(4.0f);
        const float skew   = S(4.5f);
        const float cellW  = (trW - skew - cGap * static_cast<float>(kCells - 1)) / static_cast<float>(kCells);
        const float litVal = dispVol * static_cast<float>(kCells);

        for (int c = 0; c < kCells; ++c) {
            const float cx0 = trX + c * (cellW + cGap);
            const float frac = std::max(0.0f, std::min(1.0f, litVal - static_cast<float>(c)));
            D2D1_COLOR_F col = Theme::Rgba(255, 255, 255, 0.08f * mFade);
            if (!m_volState.muted && frac > 0.02f) {
                const D2D1_COLOR_F hi = (c >= 18) ? Theme::CyberYellow : Theme::CyberCyan;
                col = Theme::Lerp(Theme::Rgba(255, 255, 255, 0.08f), hi, frac);
                col.a *= mFade;
            } else if (m_volState.muted && c < 4) {
                col = Theme::WithAlpha(Theme::CyberRed, 0.35f * mFade);
            }
            FillSlantedCell(dc, m_surf, cx0, cellY, cellW, cellH, skew, col);
        }

        wchar_t volTxt[16]{};
        if (!m_volState.available)      wcscpy(volTxt, L"--");
        else if (m_volState.muted)      wcscpy(volTxt, L"MUTE");
        else                            swprintf(volTxt, std::size(volTxt), L"%d%%", static_cast<int>(m_volState.level * 100.0f + 0.5f));
        Gfx::DrawTextStr(dc, m_surf, volTxt, m_fmtVol,
                         vpX + vpW - S(62.0f), vpY, S(46.0f), vpH,
                         Theme::WithAlpha(m_volState.muted ? Theme::CyberRed : Theme::CyberCyan, mFade));
    }
    // ------------------------------------------------------------------------
    // Mode 3: Power Menu (取消 / 睡眠 / 休眠 / 关机)
    // ------------------------------------------------------------------------
    else if (m_mode == Mode::PowerMenu) {
        Gfx::DrawTextStr(dc, m_surf, L"系统电源 // POWER CONTROL", m_fmtDlgTitle,
                         px + S(24.0f), py + S(70.0f), pw - S(48.0f), S(30.0f), Theme::WithAlpha(Theme::TextPri, mFade));

        const float dockX = px + S(24.0f);
        const float dockY = py + S(114.0f);
        const float dockW = pw - S(48.0f);
        const float dockH = S(112.0f);
        const float gap   = S(12.0f);
        const float cardW = (dockW - gap * static_cast<float>(PWR_COUNT - 1)) / static_cast<float>(PWR_COUNT);
        const float cutC  = S(14.0f);

        for (int i = 0; i < PWR_COUNT; ++i) {
            const float cx0 = dockX + i * (cardW + gap);
            m_powerRects[i] = {
                static_cast<LONG>(cx0), static_cast<LONG>(dockY),
                static_cast<LONG>(cx0 + cardW), static_cast<LONG>(dockY + dockH)
            };
            Gfx::DrawCyberCard(dc, m_surf, cx0, dockY, cardW, dockH, cutC,
                               Theme::WithAlpha(i == PWR_SHUTDOWN ? Theme::CardRedTint : Theme::SlotFill, mFade),
                               Theme::WithAlpha(i == PWR_SHUTDOWN ? Theme::CyberRed : Theme::CyberCyan, 0.45f * mFade), S(1.1f));
        }

        const float gx  = dockX + m_powerSpring.value * (cardW + gap);
        const bool isSD = (m_powerSpring.value > 2.5f);
        Gfx::FillChamfer(dc, m_surf, gx - S(3), dockY - S(3), cardW + S(6), dockH + S(6),
                         0, cutC + S(2), 0, cutC + S(2),
                         Theme::WithAlpha(isSD ? Theme::CyberRed : Theme::CyberYellow, 0.25f * mFade));
        Gfx::FillVertGradChamfer(dc, gx, dockY, cardW, dockH, 0, cutC, 0, cutC,
                                 Theme::WithAlpha(isSD ? Theme::CyberRed : Theme::CyberYellow, mFade),
                                 Theme::WithAlpha(isSD ? Theme::CyberRedDeep : Theme::CyberYelDeep, mFade));

        const wchar_t* pLabels[PWR_COUNT] = { L"取消", L"睡眠", L"休眠", L"关机" };
        for (int i = 0; i < PWR_COUNT; ++i) {
            const float cx0   = dockX + i * (cardW + gap);
            const bool active = (i == m_powerSel);
            D2D1_COLOR_F col  = active ? (i == PWR_SHUTDOWN ? Theme::TextPri : Theme::CyberInk)
                                       : (i == PWR_SHUTDOWN ? Theme::CyberRed : Theme::CyberCyan);
            col.a *= mFade;
            const float icX = cx0 + cardW * 0.5f;
            const float icY = dockY + S(40.0f);
            const float sz  = S(26.0f);
            switch (i) {
                case PWR_CANCEL:    Gfx::Icons::BackArrow(dc, m_surf, icX, icY, sz, col); break;
                case PWR_SLEEP:     Gfx::Icons::Moon     (dc, m_surf, icX, icY, sz, col); break;
                case PWR_HIBERNATE: Gfx::Icons::Hibernate(dc, m_surf, icX, icY, sz, col); break;
                case PWR_SHUTDOWN:  Gfx::Icons::Power    (dc, m_surf, icX, icY, sz, col); break;
            }
            Gfx::DrawTextStr(dc, m_surf, pLabels[i], m_fmtDlgBtn, cx0, dockY + S(68.0f), cardW, S(26.0f),
                             active ? col : Theme::WithAlpha(i == PWR_SHUTDOWN ? Theme::CyberRed : Theme::TextPri, mFade));
        }
    }
    // ------------------------------------------------------------------------
    // Mode 1 & 4: Critical Confirm (Kill Game / Shutdown)
    // ------------------------------------------------------------------------
    else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
        std::wstring title = (m_mode == Mode::ConfirmKill)
            ? (L"强制终止进程 // " + (!m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle))
            : L"警告 // 确认立即关闭电脑？";
        Gfx::DrawTextStr(dc, m_surf, title, m_fmtDlgTitle,
                         px + S(28.0f), py + S(88.0f), pw - S(56.0f), S(36.0f),
                         Theme::WithAlpha(Theme::CyberYellow, mFade));

        const float btnW   = S(204.0f);
        const float btnH   = S(52.0f);
        const float gap    = S(20.0f);
        const float startX = px + (pw - (btnW * 2.0f + gap)) * 0.5f;
        const float btnY   = py + S(152.0f);
        const float bCut   = S(13.0f);

        for (int i = 0; i < 2; ++i) {
            const float bx = startX + i * (btnW + gap);
            m_confirmRects[i] = {
                static_cast<LONG>(bx), static_cast<LONG>(btnY),
                static_cast<LONG>(bx + btnW), static_cast<LONG>(btnY + btnH)
            };
            Gfx::DrawCyberCard(dc, m_surf, bx, btnY, btnW, btnH, bCut,
                               Theme::WithAlpha(i == 1 ? Theme::CardRedTint : Theme::SlotFill, mFade),
                               Theme::WithAlpha(i == 1 ? Theme::CyberRed : Theme::CyberCyan, 0.55f * mFade), S(1.2f));
        }

        const float gx   = startX + m_confirmSpring.value * (btnW + gap);
        const bool isRed = (m_confirmSpring.value > 0.5f);
        Gfx::FillVertGradChamfer(dc, gx, btnY, btnW, btnH, 0, bCut, 0, bCut,
                                 Theme::WithAlpha(isRed ? Theme::CyberRed : Theme::CyberYellow, mFade),
                                 Theme::WithAlpha(isRed ? Theme::CyberRedDeep : Theme::CyberYelDeep, mFade));

        const wchar_t* cLabels[2] = { L"取消", m_mode == Mode::ConfirmKill ? L"确认终止" : L"确认关机" };
        for (int i = 0; i < 2; ++i) {
            const float bx = startX + i * (btnW + gap);
            const bool active = (m_confirmSel == i);
            D2D1_COLOR_F tc = active ? (i == 1 ? Theme::TextPri : Theme::CyberInk)
                                     : (i == 1 ? Theme::CyberRed : Theme::TextPri);
            tc.a *= mFade;
            Gfx::DrawTextStr(dc, m_surf, cLabels[i], m_fmtDlgBtn, bx, btnY, btnW, btnH, tc);
        }
    }
    // ------------------------------------------------------------------------
    // Mode 2: Kill Unavailable
    // ------------------------------------------------------------------------
    else {
        Gfx::DrawTextStr(dc, m_surf, L"未检测到可终止的前台游戏进程", m_fmtDlgTitle,
                         px + S(28.0f), py + S(90.0f), pw - S(56.0f), S(36.0f),
                         Theme::WithAlpha(Theme::TextSec, mFade));
        const float btnW = S(180.0f);
        const float btnH = S(48.0f);
        const float bx   = px + (pw - btnW) * 0.5f;
        const float by   = py + S(152.0f);
        m_confirmRects[0] = {
            static_cast<LONG>(bx), static_cast<LONG>(by),
            static_cast<LONG>(bx + btnW), static_cast<LONG>(by + btnH)
        };
        Gfx::FillChamfer(dc, m_surf, bx, by, btnW, btnH, 0, S(12), 0, S(12), Theme::WithAlpha(Theme::CyberYellow, mFade));
        Gfx::DrawTextStr(dc, m_surf, L"返回", m_fmtDlgBtn, bx, by, btnW, btnH, Theme::WithAlpha(Theme::CyberInk, mFade));
    }

    // ------------------------------------------------------------------------
    // KINETIC "神力" ENERGY SHOCKWAVE RIPPLE ON EVERY INTERACTION!
    // ------------------------------------------------------------------------
    const float fp = m_fxSpring.value;
    if (fp > 0.01f && fp < 0.98f && m_fxX > 0.0f) {
        const float fa = (1.0f - fp) * 0.65f * alpha;
        const float rw = S(26.0f) + fp * S(132.0f);
        const float rh = S(26.0f) + fp * S(82.0f);
        const float rc = S(12.0f) + fp * S(10.0f);
        if (auto* pGeo = m_surf.GetPanelGeo(px, py, pw, ph, cut)) {
            dc->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pGeo), nullptr);
            Gfx::DrawChamfer(dc, m_surf, m_fxX - rw * 0.5f, m_fxY - rh * 0.5f, rw, rh, 0, rc, 0, rc,
                             Theme::WithAlpha(m_fxCol, fa), S(2.0f * (1.0f - fp * 0.6f)));
            // Secondary trailing inner cyan echo wave
            const float rw2 = rw * 0.66f;
            const float rh2 = rh * 0.66f;
            Gfx::DrawChamfer(dc, m_surf, m_fxX - rw2 * 0.5f, m_fxY - rh2 * 0.5f, rw2, rh2, 0, rc * 0.7f, 0, rc * 0.7f,
                             Theme::WithAlpha(Theme::CyberCyan, fa * 0.65f), S(1.1f));
            dc->PopLayer();
        }
    }

    m_surf.EndDraw();
}

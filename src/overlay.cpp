#include "overlay.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr wchar_t OVERLAY_WND_CLASS[] = L"XboxShareCap_GpuOverlayWnd";
constexpr float   OV_PAD              = 34.0f;
constexpr float   OV_PANEL_W          = 576.0f;
constexpr float   OV_PANEL_H          = 240.0f;
constexpr float   OV_LOGICAL_W        = OV_PANEL_W + OV_PAD * 2.0f;
constexpr float   OV_LOGICAL_H        = OV_PANEL_H + OV_PAD * 2.0f;

std::wstring FormatClockHHMM() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[16]{};
    swprintf(buf, std::size(buf), L"%02u:%02u", st.wHour, st.wMinute);
    return buf;
}

std::wstring FormatElapsedMMSS(ULONGLONG startMs) {
    const ULONGLONG now = GetTickCount64();
    const uint64_t sec  = (now >= startMs) ? ((now - startMs) / 1000ULL) : 0ULL;
    wchar_t buf[24]{};
    swprintf(buf, std::size(buf), L"%02llu:%02llu",
             static_cast<unsigned long long>(sec / 60ULL),
             static_cast<unsigned long long>(sec % 60ULL));
    return buf;
}

void SafeReleaseFmt(IDWriteTextFormat*& f) {
    if (f) { f->Release(); f = nullptr; }
}

} // namespace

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
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP,
        OVERLAY_WND_CLASS,
        L"XboxShareCap Overlay",
        WS_POPUP,
        0, 0, 100, 100,
        nullptr, nullptr, hInst, this);
    if (m_hwnd) m_surf.BindWindow(m_hwnd);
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
    m_fmtTitle    = eng.CreateTextFormat(L"Segoe UI",           S(15.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_fmtClock    = eng.CreateTextFormat(L"Segoe UI",           S(21.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    m_fmtRecPill  = eng.CreateTextFormat(L"Segoe UI",           S(12.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtLabel    = eng.CreateTextFormat(L"Microsoft YaHei UI", S(12.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtVol      = eng.CreateTextFormat(L"Segoe UI",           S(12.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    m_fmtDlgTitle = eng.CreateTextFormat(L"Microsoft YaHei UI", S(17.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_fmtDlgBtn   = eng.CreateTextFormat(L"Microsoft YaHei UI", S(14.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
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

void OverlayWindow::SetForegroundTarget(const ForegroundTargetInfo& target) {
    m_target = target;
}

void OverlayWindow::SetRecordingState(bool recording, ULONGLONG recStartMs) {
    m_isRecording = recording;
    m_recStartMs  = recStartMs;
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
        m_openSpring.Snap(0.0f);
        m_openSpring.velocity = 1.9f;
    }

    m_visible    = true;
    m_closing    = false;
    m_showTickMs = GetTickCount64();
    m_mode       = startMode;
    m_selected   = 0;
    m_confirmSel = 0;
    m_powerSel   = 0;
    m_hoverIdx   = -1;
    m_downIdx    = -1;
    m_volHover   = false;
    m_volDragging = false;

    m_volState = SystemVolumeControl::Query();
    m_volSpring.Snap(m_volState.muted ? 0.0f : m_volState.level);

    m_openSpring.target = 1.0f;
    m_selSpring.Snap(static_cast<float>(m_selected));
    m_confirmSpring.Snap(static_cast<float>(m_confirmSel));
    m_powerSpring.Snap(static_cast<float>(m_powerSel));
    m_modeSpring.Snap(1.0f);
    m_pressSpring.Snap(0.0f);
    for (int i = 0; i < ACT_COUNT; ++i) m_tileFocus[i].Snap(i == m_selected ? 1.0f : 0.0f);
    for (int i = 0; i < PWR_COUNT; ++i) m_powerFocus[i].Snap(i == m_powerSel ? 1.0f : 0.0f);

    Render();
    ShowWindow(m_hwnd, SW_SHOW);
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
    m_openSpring.target = 0.0f;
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

    if (m_closing) {
        moving |= m_openSpring.Step(dt, 0.17f, 0.96f);
        if (m_openSpring.value <= 0.02f) {
            FinishHide();
            return;
        }
    } else {
        // Silky iOS Vision/tvOS spring bounce on open
        moving |= m_openSpring.Step(dt, 0.30f, 0.78f);
    }

    moving |= m_selSpring.Step(dt, 0.19f, 0.80f);
    moving |= m_confirmSpring.Step(dt, 0.18f, 0.82f);
    moving |= m_powerSpring.Step(dt, 0.19f, 0.80f);
    moving |= m_modeSpring.Step(dt, 0.24f, 0.84f);
    moving |= m_pressSpring.Step(dt, 0.14f, 0.85f);
    moving |= m_volSpring.Step(dt, 0.18f, 0.88f);

    for (int i = 0; i < ACT_COUNT; ++i) {
        m_tileFocus[i].target = (m_mode == Mode::MainMenu && (i == m_selected || i == m_hoverIdx)) ? 1.0f : 0.0f;
        moving |= m_tileFocus[i].Step(dt, 0.20f, 0.84f);
    }
    for (int i = 0; i < PWR_COUNT; ++i) {
        m_powerFocus[i].target = (m_mode == Mode::PowerMenu && (i == m_powerSel || i == m_hoverIdx)) ? 1.0f : 0.0f;
        moving |= m_powerFocus[i].Step(dt, 0.20f, 0.84f);
    }

    Render();

    // Keep breathing crimson live dot smooth while recording and HUD is open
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
    SetAnimating(true);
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
    SetAnimating(true);
}

void OverlayWindow::HandleBack() {
    if (!m_visible || m_closing) return;
    EmitHaptic(HapticCue::Tick);
    if (m_mode == Mode::ConfirmShutdown) {
        m_mode = Mode::PowerMenu;
        m_modeSpring.Snap(0.0f);
        m_modeSpring.target = 1.0f;
        m_hoverIdx = -1;
        SetAnimating(true);
        return;
    }
    if (m_mode != Mode::MainMenu) {
        m_mode = Mode::MainMenu;
        m_modeSpring.Snap(0.0f);
        m_modeSpring.target = 1.0f;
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
                SetAnimating(true);
                break;
            case OVNAV_RIGHT:
            case OVNAV_DOWN:
                m_selected = (m_selected + 1) % ACT_COUNT;
                m_selSpring.target = static_cast<float>(m_selected);
                EmitHaptic(HapticCue::Tick);
                SetAnimating(true);
                break;
            case OVNAV_A:
                m_pressSpring.Snap(1.0f);
                m_pressSpring.target = 0.0f;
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
                SetAnimating(true);
                break;
            case OVNAV_RIGHT:
            case OVNAV_DOWN:
                m_powerSel = (m_powerSel + 1) % PWR_COUNT;
                m_powerSpring.target = static_cast<float>(m_powerSel);
                EmitHaptic(HapticCue::Tick);
                SetAnimating(true);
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
                SetAnimating(true);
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

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && m_visible && !m_closing) {
                if (GetTickCount64() - m_showTickMs > 280) {
                    Hide();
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
                    if (m_mode == Mode::MainMenu) {
                        m_selected = hit;
                        m_selSpring.target = static_cast<float>(hit);
                    } else if (m_mode == Mode::PowerMenu) {
                        m_powerSel = hit;
                        m_powerSpring.target = static_cast<float>(hit);
                    } else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
                        m_confirmSel = hit;
                        m_confirmSpring.target = static_cast<float>(hit);
                    }
                }
                SetAnimating(true);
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
                    return 0;
                }
            }
            m_downIdx = HitTestButton(mx, my);
            if (m_downIdx >= 0) {
                m_pressSpring.target = 1.0f;
                SetAnimating(true);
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

    const int bufW = m_surf.Width();
    const int bufH = m_surf.Height();
    const float openP = m_openSpring.value;
    const float alpha = std::max(0.0f, std::min(1.0f, openP * 1.18f));
    if (alpha <= 0.01f) {
        m_surf.EndDraw();
        return;
    }

    const float sc     = 0.93f + 0.07f * openP;
    const float slideY = (1.0f - openP) * -S(14.0f);
    const float cx     = static_cast<float>(bufW) * 0.5f;
    const float cy     = static_cast<float>(bufH) * 0.5f;

    dc->SetTransform(
        D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(cx, cy)) *
        D2D1::Matrix3x2F::Translation(0.0f, slideY));

    const float px = S(OV_PAD);
    const float py = S(OV_PAD);
    const float pw = S(OV_PANEL_W);
    const float ph = S(OV_PANEL_H);
    const float pr = S(26.0f);

    const bool dangerRim = (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown);
    Gfx::DrawGlassPanel(dc, m_surf, px, py, pw, ph, pr, m_scale, dangerRim);

    // ------------------------------------------------------------------------
    // Header: Xbox Icon + Title | Live Recording Pill (when active) | Clock
    // ------------------------------------------------------------------------
    const float headerY = py + S(18.0f);
    const float headerH = S(34.0f);

    if (auto* ico = m_surf.GetAppIcon(m_hInst, Si(24.0f))) {
        const float ix = px + S(22.0f);
        const float iy = headerY + (headerH - S(24.0f)) * 0.5f;
        dc->DrawBitmap(ico, D2D1::RectF(ix, iy, ix + S(24.0f), iy + S(24.0f)), alpha);
    }
    Gfx::DrawTextStr(dc, m_surf, L"XboxShareCap", m_fmtTitle,
                     px + S(54.0f), headerY, S(160.0f), headerH, Theme::WithAlpha(Theme::TextPri, alpha));

    if (m_isRecording) {
        // Subtle frosted crimson live pill (● 00:14) nestled left of the clock
        const float pillW = S(86.0f);
        const float pillH = S(24.0f);
        const float pillX = px + pw - S(178.0f);
        const float pillY = headerY + (headerH - pillH) * 0.5f;
        Gfx::FillRR(dc, m_surf, pillX, pillY, pillW, pillH, pillH * 0.5f, Theme::WithAlpha(Theme::Crimson, 0.16f * alpha));
        Gfx::DrawRR(dc, m_surf, pillX, pillY, pillW, pillH, pillH * 0.5f, Theme::WithAlpha(Theme::Crimson, 0.42f * alpha), S(1.0f));

        const double sec   = static_cast<double>(GetTickCount64() - m_recStartMs) / 1000.0;
        const float breath = 0.5f + 0.5f * static_cast<float>(std::sin(sec * 4.2));
        const float dotX   = pillX + S(14.0f);
        const float dotY   = pillY + pillH * 0.5f;
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), S(6.0f), S(6.0f)),
                        m_surf.Brush(Theme::WithAlpha(Theme::Crimson, (0.14f + 0.24f * breath) * alpha)));
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), S(3.4f), S(3.4f)),
                        m_surf.Brush(Theme::WithAlpha(Theme::Crimson, alpha)));

        Gfx::DrawTextStr(dc, m_surf, FormatElapsedMMSS(m_recStartMs), m_fmtRecPill,
                         pillX + S(22.0f), pillY, pillW - S(28.0f), pillH,
                         Theme::WithAlpha(Theme::TextPri, alpha));
    }

    Gfx::DrawTextStr(dc, m_surf, FormatClockHHMM(), m_fmtClock,
                     px + pw - S(94.0f), headerY, S(72.0f), headerH, Theme::WithAlpha(Theme::TextPri, alpha));

    // Hairline separator
    dc->DrawLine(D2D1::Point2F(px + S(22.0f), py + S(60.0f)),
                 D2D1::Point2F(px + pw - S(22.0f), py + S(60.0f)),
                 m_surf.Brush(Theme::WithAlpha(Theme::Divider, alpha)), S(1.0f));

    const float mFade = std::max(0.0f, std::min(1.0f, m_modeSpring.value)) * alpha;

    // ------------------------------------------------------------------------
    // Mode 0: Main Control Deck (7 Tiles + Apple Control Center Volume Pill)
    // ------------------------------------------------------------------------
    if (m_mode == Mode::MainMenu) {
        const float dockX = px + S(18.0f);
        const float dockY = py + S(70.0f);
        const float dockW = pw - S(36.0f);
        const float dockH = S(92.0f);

        // Unified recessed glass deck behind tiles
        Gfx::FillRR(dc, m_surf, dockX, dockY, dockW, dockH, S(18.0f), Theme::Rgba(255, 255, 255, 0.030f * mFade));
        Gfx::DrawRR(dc, m_surf, dockX, dockY, dockW, dockH, S(18.0f), Theme::Rgba(255, 255, 255, 0.055f * mFade), S(1.0f));

        const float padIn = S(6.0f);
        const float gap   = S(6.0f);
        const float tileW = (dockW - padIn * 2.0f - gap * static_cast<float>(ACT_COUNT - 1)) / static_cast<float>(ACT_COUNT);
        const float tileH = dockH - padIn * 2.0f;
        const float tileY = dockY + padIn;
        const float tileR = S(13.0f);

        for (int i = 0; i < ACT_COUNT; ++i) {
            const float tx = dockX + padIn + i * (tileW + gap);
            m_tileRects[i] = {
                static_cast<LONG>(tx), static_cast<LONG>(tileY),
                static_cast<LONG>(tx + tileW), static_cast<LONG>(tileY + tileH)
            };
        }

        // Subtle crimson persistent badge on Tile #1 when actively recording (even if unselected)
        if (m_isRecording) {
            const float rx = dockX + padIn + static_cast<float>(ACT_RECORD) * (tileW + gap);
            Gfx::FillRR(dc, m_surf, rx, tileY, tileW, tileH, tileR, Theme::WithAlpha(Theme::Crimson, 0.12f * mFade));
            Gfx::DrawRR(dc, m_surf, rx, tileY, tileW, tileH, tileR, Theme::WithAlpha(Theme::Crimson, 0.30f * mFade), S(1.0f));
        }

        // Gliding Pearlescent Frosted-Glass Selection Capsule (ZERO harsh neon box border!)
        {
            const float gx    = dockX + padIn + m_selSpring.value * (tileW + gap);
            const float dip   = m_pressSpring.value * S(2.0f);
            const float bx    = gx + dip * 0.5f;
            const float by    = tileY + dip * 0.5f;
            const float bw    = tileW - dip;
            const float bh    = tileH - dip;

            const bool onRecStop = (m_isRecording && std::fabs(m_selSpring.value - static_cast<float>(ACT_RECORD)) < 0.5f);
            const D2D1_COLOR_F topCol = onRecStop
                ? Theme::Rgba(255, 69, 58, 0.28f * mFade)
                : Theme::Rgba(255, 255, 255, 0.155f * mFade);
            const D2D1_COLOR_F botCol = onRecStop
                ? Theme::Rgba(255, 69, 58, 0.13f * mFade)
                : Theme::Rgba(255, 255, 255, 0.072f * mFade);

            Gfx::FillVertGradRR(dc, bx, by, bw, bh, tileR, topCol, botCol);
            Gfx::DrawRR(dc, m_surf, bx, by, bw, bh, tileR,
                        onRecStop ? Theme::WithAlpha(Theme::Crimson, 0.52f * mFade)
                                  : Theme::Rgba(255, 255, 255, 0.16f * mFade),
                        S(1.0f));
            // Top optical specular highlight
            dc->DrawLine(D2D1::Point2F(bx + tileR * 0.7f, by + S(1.0f)),
                         D2D1::Point2F(bx + bw - tileR * 0.7f, by + S(1.0f)),
                         m_surf.Brush(Theme::Rgba(255, 255, 255, 0.30f * mFade)), S(0.95f));

            // Delicate Apple Emerald micro-bar (22x3px) tucked cleanly at bottom-center (Crimson on StopRec)
            const float barW = S(22.0f);
            const float barH = S(3.0f);
            const float barX = bx + (bw - barW) * 0.5f;
            const float barY = by + bh - S(6.5f);
            Gfx::FillRR(dc, m_surf, barX, barY, barW, barH, barH * 0.5f,
                        Theme::WithAlpha(onRecStop ? Theme::Crimson : Theme::Emerald, 0.95f * mFade));
        }

        // Tile Icons & Clean Labels (NO Alt+F1 / Alt+F9 text!)
        const wchar_t* labels[ACT_COUNT] = {
            L"截图",
            m_isRecording ? L"停止录屏" : L"录屏",
            L"Steam",
            L"文件",
            L"结束游戏",
            L"电源",
            L"关闭"
        };

        for (int i = 0; i < ACT_COUNT; ++i) {
            const float tx  = dockX + padIn + i * (tileW + gap);
            const float foc = std::max(0.0f, std::min(1.0f, m_tileFocus[i].value));
            const bool  dim = (i == ACT_KILL_GAME && !m_target.killable);
            const bool  recActive = (i == ACT_RECORD && m_isRecording);

            D2D1_COLOR_F icCol = recActive
                ? Theme::Crimson
                : (dim ? Theme::TextMuted : Theme::Lerp(Theme::TextSec, Theme::TextPri, foc));
            D2D1_COLOR_F txCol = recActive
                ? Theme::Lerp(Theme::Crimson, Theme::TextPri, foc * 0.55f)
                : (dim ? Theme::TextMuted : Theme::Lerp(Theme::TextSec, Theme::TextPri, foc));
            icCol.a *= mFade;
            txCol.a *= mFade;

            const float icSz = S(22.5f) * (1.0f + 0.06f * foc);
            const float icX  = tx + tileW * 0.5f;
            const float icY  = tileY + S(27.0f) - S(1.2f) * foc;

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
                case ACT_CLOSE_OVERLAY: Gfx::Icons::CloseX         (dc, m_surf, icX, icY, icSz * 0.78f, icCol); break;
            }

            Gfx::DrawTextStr(dc, m_surf, labels[i], m_fmtLabel,
                             tx + S(2.0f), tileY + S(46.0f), tileW - S(4.0f), S(20.0f), txCol);
        }

        // Apple Control Center Volume Pill (pure white track fill — zero neon!)
        const float vpX = px + S(18.0f);
        const float vpY = py + S(178.0f);
        const float vpW = pw - S(36.0f);
        const float vpH = S(40.0f);
        const float vpR = vpH * 0.5f;

        Gfx::FillRR(dc, m_surf, vpX, vpY, vpW, vpH, vpR,
                    Theme::Rgba(255, 255, 255, (m_volHover || m_volDragging ? 0.075f : 0.045f) * mFade));
        Gfx::DrawRR(dc, m_surf, vpX, vpY, vpW, vpH, vpR,
                    Theme::Rgba(255, 255, 255, (m_volHover || m_volDragging ? 0.16f : 0.085f) * mFade), S(1.0f));

        m_volMuteRect = {
            static_cast<LONG>(vpX + S(6.0f)),  static_cast<LONG>(vpY + S(2.0f)),
            static_cast<LONG>(vpX + S(44.0f)), static_cast<LONG>(vpY + vpH - S(2.0f))
        };

        const float dispVol = std::max(0.0f, std::min(1.0f, m_volSpring.value));
        const D2D1_COLOR_F spkCol = m_volState.muted
            ? Theme::WithAlpha(Theme::Crimson, mFade)
            : Theme::WithAlpha(Theme::TextPri, 0.92f * mFade);
        Gfx::Icons::Speaker(dc, m_surf, vpX + S(24.0f), vpY + vpH * 0.5f, S(18.5f),
                            dispVol, m_volState.muted, spkCol);

        const float trX = vpX + S(52.0f);
        const float trW = vpW - S(112.0f);
        const float trH = S(m_volHover || m_volDragging ? 7.5f : 6.0f);
        const float trY = vpY + (vpH - trH) * 0.5f;
        m_volTrackRect = {
            static_cast<LONG>(trX - S(6.0f)),       static_cast<LONG>(vpY),
            static_cast<LONG>(trX + trW + S(6.0f)), static_cast<LONG>(vpY + vpH)
        };

        Gfx::FillRR(dc, m_surf, trX, trY, trW, trH, trH * 0.5f, Theme::Rgba(255, 255, 255, 0.12f * mFade));
        const float fillW = std::max(0.0f, trW * dispVol);
        if (fillW > 1.0f) {
            Gfx::FillRR(dc, m_surf, trX, trY, fillW, trH, trH * 0.5f, Theme::Rgba(255, 255, 255, 0.92f * mFade));
        }
        if (m_volHover || m_volDragging) {
            const float thumbX = trX + fillW;
            const float thumbY = vpY + vpH * 0.5f;
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, thumbY), S(7.0f), S(7.0f)),
                            m_surf.Brush(Theme::Rgba(255, 255, 255, 0.24f * mFade)));
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, thumbY), S(4.6f), S(4.6f)),
                            m_surf.Brush(Theme::Rgba(255, 255, 255, mFade)));
        }

        wchar_t volTxt[16]{};
        if (!m_volState.available)      wcscpy(volTxt, L"--");
        else if (m_volState.muted)      wcscpy(volTxt, L"静音");
        else                            swprintf(volTxt, std::size(volTxt), L"%d%%", static_cast<int>(m_volState.level * 100.0f + 0.5f));
        Gfx::DrawTextStr(dc, m_surf, volTxt, m_fmtVol,
                         vpX + vpW - S(56.0f), vpY, S(40.0f), vpH,
                         Theme::WithAlpha(m_volState.muted ? Theme::Crimson : Theme::TextSec, mFade));
    }
    // ------------------------------------------------------------------------
    // Mode 3: Power Menu (取消 / 睡眠 / 休眠 / 关机)
    // ------------------------------------------------------------------------
    else if (m_mode == Mode::PowerMenu) {
        Gfx::DrawTextStr(dc, m_surf, L"电源选项", m_fmtDlgTitle,
                         px + S(24.0f), py + S(70.0f), pw - S(48.0f), S(30.0f), Theme::WithAlpha(Theme::TextPri, mFade));

        const float dockX = px + S(24.0f);
        const float dockY = py + S(112.0f);
        const float dockW = pw - S(48.0f);
        const float dockH = S(98.0f);
        const float gap   = S(10.0f);
        const float cardW = (dockW - gap * static_cast<float>(PWR_COUNT - 1)) / static_cast<float>(PWR_COUNT);
        const float cardR = S(16.0f);

        for (int i = 0; i < PWR_COUNT; ++i) {
            const float cx0 = dockX + i * (cardW + gap);
            m_powerRects[i] = {
                static_cast<LONG>(cx0), static_cast<LONG>(dockY),
                static_cast<LONG>(cx0 + cardW), static_cast<LONG>(dockY + dockH)
            };
            Gfx::FillRR(dc, m_surf, cx0, dockY, cardW, dockH, cardR, Theme::Rgba(255, 255, 255, 0.036f * mFade));
            Gfx::DrawRR(dc, m_surf, cx0, dockY, cardW, dockH, cardR, Theme::Rgba(255, 255, 255, 0.07f * mFade), S(1.0f));
        }

        // Gliding frosted pill
        const float gx   = dockX + m_powerSpring.value * (cardW + gap);
        const bool isSD  = (m_powerSpring.value > 2.5f);
        Gfx::FillVertGradRR(dc, gx, dockY, cardW, dockH, cardR,
                            isSD ? Theme::Rgba(255, 69, 58, 0.28f * mFade) : Theme::Rgba(255, 255, 255, 0.155f * mFade),
                            isSD ? Theme::Rgba(255, 69, 58, 0.12f * mFade) : Theme::Rgba(255, 255, 255, 0.072f * mFade));
        Gfx::DrawRR(dc, m_surf, gx, dockY, cardW, dockH, cardR,
                    isSD ? Theme::WithAlpha(Theme::Crimson, 0.62f * mFade) : Theme::Rgba(255, 255, 255, 0.18f * mFade), S(1.0f));
        Gfx::FillRR(dc, m_surf, gx + (cardW - S(24.0f)) * 0.5f, dockY + dockH - S(7.5f), S(24.0f), S(3.0f), S(1.5f),
                    Theme::WithAlpha(isSD ? Theme::Crimson : Theme::Emerald, 0.95f * mFade));

        const wchar_t* pLabels[PWR_COUNT] = { L"取消", L"睡眠", L"休眠", L"关机" };
        for (int i = 0; i < PWR_COUNT; ++i) {
            const float cx0 = dockX + i * (cardW + gap);
            const float foc = std::max(0.0f, std::min(1.0f, m_powerFocus[i].value));
            D2D1_COLOR_F col = (i == PWR_SHUTDOWN)
                ? Theme::Lerp(Theme::WithAlpha(Theme::Crimson, 0.85f), Theme::TextPri, foc * 0.4f)
                : Theme::Lerp(Theme::TextSec, Theme::TextPri, foc);
            col.a *= mFade;
            const float icX = cx0 + cardW * 0.5f;
            const float icY = dockY + S(35.0f);
            const float sz  = S(24.0f) * (1.0f + 0.05f * foc);
            switch (i) {
                case PWR_CANCEL:    Gfx::Icons::BackArrow(dc, m_surf, icX, icY, sz, col); break;
                case PWR_SLEEP:     Gfx::Icons::Moon     (dc, m_surf, icX, icY, sz, col); break;
                case PWR_HIBERNATE: Gfx::Icons::Hibernate(dc, m_surf, icX, icY, sz, col); break;
                case PWR_SHUTDOWN:  Gfx::Icons::Power    (dc, m_surf, icX, icY, sz, col); break;
            }
            Gfx::DrawTextStr(dc, m_surf, pLabels[i], m_fmtDlgBtn, cx0, dockY + S(60.0f), cardW, S(24.0f), col);
        }
    }
    // ------------------------------------------------------------------------
    // Mode 1 & 4: Confirm Kill / Confirm Shutdown
    // ------------------------------------------------------------------------
    else if (m_mode == Mode::ConfirmKill || m_mode == Mode::ConfirmShutdown) {
        std::wstring title = (m_mode == Mode::ConfirmKill)
            ? (L"确认结束  " + (!m_target.exeName.empty() ? m_target.exeName : m_target.windowTitle))
            : L"确认关闭电脑？";
        Gfx::DrawTextStr(dc, m_surf, title, m_fmtDlgTitle,
                         px + S(28.0f), py + S(82.0f), pw - S(56.0f), S(34.0f),
                         Theme::WithAlpha(Theme::TextPri, mFade));

        const float btnW = S(186.0f);
        const float btnH = S(48.0f);
        const float gap  = S(18.0f);
        const float startX = px + (pw - (btnW * 2.0f + gap)) * 0.5f;
        const float btnY   = py + S(142.0f);
        const float btnR   = S(14.0f);

        for (int i = 0; i < 2; ++i) {
            const float bx = startX + i * (btnW + gap);
            m_confirmRects[i] = {
                static_cast<LONG>(bx), static_cast<LONG>(btnY),
                static_cast<LONG>(bx + btnW), static_cast<LONG>(btnY + btnH)
            };
            Gfx::FillRR(dc, m_surf, bx, btnY, btnW, btnH, btnR,
                        i == 1 ? Theme::WithAlpha(Theme::Crimson, 0.14f * mFade)
                               : Theme::Rgba(255, 255, 255, 0.055f * mFade));
            Gfx::DrawRR(dc, m_surf, bx, btnY, btnW, btnH, btnR,
                        i == 1 ? Theme::WithAlpha(Theme::Crimson, 0.38f * mFade)
                               : Theme::Rgba(255, 255, 255, 0.09f * mFade), S(1.0f));
        }

        const float gx   = startX + m_confirmSpring.value * (btnW + gap);
        const bool isRed = (m_confirmSpring.value > 0.5f);
        Gfx::FillVertGradRR(dc, gx, btnY, btnW, btnH, btnR,
                            isRed ? Theme::WithAlpha(Theme::Crimson, 0.92f * mFade) : Theme::Rgba(255, 255, 255, 0.18f * mFade),
                            isRed ? Theme::Rgba(212, 46, 38, 0.94f * mFade)         : Theme::Rgba(255, 255, 255, 0.10f * mFade));
        Gfx::DrawRR(dc, m_surf, gx, btnY, btnW, btnH, btnR,
                    isRed ? Theme::Rgba(255, 255, 255, 0.25f * mFade) : Theme::Rgba(255, 255, 255, 0.22f * mFade), S(1.0f));

        const wchar_t* cLabels[2] = { L"取消", m_mode == Mode::ConfirmKill ? L"确认结束" : L"确认关机" };
        for (int i = 0; i < 2; ++i) {
            const float bx = startX + i * (btnW + gap);
            const bool active = (m_confirmSel == i);
            D2D1_COLOR_F tc = active ? Theme::TextPri : (i == 1 ? Theme::Crimson : Theme::TextSec);
            tc.a *= mFade;
            Gfx::DrawTextStr(dc, m_surf, cLabels[i], m_fmtDlgBtn, bx, btnY, btnW, btnH, tc);
        }
    }
    // ------------------------------------------------------------------------
    // Mode 2: Kill Unavailable
    // ------------------------------------------------------------------------
    else {
        Gfx::DrawTextStr(dc, m_surf, L"当前没有可结束的前台游戏", m_fmtDlgTitle,
                         px + S(28.0f), py + S(84.0f), pw - S(56.0f), S(34.0f),
                         Theme::WithAlpha(Theme::TextSec, mFade));
        const float btnW = S(168.0f);
        const float btnH = S(46.0f);
        const float bx   = px + (pw - btnW) * 0.5f;
        const float by   = py + S(142.0f);
        m_confirmRects[0] = {
            static_cast<LONG>(bx), static_cast<LONG>(by),
            static_cast<LONG>(bx + btnW), static_cast<LONG>(by + btnH)
        };
        Gfx::FillVertGradRR(dc, bx, by, btnW, btnH, S(14.0f),
                            Theme::Rgba(255, 255, 255, 0.16f * mFade),
                            Theme::Rgba(255, 255, 255, 0.08f * mFade));
        Gfx::DrawRR(dc, m_surf, bx, by, btnW, btnH, S(14.0f), Theme::Rgba(255, 255, 255, 0.18f * mFade), S(1.0f));
        Gfx::DrawTextStr(dc, m_surf, L"返回", m_fmtDlgBtn, bx, by, btnW, btnH, Theme::WithAlpha(Theme::TextPri, mFade));
    }

    m_surf.EndDraw();
}

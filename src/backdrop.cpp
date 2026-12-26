#include "backdrop.h"

namespace {
constexpr wchar_t BACKDROP_WND_CLASS[] = L"XboxShareCap_GpuBackdropWnd";
constexpr float   MAX_DIM_ALPHA        = 0.36f;
}

bool BackdropWindow::Create(HINSTANCE hInst, std::function<void()> onClickedOutside) {
    m_onClickOutside = std::move(onClickedOutside);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProcStatic;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = BACKDROP_WND_CLASS;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE,
        BACKDROP_WND_CLASS,
        L"XboxShareCap Backdrop",
        WS_POPUP,
        0, 0, 16, 16,
        nullptr, nullptr, hInst, this);
    if (m_hwnd) m_surf.BindWindow(m_hwnd);
    return m_hwnd != nullptr;
}

void BackdropWindow::Destroy() {
    SetAnimating(false);
    m_surf.Release();
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_visible = false;
    m_closing = false;
}

void BackdropWindow::SetAnimating(bool on) {
    if (m_animating == on) return;
    m_animating = on;
    if (on) {
        m_clock.Reset();
        VsyncPacer::Instance().Acquire();
    } else {
        VsyncPacer::Instance().Release();
    }
}

void BackdropWindow::ShowOnMonitor(HMONITOR mon, HWND insertBehind) {
    if (!m_hwnd) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (mon && GetMonitorInfoW(mon, &mi)) area = mi.rcMonitor;

    const int w = area.right - area.left;
    const int h = area.bottom - area.top;
    if (w <= 0 || h <= 0) return;

    if (!m_visible) {
        m_alphaSpring.Snap(0.0f);
    }
    m_visible = true;
    m_closing = false;
    m_alphaSpring.target = MAX_DIM_ALPHA;

    // 4x4 SwapChain scaled via DirectComposition GPU matrix transform uses ~64 bytes VRAM even on 4K!
    m_surf.EnsureSize(4, 4);
    m_surf.SetVisualScale(static_cast<float>(w) / 4.0f, static_cast<float>(h) / 4.0f);
    SetWindowPos(m_hwnd, insertBehind ? insertBehind : HWND_TOPMOST,
                 area.left, area.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    Render();
    SetAnimating(true);
}

void BackdropWindow::Hide() {
    if (!m_hwnd || !m_visible || m_closing) return;
    m_closing            = true;
    m_alphaSpring.target = 0.0f;
    SetAnimating(true);
}

void BackdropWindow::HideImmediate() {
    if (!m_hwnd || !m_visible) return;
    SetAnimating(false);
    m_visible = false;
    m_closing = false;
    m_alphaSpring.Snap(0.0f);
    ShowWindow(m_hwnd, SW_HIDE);
}

void BackdropWindow::StepAnimation() {
    if (!m_animating || !m_visible) return;
    const float dt = m_clock.Tick();
    bool moving = m_alphaSpring.Step(dt, m_closing ? 0.16f : 0.28f, 0.96f);
    if (m_closing && m_alphaSpring.value <= 0.008f) {
        HideImmediate();
        return;
    }
    Render();
    if (!moving && !m_closing) {
        SetAnimating(false);
    }
}

void BackdropWindow::Render() {
    auto* dc = m_surf.BeginDraw();
    if (!dc) return;
    const float a = std::max(0.0f, std::min(0.60f, m_alphaSpring.value));
    dc->Clear(D2D1::ColorF(0.016f, 0.022f, 0.036f, a));
    m_surf.EndDraw();
}

LRESULT CALLBACK BackdropWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    BackdropWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<BackdropWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<BackdropWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT BackdropWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
            if (m_visible && !m_closing && m_onClickOutside) {
                m_onClickOutside();
            }
            return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

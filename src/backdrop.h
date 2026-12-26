#pragma once

#include "common.h"
#include "spring.h"
#include "gpu_ui.h"

#include <functional>

// Full-screen GPU-composited subtle obsidian dimming backdrop behind Overlay / PadCommander.
// Elevates floating glass panels like tvOS / visionOS and absorbs outside mouse clicks cleanly.
class BackdropWindow {
public:
    BackdropWindow() = default;
    ~BackdropWindow() { Destroy(); }

    bool Create(HINSTANCE hInst, std::function<void()> onClickedOutside);
    void Destroy();

    void ShowOnMonitor(HMONITOR mon, HWND insertBehind);
    void Hide();
    void HideImmediate();
    void StepAnimation();

    bool IsAnimating() const { return m_animating; }
    HWND GetHwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void SetAnimating(bool on);
    void Render();

    HWND                  m_hwnd      = nullptr;
    GpuSurface            m_surf;
    AnimClock             m_clock{};
    Spring                m_alphaSpring{};
    bool                  m_visible   = false;
    bool                  m_closing   = false;
    bool                  m_animating = false;
    std::function<void()> m_onClickOutside;
};

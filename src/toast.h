#pragma once

#include "common.h"
#include "spring.h"
#include "gpu_ui.h"

#include <string>

enum class IslandIcon : int {
    EmeraldDot = 0,
    Camera     = 1,
    Recording  = 2,
    Check      = 3,
    Error      = 4,
};

// Authentic iPhone-style Dynamic Island anchored at top-center of the active monitor.
// GPU-accelerated (Direct2D + DirectComposition + VSync 120/144/240Hz) with liquid spring
// width/height morphing, live breathing recording indicator, and zero-obstruction click-through.
class ToastWindow {
public:
    ToastWindow() = default;
    ~ToastWindow() { Destroy(); }

    bool Create(HINSTANCE hInst);
    void Destroy();

    // Show a transient Dynamic Island banner (e.g., "正在截图", "已保存截图", "录屏已保存 · 00:14")
    void ShowBanner(IslandIcon icon, const std::wstring& title, UINT holdMs = 1800);

    // Live Recording Dynamic Island lifecycle:
    // Expands smoothly to "● 正在录屏  00:00", then morphs down to an unobtrusive mini pill "● 00:14"
    void StartRecordingIsland(ULONGLONG recStartMs);
    void StopRecordingIsland(const std::wstring& savedSummary);
    void SetSuppressedByOverlay(bool suppressed);

    void Dismiss();
    void StepAnimation();

    bool IsAnimating() const { return m_animating; }

private:
    enum class State : int {
        Hidden            = 0,
        BannerExpand      = 1,
        BannerHold        = 2,
        RecExpanded       = 3,
        RecMini           = 4,
        Closing           = 5,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float px) const { return px * m_scale; }
    int   Si(float px) const { return static_cast<int>(S(px) + 0.5f); }

    void PositionOnActiveMonitor();
    void EnsureFonts();
    void ReleaseFonts();
    void SetAnimating(bool on);
    void Render();

    HWND               m_hwnd        = nullptr;
    GpuSurface         m_surf;
    UINT               m_dpi         = 96;
    float              m_scale       = 1.0f;
    float              m_fontScale   = 0.0f;

    IDWriteTextFormat* m_fmtTitle    = nullptr;
    IDWriteTextFormat* m_fmtTimer    = nullptr;

    State              m_state       = State::Hidden;
    IslandIcon         m_icon        = IslandIcon::EmeraldDot;
    std::wstring       m_title;
    bool               m_recording   = false;
    bool               m_suppressed  = false;
    ULONGLONG          m_recStartMs  = 0;
    ULONGLONG          m_pulseZeroMs = 0;

    AnimClock          m_clock{};
    Spring             m_openSpring{};  // [0..1] scale/opacity/rise
    Spring             m_wSpring{};     // logical pill width (smooth liquid morph!)
    Spring             m_hSpring{};     // logical pill height
    Spring             m_contentFade{}; // smooth content fade-in
    bool               m_animating   = false;
};

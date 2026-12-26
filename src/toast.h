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
    Gamepad    = 5,
};

// Cyberpunk 2077 Kiroshi Top-HUD Dynamic Island.
// Enlarged chamfered tactical telemetry capsule locked to native 144/240Hz VSync,
// featuring holographic scan sweep, pulsing crimson recording core, cached per-second
// timer formatting, 100% click-through (HTTRANSPARENT), and 5Hz low-power RecMini mode.
class ToastWindow {
public:
    ToastWindow() = default;
    ~ToastWindow() { Destroy(); }

    bool Create(HINSTANCE hInst);
    void Destroy();

    void ShowBanner(IslandIcon icon, const std::wstring& title, UINT holdMs = 2000);
    void StartRecordingIsland(ULONGLONG recStartMs);
    void StopRecordingIsland(const std::wstring& savedSummary);
    void SetSuppressedByOverlay(bool suppressed);

    void Dismiss();
    void StepAnimation();

    bool IsAnimating() const { return m_animating; }

private:
    enum class State : int {
        Hidden       = 0,
        BannerExpand = 1,
        BannerHold   = 2,
        RecExpanded  = 3,
        RecMini      = 4,
        Closing      = 5,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float px) const { return px * m_scale; }
    int   Si(float px) const { return static_cast<int>(S(px) + 0.5f); }

    void PositionOnActiveMonitor();
    void EnsureFonts();
    void ReleaseFonts();
    void SetAnimating(bool on);
    const std::wstring& CachedDurationStr();
    void Render();

    HWND               m_hwnd        = nullptr;
    GpuSurface         m_surf;
    UINT               m_dpi         = 96;
    float              m_scale       = 1.0f;
    float              m_fontScale   = 0.0f;

    IDWriteTextFormat* m_fmtTitle    = nullptr;
    IDWriteTextFormat* m_fmtTimer    = nullptr;
    IDWriteTextFormat* m_fmtTag      = nullptr;

    State              m_state       = State::Hidden;
    IslandIcon         m_icon        = IslandIcon::EmeraldDot;
    std::wstring       m_title;
    bool               m_recording   = false;
    bool               m_suppressed  = false;
    ULONGLONG          m_recStartMs  = 0;
    ULONGLONG          m_pulseZeroMs = 0;

    // Cached duration string (formatted only when integer second changes!)
    uint64_t           m_cachedSec   = UINT64_MAX;
    std::wstring       m_cachedDur   = L"00:00";

    AnimClock          m_clock{};
    Spring             m_openSpring{};
    Spring             m_wSpring{};
    Spring             m_hSpring{};
    Spring             m_contentFade{};
    Spring             m_scanSpring{};  // Holographic light sweep on every pop/morph!
    bool               m_animating   = false;
};

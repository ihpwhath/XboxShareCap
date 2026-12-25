#pragma once

#include "common.h"
#include "spring.h"

#include <string>

enum class ToastKind : int {
    Success = 0,
    Error   = 1,
};

// iOS Dynamic Island-inspired dark floating pill notification (WS_EX_NOACTIVATE).
// Features persistent zero-allocation DIB backbuffer and 120Hz spring entrance/exit.
class ToastWindow {
public:
    ToastWindow() = default;
    ~ToastWindow();

    bool Create(HINSTANCE hInst);
    void Destroy();

    void Show(ToastKind kind, const std::wstring& title);
    void Dismiss();

private:
    enum class Phase : int {
        Hidden  = 0,
        Enter   = 1,
        Hold    = 2,
        Exit    = 3,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * (static_cast<float>(m_dpi) / 96.0f); }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void EnsureBackbuffer(int w, int h);
    void ReleaseBackbuffer();
    void UpdatePositionAndRender();
    void OnAnimTick();

    HWND         m_hwnd        = nullptr;
    UINT         m_dpi         = 96;
    Phase        m_phase       = Phase::Hidden;
    ToastKind    m_kind        = ToastKind::Success;
    std::wstring m_title;
    ULONGLONG    m_holdStartMs = 0;

    // Persistent 32-bit ARGB backbuffer
    HDC          m_memDC       = nullptr;
    HBITMAP      m_hBmp        = nullptr;
    HGDIOBJ      m_oldBmp      = nullptr;
    int          m_bufW        = 0;
    int          m_bufH        = 0;

    AnimClock    m_clock{};
    Spring       m_popSpring{};
    RECT         m_workArea{0, 0, 1920, 1080};
};

#pragma once

#include "common.h"

#include <string>

enum class ToastKind : int {
    Success = 0,
    Error   = 1,
};

// Minimal dark-grey + Xbox-green floating toast notification (WS_EX_NOACTIVATE).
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
        FadeIn  = 1,
        Hold    = 2,
        FadeOut = 3,
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    float S(float logicalPx) const { return logicalPx * (static_cast<float>(m_dpi) / 96.0f); }
    int   Si(float logicalPx) const { return static_cast<int>(S(logicalPx) + 0.5f); }

    void UpdatePositionAndRender();
    void OnAnimTick();

    HWND         m_hwnd         = nullptr;
    UINT         m_dpi          = 96;
    Phase        m_phase        = Phase::Hidden;
    ToastKind    m_kind         = ToastKind::Success;
    std::wstring m_title;
    ULONGLONG    m_phaseStartMs = 0;
    ULONGLONG    m_holdAccumMs  = 0;
    ULONGLONG    m_lastTickMs   = 0;
    float        m_alpha        = 0.0f;
    float        m_slideOffset  = 0.0f;
    RECT         m_workArea{0, 0, 1920, 1080};
};

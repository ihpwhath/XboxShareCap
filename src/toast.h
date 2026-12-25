#pragma once

#include "common.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Gdiplus {
class Bitmap;
}

enum class ToastKind : int {
    Screenshot = 0, // Emerald accent + PNG image thumbnail
    VideoSaved = 1, // Emerald accent + video frame thumbnail + play badge
    Recording  = 2, // Crimson accent + REC dot icon
    Success    = 3, // Emerald accent + check icon
    Error      = 4, // Red/amber accent + alert icon
};

// Sleek dark obsidian rounded floating toast notification rendered with UpdateLayeredWindow
// and WS_EX_NOACTIVATE (never steals focus from fullscreen/borderless games).
// Supports real 16:9 image/video thumbnails, smooth slide+fade animation, hover pause,
// left-click to open the saved file, and right-click to dismiss immediately.
class ToastWindow {
public:
    ToastWindow() = default;
    ~ToastWindow();

    bool Create(HINSTANCE hInst);
    void Destroy();

    // Show screenshot saved toast with real PNG thumbnail (loads into memory without locking file)
    void ShowScreenshotSaved(const std::wstring& title,
                             const std::wstring& subtitle,
                             const std::wstring& pngFilePath);

    // Show MP4 recording saved toast with real captured video frame BGRA thumbnail
    void ShowVideoSaved(const std::wstring& title,
                        const std::wstring& subtitle,
                        const std::wstring& videoFilePath,
                        int thumbW,
                        int thumbH,
                        const std::vector<uint8_t>& thumbBgra,
                        uint64_t durationSecs);

    // Show compact status toast (recording started, error, kill-game result, watchdog recovery)
    void ShowStatus(ToastKind kind,
                    const std::wstring& title,
                    const std::wstring& subtitle,
                    const std::wstring& clickOpenPath = L"");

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

    void ClearThumbnail();
    void LoadThumbFromPng(const std::wstring& pngPath);
    void LoadThumbFromBgra(int w, int h, const std::vector<uint8_t>& bgra);
    void BeginShow(ToastKind kind,
                   const std::wstring& title,
                   const std::wstring& subtitle,
                   const std::wstring& openPath,
                   uint64_t durationSecs);
    void UpdatePositionAndRender();
    void OnAnimTick();

    HWND             m_hwnd         = nullptr;
    UINT             m_dpi          = 96;
    Phase            m_phase        = Phase::Hidden;
    ToastKind        m_kind         = ToastKind::Success;
    std::wstring     m_title;
    std::wstring     m_subtitle;
    std::wstring     m_openPath;
    uint64_t         m_videoDurSecs = 0;
    Gdiplus::Bitmap* m_thumbBmp     = nullptr;

    ULONGLONG        m_phaseStartMs = 0;
    ULONGLONG        m_holdAccumMs  = 0;
    ULONGLONG        m_lastTickMs   = 0;
    float            m_alpha        = 0.0f;
    float            m_slideOffset  = 0.0f; // vertical slide-up offset in logical px
    float            m_progress     = 1.0f; // 1.0 -> 0.0 remaining hold bar
    bool             m_hovered      = false;
    bool             m_tracking     = false;
    RECT             m_workArea{0, 0, 1920, 1080};
};

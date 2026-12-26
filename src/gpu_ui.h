#pragma once

#include "common.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dcomp.h>

#include <atomic>
#include <cwctype>
#include <string>
#include <thread>

#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif

// ============================================================================
// Apple Obsidian Glass + Emerald Jewel Design Tokens (Direct2D sRGB floats)
// ============================================================================
namespace Theme {

inline constexpr D2D1_COLOR_F Rgba(float r, float g, float b, float a = 1.0f) {
    return { r / 255.0f, g / 255.0f, b / 255.0f, a };
}

inline D2D1_COLOR_F Lerp(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t,
    };
}

inline D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) {
    c.a = a;
    return c;
}

// Surfaces — Cool-Neutral Obsidian Glass
inline constexpr D2D1_COLOR_F ObsidianTop  = Rgba( 28,  31,  38, 0.96f);
inline constexpr D2D1_COLOR_F ObsidianBot  = Rgba( 15,  17,  22, 0.97f);
inline constexpr D2D1_COLOR_F CardFill     = Rgba(255, 255, 255, 0.045f);
inline constexpr D2D1_COLOR_F CardHover    = Rgba(255, 255, 255, 0.085f);
inline constexpr D2D1_COLOR_F CardBorder   = Rgba(255, 255, 255, 0.085f);
inline constexpr D2D1_COLOR_F CardRimTop   = Rgba(255, 255, 255, 0.145f);
inline constexpr D2D1_COLOR_F PanelRimTop  = Rgba(255, 255, 255, 0.22f);
inline constexpr D2D1_COLOR_F PanelRimBot  = Rgba(255, 255, 255, 0.055f);
inline constexpr D2D1_COLOR_F PanelShadow  = Rgba(  0,   0,   0, 0.72f);
inline constexpr D2D1_COLOR_F Divider      = Rgba(255, 255, 255, 0.065f);
inline constexpr D2D1_COLOR_F TrackBg      = Rgba(255, 255, 255, 0.10f);
inline constexpr D2D1_COLOR_F SwitchOff    = Rgba(255, 255, 255, 0.16f);

// Apple Dark System Accents (Refined Emerald + Coral Crimson)
inline constexpr D2D1_COLOR_F Emerald      = Rgba( 48, 209,  88, 1.00f); // Apple #30D158
inline constexpr D2D1_COLOR_F EmeraldDeep  = Rgba( 28, 168,  66, 1.00f);
inline constexpr D2D1_COLOR_F EmeraldTop   = Rgba( 44, 194,  82, 1.00f);
inline constexpr D2D1_COLOR_F EmeraldTile  = Rgba( 34,  50,  42, 0.96f);
inline constexpr D2D1_COLOR_F EmeraldTile2 = Rgba( 24,  38,  31, 0.96f);
inline constexpr D2D1_COLOR_F EmeraldGlow  = Rgba( 48, 209,  88, 0.22f);
inline constexpr D2D1_COLOR_F EmeraldBadge = Rgba( 48, 209,  88, 0.15f);

inline constexpr D2D1_COLOR_F Crimson      = Rgba(255,  69,  58, 1.00f); // Apple #FF453A
inline constexpr D2D1_COLOR_F CrimsonGlass = Rgba( 62,  24,  26, 0.94f);
inline constexpr D2D1_COLOR_F CrimsonGlow  = Rgba(255,  69,  58, 0.24f);

// Crisp Optical Typography
inline constexpr D2D1_COLOR_F TextPri      = Rgba(245, 245, 247, 1.00f); // Apple #F5F5F7
inline constexpr D2D1_COLOR_F TextSec      = Rgba(158, 162, 172, 1.00f);
inline constexpr D2D1_COLOR_F TextMuted    = Rgba(104, 108, 118, 1.00f);

} // namespace Theme

// ============================================================================
// Process-Wide Shared Direct3D 11 + Direct2D 1.1 + DirectWrite + DirectComposition
// ============================================================================
class GpuEngine {
public:
    static GpuEngine& Instance();

    bool Initialize();
    void Shutdown();
    bool RecoverDeviceLost();

    bool IsReady() const { return m_d2dDevice && m_dcompDevice && m_dwriteFactory; }
    uint32_t Generation() const { return m_generation; }

    ID3D11Device*        D3DDevice()   const { return m_d3dDevice; }
    IDXGIFactory2*       DxgiFactory() const { return m_dxgiFactory; }
    ID2D1Factory1*       D2DFactory()  const { return m_d2dFactory; }
    ID2D1Device*         D2DDevice()   const { return m_d2dDevice; }
    IDCompositionDevice* DCompDevice() const { return m_dcompDevice; }
    IDWriteFactory*      DWrite()      const { return m_dwriteFactory; }
    ID2D1StrokeStyle*    RoundStroke() const { return m_roundStroke; }

    // Create a cached GPU text format (Segoe UI for crisp digits/Latin, Microsoft YaHei UI for CJK)
    IDWriteTextFormat* CreateTextFormat(const wchar_t* family, float pxSize,
                                        DWRITE_FONT_WEIGHT weight,
                                        DWRITE_TEXT_ALIGNMENT hAlign,
                                        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                        bool ellipsis = true);

    // Cached DPI queries & natural numeric comparator
    static UINT GetMonitorDpi(HMONITOR mon);
    static UINT GetWindowDpi(HWND hwnd);
    static int  NaturalCompareW(const wchar_t* a, const wchar_t* b);

private:
    GpuEngine() = default;
    void ReleaseAll();

    ID3D11Device*        m_d3dDevice     = nullptr;
    ID3D11DeviceContext* m_d3dCtx        = nullptr;
    IDXGIFactory2*       m_dxgiFactory   = nullptr;
    ID2D1Factory1*       m_d2dFactory    = nullptr;
    ID2D1Device*         m_d2dDevice     = nullptr;
    IDCompositionDevice* m_dcompDevice   = nullptr;
    IDWriteFactory*      m_dwriteFactory = nullptr;
    ID2D1StrokeStyle1*   m_roundStroke   = nullptr;
    uint32_t             m_generation    = 0;
};

// ============================================================================
// Hardware VSync Animation Pacer (iPhone ProMotion CADisplayLink equivalent)
// Blocks on DwmFlush() ONLY while active (60/120/144/240Hz); 0.00% CPU idle.
// ============================================================================
class VsyncPacer {
public:
    static VsyncPacer& Instance();

    void Start(HWND hostWnd);
    void Stop();

    void Acquire();
    void Release();
    void AckFrame();

private:
    VsyncPacer() = default;
    void ThreadLoop();

    HWND              m_hostWnd     = nullptr;
    HANDLE            m_activeEvent = nullptr;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_pending{false};
    std::atomic<int>  m_refCount{0};
    std::thread       m_thread;
};

// ============================================================================
// Per-Window Hardware-Accelerated DirectComposition + Direct2D Surface
// Zero-copy GPU Flip-Model SwapChain with Premultiplied Alpha & Cached Brush/Icon
// ============================================================================
class GpuSurface {
public:
    GpuSurface() = default;
    ~GpuSurface() { Release(); }

    void BindWindow(HWND hwnd) { m_hwnd = hwnd; }
    bool Attach(HWND hwnd, int width, int height);
    bool EnsureSize(int width, int height);
    void SetVisualScale(float sx, float sy);
    void Release();

    // Begins GPU drawing (returns nullptr if device unavailable)
    ID2D1DeviceContext* BeginDraw();
    // Commits Direct2D + Presents Flip-Model SwapChain (handles device-lost cleanly)
    void EndDraw();

    ID2D1SolidColorBrush* Brush(const D2D1_COLOR_F& col);
    ID2D1Bitmap*          GetAppIcon(HINSTANCE hInst, int pxSize);

    int Width()  const { return m_w; }
    int Height() const { return m_h; }

private:
    bool RebuildTargetBitmap();
    void ApplyVisualScale();

    HWND                  m_hwnd      = nullptr;
    int                   m_w         = 0;
    int                   m_h         = 0;
    float                 m_scaleX    = 1.0f;
    float                 m_scaleY    = 1.0f;
    uint32_t              m_gen       = 0;
    IDXGISwapChain1*      m_swapChain = nullptr;
    IDCompositionTarget*  m_compTgt   = nullptr;
    IDCompositionVisual*  m_compVis   = nullptr;
    ID2D1DeviceContext*   m_dc        = nullptr;
    ID2D1Bitmap1*         m_targetBmp = nullptr;
    ID2D1SolidColorBrush* m_brush     = nullptr;
    ID2D1Bitmap*          m_iconBmp   = nullptr;
    int                   m_iconPx    = 0;
};

// ============================================================================
// Shared Apple-Grade GPU Drawing Primitives & SF-Symbols Vector Icons
// ============================================================================
namespace Gfx {

void FillRR(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r, const D2D1_COLOR_F& col);
void DrawRR(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r, const D2D1_COLOR_F& col, float strokeW = 1.0f);
void FillVertGradRR(ID2D1DeviceContext* dc, float x, float y, float w, float h, float r, const D2D1_COLOR_F& cTop, const D2D1_COLOR_F& cBot);
void DrawTextStr(ID2D1DeviceContext* dc, GpuSurface& s, const std::wstring& txt, IDWriteTextFormat* fmt,
                 float x, float y, float w, float h, const D2D1_COLOR_F& col);

// Signature Apple Obsidian Glass floating panel (feathered shadow + vertical obsidian gradient +
// radial top studio dome light + dark grounding hairline + specular optical rim).
void DrawGlassPanel(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r,
                    float scale, bool dangerRim = false);

// Inset elevated dark glass card with top specular bevel
void DrawGlassCard(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r,
                   const D2D1_COLOR_F& borderCol, float borderW = 1.0f);

// Apple iOS UISwitch with velocity-driven tactile pill stretch & contact shadow
void DrawIosSwitch(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                   float t, float velocity, bool pressed);

// Crisp SF-Symbols-grade GPU Vector Icons (consistent optical stroke & round caps)
namespace Icons {
    void Camera         (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Record         (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void StopRecord     (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void SteamBigPicture(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void DualPane       (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void KillGame       (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Power          (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Moon           (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Hibernate      (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void BackArrow      (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void CloseX         (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void MinimizeDash   (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Speaker        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, float level, bool muted, const D2D1_COLOR_F& col);
    void Gamepad        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Drive          (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Folder         (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void PlayExe        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void FileDoc        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void ShieldPause    (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Bolt           (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Bell           (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void HapticWaves    (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Sliders        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void ChevronRight   (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void ChevronLeft    (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
}

} // namespace Gfx

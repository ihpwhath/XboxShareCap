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
// Cyberpunk 2077 — Night City / Kiroshi Optics Design Tokens (Direct2D sRGB)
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

// Surfaces — Deep Night City Crimson-Obsidian Void
inline constexpr D2D1_COLOR_F CyberBgTop   = Rgba( 24,  10,  16, 0.965f);
inline constexpr D2D1_COLOR_F CyberBgBot   = Rgba(  9,   6,  11, 0.985f);
inline constexpr D2D1_COLOR_F SlotFill     = Rgba( 28,  13,  20, 0.88f);
inline constexpr D2D1_COLOR_F SlotHover    = Rgba( 44,  19,  30, 0.92f);
inline constexpr D2D1_COLOR_F CardDark     = Rgba( 16,   8,  13, 0.92f);
inline constexpr D2D1_COLOR_F CardCyanTint = Rgba(  9,  24,  30, 0.92f);
inline constexpr D2D1_COLOR_F CardRedTint  = Rgba( 46,  12,  20, 0.92f);
inline constexpr D2D1_COLOR_F Divider      = Rgba(255,  52,  78, 0.22f);
inline constexpr D2D1_COLOR_F DividerCyan  = Rgba(  0, 240, 255, 0.24f);
inline constexpr D2D1_COLOR_F TrackBg      = Rgba(255, 255, 255, 0.085f);

// Signature Cyberpunk 2077 Chromatic Triad
inline constexpr D2D1_COLOR_F CyberRed     = Rgba(255,  52,  78, 1.00f); // #FF344E CP2077 Coral Crimson
inline constexpr D2D1_COLOR_F CyberRedDeep = Rgba(185,  24,  48, 1.00f);
inline constexpr D2D1_COLOR_F CyberYellow  = Rgba(252, 238,  10, 1.00f); // #FCEE0A Night City Electric Yellow
inline constexpr D2D1_COLOR_F CyberYelDeep = Rgba(222, 206,   4, 1.00f);
inline constexpr D2D1_COLOR_F CyberCyan    = Rgba(  0, 240, 255, 1.00f); // #00F0FF Kiroshi Cyan
inline constexpr D2D1_COLOR_F CyberCyanDim = Rgba(  0, 180, 205, 1.00f);
inline constexpr D2D1_COLOR_F CyberInk     = Rgba( 10,   7,  12, 1.00f); // Razor black text/icon on Yellow

// Compatibility aliases for shared callers
inline constexpr D2D1_COLOR_F Emerald      = CyberCyan;
inline constexpr D2D1_COLOR_F Crimson      = CyberRed;

// High-Contrast Tactical Typography
inline constexpr D2D1_COLOR_F TextPri      = Rgba(244, 238, 232, 1.00f);
inline constexpr D2D1_COLOR_F TextSec      = Rgba(178, 138, 150, 1.00f);
inline constexpr D2D1_COLOR_F TextMuted    = Rgba(116,  86,  98, 1.00f);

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

    IDWriteTextFormat* CreateTextFormat(const wchar_t* family, float pxSize,
                                        DWRITE_FONT_WEIGHT weight,
                                        DWRITE_TEXT_ALIGNMENT hAlign,
                                        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                        bool ellipsis = true);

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
// Hardware VSync Animation Pacer (Native DwmFlush — 60/120/144/240Hz, 0% idle)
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
// ============================================================================
class GpuSurface {
public:
    GpuSurface() = default;
    ~GpuSurface() { Release(); }

    void BindWindow(HWND hwnd) { m_hwnd = hwnd; }
    bool Attach(HWND hwnd, int width, int height);
    bool EnsureSize(int width, int height);
    void SetVisualScale(float sx, float sy);
    // v6.3.7: compositor-driven enter/exit (DirectComposition keyframe
    // animations on opacity / offset / scale). The caller renders one
    // static frame; DWM interpolates on the compositor, so the UI thread
    // does zero per-frame redraw during the transition.
    bool AnimateEnterExit(bool entering, float centerX, float centerY, float slideY);
    void ResetVisualTransform();
    void Release();

    ID2D1DeviceContext* BeginDraw();
    void EndDraw();

    ID2D1SolidColorBrush*  Brush(const D2D1_COLOR_F& col);
    ID2D1BitmapBrush*      ScanlineBrush();
    ID2D1PathGeometry*     GetPanelGeo(float x, float y, float w, float h, float cut);
    ID2D1Bitmap*           GetAppIcon(HINSTANCE hInst, int pxSize);
    // Converts any Win32 HICON (e.g. .lnk / .exe Shell icon) into a premultiplied GPU ID2D1Bitmap*
    // Caller owns and must Release() the returned ID2D1Bitmap*.
    ID2D1Bitmap*           CreateBitmapFromHIcon(HICON hIcon);

    int      Width()      const { return m_w; }
    int      Height()     const { return m_h; }
    uint32_t Generation() const { return m_gen; }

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
    ID2D1Bitmap*          m_scanBmp   = nullptr;
    ID2D1BitmapBrush*     m_scanBrush = nullptr;
    ID2D1PathGeometry*    m_panelGeo  = nullptr;
    float                 m_pgX = 0, m_pgY = 0, m_pgW = 0, m_pgH = 0, m_pgCut = 0;
    ID2D1Bitmap*          m_iconBmp   = nullptr;
    int                   m_iconPx    = 0;
};

// ============================================================================
// Cyberpunk 2077 Chamfered Armor Primitives & Tactical Vector Icons
// ============================================================================
namespace Gfx {

// Rounded helpers (kept for micro elements / ellipses)
void FillRR(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r, const D2D1_COLOR_F& col);
void DrawRR(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r, const D2D1_COLOR_F& col, float strokeW = 1.0f);

// Core 2077 45-degree Asymmetric Chamfered Polygon primitives
ID2D1PathGeometry* CreateChamferGeo(float x, float y, float w, float h, float tl, float tr, float br, float bl);
void FillChamfer(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                 float tl, float tr, float br, float bl, const D2D1_COLOR_F& col);
void DrawChamfer(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                 float tl, float tr, float br, float bl, const D2D1_COLOR_F& col, float strokeW = 1.2f);
void FillVertGradChamfer(ID2D1DeviceContext* dc, float x, float y, float w, float h,
                         float tl, float tr, float br, float bl,
                         const D2D1_COLOR_F& cTop, const D2D1_COLOR_F& cBot);

// Diagonal industrial hazard stripes (///), clipped to target rectangle
void DrawHazardStripes(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                       float stripeW, float gapW, const D2D1_COLOR_F& col);

void DrawTextStr(ID2D1DeviceContext* dc, GpuSurface& s, const std::wstring& txt, IDWriteTextFormat* fmt,
                 float x, float y, float w, float h, const D2D1_COLOR_F& col);

// Signature Cyberpunk 2077 Kiroshi HUD Chassis:
// Chamfered drop shadow + crimson-obsidian gradient + subtle dual-neon radial bleed +
// GPU scanlines + outer chamfer border + glowing L-rails + floating targeting corner ticks +
// stepped top telemetry tab + 144Hz holographic scan sweep beam.
void DrawCyberPanel(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                    float cut, float scale, float alpha,
                    const D2D1_COLOR_F& primaryAccent,
                    const D2D1_COLOR_F& secondaryAccent,
                    const wchar_t* tabTag = nullptr,
                    IDWriteTextFormat* tabFmt = nullptr,
                    bool dangerHazard = false,
                    float scanProgress = 1.0f);

// Chamfered armored inset card with glowing corner rail
void DrawCyberCard(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                   float cut, const D2D1_COLOR_F& fillCol, const D2D1_COLOR_F& borderCol,
                   float borderW = 1.0f);

// Cyberpunk 2077 Armored Chamfered Toggle Switch (Cyan ON / Crimson-Wireframe OFF)
void DrawCyberSwitch(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                     float t, float velocity, bool pressed, float alpha = 1.0f);

// Crisp Vector Tactical Icons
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
    void StartMenu      (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void PlayExe        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void FileDoc        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Bolt           (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Bell           (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void HapticWaves    (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void Sliders        (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void ChevronRight   (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
    void ChevronLeft    (ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col);
}

} // namespace Gfx

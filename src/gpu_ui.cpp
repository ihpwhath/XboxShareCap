#include "gpu_ui.h"

#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

template <typename T>
inline void SafeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

constexpr float kPi = 3.14159265358979323846f;

void AddArcPath(ID2D1GeometrySink* sink, float cx, float cy, float r, float startDeg, float sweepDeg, bool first) {
    const float a0 = startDeg * (kPi / 180.0f);
    const float a1 = (startDeg + sweepDeg) * (kPi / 180.0f);
    D2D1_POINT_2F p0{ cx + std::cos(a0) * r, cy + std::sin(a0) * r };
    D2D1_POINT_2F p1{ cx + std::cos(a1) * r, cy + std::sin(a1) * r };
    if (first) sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT seg{};
    seg.point          = p1;
    seg.size           = D2D1::SizeF(r, r);
    seg.rotationAngle  = 0.0f;
    seg.sweepDirection = (sweepDeg >= 0.0f) ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
    seg.arcSize        = (std::fabs(sweepDeg) > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
    sink->AddArc(seg);
}

void StrokeArc(ID2D1DeviceContext* dc, ID2D1Brush* b, float cx, float cy, float r,
               float startDeg, float sweepDeg, float strokeW) {
    ID2D1Factory1* fac = GpuEngine::Instance().D2DFactory();
    if (!fac) return;
    ID2D1PathGeometry* path = nullptr;
    if (FAILED(fac->CreatePathGeometry(&path)) || !path) return;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink)) && sink) {
        AddArcPath(sink, cx, cy, r, startDeg, sweepDeg, true);
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        sink->Release();
        dc->DrawGeometry(path, b, strokeW, GpuEngine::Instance().RoundStroke());
    }
    path->Release();
}

} // namespace

// ============================================================================
// GpuEngine
// ============================================================================
GpuEngine& GpuEngine::Instance() {
    static GpuEngine s_inst;
    return s_inst;
}

bool GpuEngine::Initialize() {
    if (IsReady()) return true;
    ReleaseAll();

    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
    };

    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
        &m_d3dDevice, nullptr, &m_d3dCtx);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
            &m_d3dDevice, nullptr, &m_d3dCtx);
    }
    if (FAILED(hr) || !m_d3dDevice) { ReleaseAll(); return false; }

    IDXGIDevice* dxgiDev = nullptr;
    hr = m_d3dDevice->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev));
    if (FAILED(hr) || !dxgiDev) { ReleaseAll(); return false; }

    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
        adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&m_dxgiFactory));
        adapter->Release();
    }

    D2D1_FACTORY_OPTIONS opts{};
    hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        __uuidof(ID2D1Factory1),
        &opts,
        reinterpret_cast<void**>(&m_d2dFactory));

    if (SUCCEEDED(hr) && m_d2dFactory) {
        hr = m_d2dFactory->CreateDevice(dxgiDev, &m_d2dDevice);
        D2D1_STROKE_STYLE_PROPERTIES1 sp{};
        sp.startCap  = D2D1_CAP_STYLE_ROUND;
        sp.endCap    = D2D1_CAP_STYLE_ROUND;
        sp.dashCap   = D2D1_CAP_STYLE_ROUND;
        sp.lineJoin  = D2D1_LINE_JOIN_ROUND;
        sp.miterLimit = 4.0f;
        m_d2dFactory->CreateStrokeStyle(sp, nullptr, 0, &m_roundStroke);
    }

    if (SUCCEEDED(hr)) {
        hr = DCompositionCreateDevice(dxgiDev, __uuidof(IDCompositionDevice),
                                      reinterpret_cast<void**>(&m_dcompDevice));
    }
    dxgiDev->Release();

    if (SUCCEEDED(hr)) {
        hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(&m_dwriteFactory));
    }

    if (FAILED(hr) || !IsReady() || !m_dxgiFactory) {
        ReleaseAll();
        return false;
    }

    ++m_generation;
    return true;
}

bool GpuEngine::RecoverDeviceLost() {
    ReleaseAll();
    return Initialize();
}

void GpuEngine::Shutdown() {
    ReleaseAll();
}

void GpuEngine::ReleaseAll() {
    SafeRelease(m_roundStroke);
    SafeRelease(m_dwriteFactory);
    SafeRelease(m_dcompDevice);
    SafeRelease(m_d2dDevice);
    SafeRelease(m_d2dFactory);
    SafeRelease(m_dxgiFactory);
    SafeRelease(m_d3dCtx);
    SafeRelease(m_d3dDevice);
}

IDWriteTextFormat* GpuEngine::CreateTextFormat(const wchar_t* family, float pxSize,
                                               DWRITE_FONT_WEIGHT weight,
                                               DWRITE_TEXT_ALIGNMENT hAlign,
                                               DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                                               bool ellipsis) {
    if (!m_dwriteFactory) return nullptr;
    IDWriteTextFormat* fmt = nullptr;
    if (FAILED(m_dwriteFactory->CreateTextFormat(
            family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            std::max(8.0f, pxSize), L"zh-CN", &fmt)) || !fmt) {
        return nullptr;
    }
    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (ellipsis) {
        IDWriteInlineObject* trimSign = nullptr;
        if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(fmt, &trimSign)) && trimSign) {
            DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            fmt->SetTrimming(&trim, trimSign);
            trimSign->Release();
        }
    }
    return fmt;
}

UINT GpuEngine::GetMonitorDpi(HMONITOR mon) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static GetDpiForMonitorFn s_fn = []() -> GetDpiForMonitorFn {
        HMODULE h = LoadLibraryW(L"shcore.dll");
        return h ? reinterpret_cast<GetDpiForMonitorFn>(
            reinterpret_cast<void*>(GetProcAddress(h, "GetDpiForMonitor"))) : nullptr;
    }();
    if (s_fn && mon) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(s_fn(mon, 0, &dx, &dy)) && dx >= 72) return dx;
    }
    HDC hdc = GetDC(nullptr);
    UINT d = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return d >= 72 ? d : 96;
}

UINT GpuEngine::GetWindowDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static GetDpiForWindowFn s_fn = []() -> GetDpiForWindowFn {
        HMODULE h = GetModuleHandleW(L"user32.dll");
        return h ? reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(h, "GetDpiForWindow"))) : nullptr;
    }();
    if (s_fn && hwnd) {
        UINT d = s_fn(hwnd);
        if (d >= 72) return d;
    }
    HDC hdc = GetDC(hwnd);
    UINT d = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return d >= 72 ? d : 96;
}

int GpuEngine::NaturalCompareW(const wchar_t* a, const wchar_t* b) {
    while (*a && *b) {
        const bool da = (*a >= L'0' && *a <= L'9');
        const bool db = (*b >= L'0' && *b <= L'9');
        if (da && db) {
            const wchar_t* aStart = a;
            const wchar_t* bStart = b;
            while (*a == L'0') ++a;
            while (*b == L'0') ++b;
            const wchar_t* aDig = a;
            const wchar_t* bDig = b;
            while (*a >= L'0' && *a <= L'9') ++a;
            while (*b >= L'0' && *b <= L'9') ++b;
            const ptrdiff_t aLen = a - aDig;
            const ptrdiff_t bLen = b - bDig;
            if (aLen != bLen) return (aLen < bLen) ? -1 : 1;
            for (ptrdiff_t i = 0; i < aLen; ++i) {
                if (aDig[i] != bDig[i]) return (aDig[i] < bDig[i]) ? -1 : 1;
            }
            const ptrdiff_t aZ = aDig - aStart;
            const ptrdiff_t bZ = bDig - bStart;
            if (aZ != bZ) return (aZ < bZ) ? -1 : 1;
        } else {
            const wint_t ca = towlower(*a);
            const wint_t cb = towlower(*b);
            if (ca != cb) return (ca < cb) ? -1 : 1;
            ++a; ++b;
        }
    }
    if (*a == *b) return 0;
    return (*a == L'\0') ? -1 : 1;
}

// ============================================================================
// VsyncPacer — Native DwmFlush Hardware VSync Loop (0% CPU when idle!)
// ============================================================================
VsyncPacer& VsyncPacer::Instance() {
    static VsyncPacer s_inst;
    return s_inst;
}

void VsyncPacer::Start(HWND hostWnd) {
    if (m_activeEvent) return;
    m_hostWnd     = hostWnd;
    m_stop        = false;
    m_pending     = false;
    m_refCount    = 0;
    m_activeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread      = std::thread([this]() { ThreadLoop(); });
}

void VsyncPacer::Stop() {
    if (!m_activeEvent) return;
    m_stop = true;
    SetEvent(m_activeEvent);
    if (m_thread.joinable()) m_thread.join();
    CloseHandle(m_activeEvent);
    m_activeEvent = nullptr;
    m_hostWnd     = nullptr;
}

void VsyncPacer::Acquire() {
    if (!m_activeEvent) return;
    if (m_refCount.fetch_add(1) == 0) {
        SetEvent(m_activeEvent);
    }
}

void VsyncPacer::Release() {
    if (!m_activeEvent) return;
    int prev = m_refCount.fetch_sub(1);
    if (prev <= 1) {
        if (prev < 1) m_refCount.store(0);
        ResetEvent(m_activeEvent);
    }
}

void VsyncPacer::AckFrame() {
    m_pending.store(false);
}

void VsyncPacer::ThreadLoop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (!m_stop.load()) {
        WaitForSingleObject(m_activeEvent, INFINITE);
        if (m_stop.load()) break;

        HRESULT hr = DwmFlush();
        if (FAILED(hr)) {
            Sleep(8);
        }
        if (m_stop.load() || m_refCount.load() <= 0) continue;

        if (!m_pending.exchange(true)) {
            if (m_hostWnd && IsWindow(m_hostWnd)) {
                PostMessageW(m_hostWnd, WM_APP_VSYNC, 0, 0);
            } else {
                m_pending.store(false);
            }
        }
    }
}

// ============================================================================
// GpuSurface — Zero-Copy Flip-Model DirectComposition SwapChain per Window
// ============================================================================
bool GpuSurface::Attach(HWND hwnd, int width, int height) {
    Release();
    auto& eng = GpuEngine::Instance();
    if (!eng.IsReady() && !eng.Initialize()) return false;
    if (!hwnd || width <= 0 || height <= 0) return false;

    m_hwnd = hwnd;
    m_w    = width;
    m_h    = height;
    m_gen  = eng.Generation();

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width              = static_cast<UINT>(width);
    desc.Height             = static_cast<UINT>(height);
    desc.Format             = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count   = 1;
    desc.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount        = 2;
    desc.Scaling            = DXGI_SCALING_STRETCH;
    desc.SwapEffect         = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode          = DXGI_ALPHA_MODE_PREMULTIPLIED;

    HRESULT hr = eng.DxgiFactory()->CreateSwapChainForComposition(
        eng.D3DDevice(), &desc, nullptr, &m_swapChain);
    if (FAILED(hr) || !m_swapChain) { Release(); return false; }

    hr = eng.DCompDevice()->CreateTargetForHwnd(hwnd, TRUE, &m_compTgt);
    if (SUCCEEDED(hr)) hr = eng.DCompDevice()->CreateVisual(&m_compVis);
    if (SUCCEEDED(hr)) hr = m_compVis->SetContent(m_swapChain);
    if (SUCCEEDED(hr)) hr = m_compTgt->SetRoot(m_compVis);
    if (SUCCEEDED(hr)) ApplyVisualScale();
    if (SUCCEEDED(hr)) hr = eng.DCompDevice()->Commit();
    if (FAILED(hr)) { Release(); return false; }

    hr = eng.D2DDevice()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_dc);
    if (FAILED(hr) || !m_dc) { Release(); return false; }

    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    m_dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    hr = m_dc->CreateSolidColorBrush(Theme::TextPri, &m_brush);
    if (FAILED(hr) || !RebuildTargetBitmap()) { Release(); return false; }
    return true;
}

void GpuSurface::ApplyVisualScale() {
    if (!m_compVis) return;
    if (std::fabs(m_scaleX - 1.0f) < 0.0001f && std::fabs(m_scaleY - 1.0f) < 0.0001f) return;
    D2D_MATRIX_3X2_F mat{};
    mat._11 = m_scaleX;
    mat._22 = m_scaleY;
    m_compVis->SetTransform(mat);
}

void GpuSurface::SetVisualScale(float sx, float sy) {
    m_scaleX = std::max(0.01f, sx);
    m_scaleY = std::max(0.01f, sy);
    if (m_compVis) {
        D2D_MATRIX_3X2_F mat{};
        mat._11 = m_scaleX;
        mat._22 = m_scaleY;
        m_compVis->SetTransform(mat);
        if (auto* dc = GpuEngine::Instance().DCompDevice()) {
            dc->Commit();
        }
    }
}

bool GpuSurface::RebuildTargetBitmap() {
    SafeRelease(m_targetBmp);
    if (!m_dc || !m_swapChain) return false;
    IDXGISurface* surf = nullptr;
    HRESULT hr = m_swapChain->GetBuffer(0, __uuidof(IDXGISurface), reinterpret_cast<void**>(&surf));
    if (FAILED(hr) || !surf) return false;

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    hr = m_dc->CreateBitmapFromDxgiSurface(surf, &props, &m_targetBmp);
    surf->Release();
    if (FAILED(hr) || !m_targetBmp) return false;

    m_dc->SetTarget(m_targetBmp);
    return true;
}

bool GpuSurface::EnsureSize(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    auto& eng = GpuEngine::Instance();
    if (!m_dc || !m_swapChain || m_gen != eng.Generation()) {
        return Attach(m_hwnd, width, height);
    }
    if (m_w == width && m_h == height) return true;

    m_dc->SetTarget(nullptr);
    SafeRelease(m_targetBmp);
    HRESULT hr = m_swapChain->ResizeBuffers(2, static_cast<UINT>(width), static_cast<UINT>(height),
                                            DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    if (FAILED(hr)) {
        return Attach(m_hwnd, width, height);
    }
    m_w = width;
    m_h = height;
    if (!RebuildTargetBitmap()) return Attach(m_hwnd, width, height);
    ApplyVisualScale();
    eng.DCompDevice()->Commit();
    return true;
}

void GpuSurface::Release() {
    if (m_dc) m_dc->SetTarget(nullptr);
    SafeRelease(m_iconBmp);
    m_iconPx = 0;
    SafeRelease(m_brush);
    SafeRelease(m_targetBmp);
    SafeRelease(m_dc);
    SafeRelease(m_compVis);
    SafeRelease(m_compTgt);
    SafeRelease(m_swapChain);
    m_w   = 0;
    m_h   = 0;
    m_gen = 0;
}

ID2D1DeviceContext* GpuSurface::BeginDraw() {
    auto& eng = GpuEngine::Instance();
    if ((!m_dc || !m_targetBmp || m_gen != eng.Generation()) && m_hwnd && m_w > 0 && m_h > 0) {
        if (!Attach(m_hwnd, m_w, m_h)) return nullptr;
    }
    if (!m_dc || !m_targetBmp) return nullptr;
    m_dc->BeginDraw();
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    return m_dc;
}

void GpuSurface::EndDraw() {
    if (!m_dc || !m_swapChain) return;
    HRESULT hr1 = m_dc->EndDraw();
    HRESULT hr2 = m_swapChain->Present(0, 0);
    if (hr1 == static_cast<HRESULT>(D2DERR_RECREATE_TARGET) ||
        hr2 == DXGI_ERROR_DEVICE_REMOVED ||
        hr2 == DXGI_ERROR_DEVICE_RESET) {
        HWND saved = m_hwnd;
        int  sw = m_w, sh = m_h;
        Release();
        if (GpuEngine::Instance().RecoverDeviceLost() && saved && sw > 0 && sh > 0) {
            Attach(saved, sw, sh);
        }
    }
}

ID2D1SolidColorBrush* GpuSurface::Brush(const D2D1_COLOR_F& col) {
    if (m_brush) m_brush->SetColor(col);
    return m_brush;
}

ID2D1Bitmap* GpuSurface::GetAppIcon(HINSTANCE hInst, int pxSize) {
    if (!m_dc) return nullptr;
    pxSize = std::max(16, pxSize);
    if (m_iconBmp && m_iconPx == pxSize) return m_iconBmp;

    SafeRelease(m_iconBmp);
    m_iconPx = pxSize;

    HICON hIcon = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, pxSize, pxSize, LR_DEFAULTCOLOR));
    if (!hIcon) return nullptr;

    ICONINFO ii{};
    if (GetIconInfo(hIcon, &ii)) {
        BITMAP bm{};
        if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm) > 0 && bm.bmWidth > 0 && bm.bmHeight > 0) {
            const int iw = bm.bmWidth;
            const int ih = bm.bmHeight;
            std::vector<BYTE> px(static_cast<size_t>(iw) * static_cast<size_t>(ih) * 4u, 0);

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth       = iw;
            bmi.bmiHeader.biHeight      = -ih;
            bmi.bmiHeader.biPlanes      = 1;
            bmi.bmiHeader.biBitCount    = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            HDC hdc = GetDC(nullptr);
            if (GetDIBits(hdc, ii.hbmColor, 0, static_cast<UINT>(ih), px.data(), &bmi, DIB_RGB_COLORS)) {
                bool hasAlpha = false;
                for (size_t i = 3; i < px.size(); i += 4) {
                    if (px[i] != 0) { hasAlpha = true; break; }
                }
                if (!hasAlpha && ii.hbmMask) {
                    std::vector<BYTE> maskPx(px.size(), 0);
                    if (GetDIBits(hdc, ii.hbmMask, 0, static_cast<UINT>(ih), maskPx.data(), &bmi, DIB_RGB_COLORS)) {
                        for (size_t i = 0; i < px.size(); i += 4) {
                            px[i + 3] = (maskPx[i] == 0) ? 255 : 0;
                        }
                    }
                }
                // Premultiply RGB by Alpha for Direct2D
                for (size_t i = 0; i < px.size(); i += 4) {
                    const unsigned a = px[i + 3];
                    px[i + 0] = static_cast<BYTE>((px[i + 0] * a + 127u) / 255u);
                    px[i + 1] = static_cast<BYTE>((px[i + 1] * a + 127u) / 255u);
                    px[i + 2] = static_cast<BYTE>((px[i + 2] * a + 127u) / 255u);
                }
                D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                m_dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(iw), static_cast<UINT32>(ih)),
                                   px.data(), static_cast<UINT32>(iw * 4), &bp, &m_iconBmp);
            }
            ReleaseDC(nullptr, hdc);
        }
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    }
    DestroyIcon(hIcon);
    return m_iconBmp;
}

// ============================================================================
// Gfx Primitives — Obsidian Glass, Specular Rim, iOS UISwitch, SF-Symbols Icons
// ============================================================================
namespace Gfx {

void FillRR(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r, const D2D1_COLOR_F& col) {
    float cr = std::min(r, std::min(w, h) * 0.5f);
    dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), cr, cr), s.Brush(col));
}

void DrawRR(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r,
            const D2D1_COLOR_F& col, float strokeW) {
    float cr = std::min(r, std::min(w, h) * 0.5f);
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), cr, cr), s.Brush(col), strokeW);
}

void FillVertGradRR(ID2D1DeviceContext* dc, float x, float y, float w, float h, float r,
                    const D2D1_COLOR_F& cTop, const D2D1_COLOR_F& cBot) {
    D2D1_GRADIENT_STOP stops[2] = { { 0.0f, cTop }, { 1.0f, cBot } };
    ID2D1GradientStopCollection* sc = nullptr;
    if (FAILED(dc->CreateGradientStopCollection(stops, 2, &sc)) || !sc) return;
    ID2D1LinearGradientBrush* br = nullptr;
    if (SUCCEEDED(dc->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x, y + h)), sc, &br)) && br) {
        float cr = std::min(r, std::min(w, h) * 0.5f);
        dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), cr, cr), br);
        br->Release();
    }
    sc->Release();
}

void DrawTextStr(ID2D1DeviceContext* dc, GpuSurface& s, const std::wstring& txt, IDWriteTextFormat* fmt,
                 float x, float y, float w, float h, const D2D1_COLOR_F& col) {
    if (!fmt || txt.empty()) return;
    dc->DrawText(txt.c_str(), static_cast<UINT32>(txt.size()), fmt,
                 D2D1::RectF(x, y, x + w, y + h), s.Brush(col), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void DrawGlassPanel(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r,
                    float scale, bool dangerRim) {
    // 1. Soft GPU feathered drop shadow (5 ultra-fast hardware passes)
    for (int i = 5; i >= 1; --i) {
        float sp = static_cast<float>(i) * 3.8f * scale;
        float yo = static_cast<float>(i) * 2.2f * scale;
        float al = (0.045f + (6 - i) * 0.032f);
        FillRR(dc, s, x - sp * 0.45f, y - sp * 0.15f + yo, w + sp * 0.9f, h + sp * 0.72f,
               r + sp * 0.32f, Theme::Rgba(0, 0, 0, al));
    }

    // 2. Vertical Obsidian Glass surface gradient
    FillVertGradRR(dc, x, y, w, h, r, Theme::ObsidianTop, Theme::ObsidianBot);

    // 3. Subtle radial top-center studio dome light (machined dark glass depth)
    {
        D2D1_GRADIENT_STOP stops[2] = {
            { 0.0f, Theme::Rgba(255, 255, 255, 0.055f) },
            { 1.0f, Theme::Rgba(255, 255, 255, 0.000f) }
        };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
            ID2D1RadialGradientBrush* rb = nullptr;
            if (SUCCEEDED(dc->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(
                        D2D1::Point2F(x + w * 0.5f, y - h * 0.15f),
                        D2D1::Point2F(0, 0), w * 0.52f, h * 0.65f),
                    sc, &rb)) && rb) {
                dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), r, r), rb);
                rb->Release();
            }
            sc->Release();
        }
    }

    // 4. Crisp outer grounding shadow hairline (anchors panel over bright game scenes)
    DrawRR(dc, s, x, y, w, h, r, dangerRim ? Theme::WithAlpha(Theme::Crimson, 0.85f) : Theme::PanelShadow, 1.1f * scale);

    // 5. Optical top-to-bottom specular glass inner rim
    if (!dangerRim) {
        D2D1_GRADIENT_STOP stops[2] = { { 0.0f, Theme::PanelRimTop }, { 1.0f, Theme::PanelRimBot } };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
            ID2D1LinearGradientBrush* rimBr = nullptr;
            if (SUCCEEDED(dc->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x, y + h * 0.65f)),
                    sc, &rimBr)) && rimBr) {
                float inset = 1.0f * scale;
                dc->DrawRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(x + inset, y + inset, x + w - inset, y + h - inset),
                                      r - inset, r - inset),
                    rimBr, 1.0f * scale);
                rimBr->Release();
            }
            sc->Release();
        }
    }
}

void DrawGlassCard(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h, float r,
                   const D2D1_COLOR_F& borderCol, float borderW) {
    FillVertGradRR(dc, x, y, w, h, r, Theme::Rgba(255, 255, 255, 0.055f), Theme::Rgba(255, 255, 255, 0.032f));
    DrawRR(dc, s, x, y, w, h, r, borderCol, borderW);
    dc->DrawLine(D2D1::Point2F(x + r, y + 0.8f), D2D1::Point2F(x + w - r, y + 0.8f),
                 s.Brush(Theme::CardRimTop), 0.9f);
}

void DrawIosSwitch(ID2D1DeviceContext* dc, GpuSurface& s, float x, float y, float w, float h,
                   float t, float velocity, bool pressed) {
    const float tc = std::max(0.0f, std::min(1.0f, t));
    FillRR(dc, s, x, y, w, h, h * 0.5f, Theme::Lerp(Theme::SwitchOff, Theme::Emerald, tc));

    const float pad     = h * 0.115f;
    const float knobH   = h - pad * 2.0f;
    const float stretch = std::min(knobH * 0.28f,
                                   (pressed ? knobH * 0.22f : 0.0f) + std::fabs(velocity) * knobH * 0.045f);
    const float knobW   = knobH + stretch;
    const float kx      = x + pad + (w - pad * 2.0f - knobW) * tc;
    const float ky      = y + pad;

    FillRR(dc, s, kx, ky + 1.2f, knobW, knobH, knobH * 0.5f, Theme::Rgba(0, 0, 0, 0.26f));
    FillRR(dc, s, kx, ky, knobW, knobH, knobH * 0.5f, Theme::Rgba(255, 255, 255, 1.0f));
}

namespace Icons {

void Camera(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.082f);
    float w = sz * 0.88f, h = sz * 0.60f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f + sz * 0.06f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), sz * 0.14f, sz * 0.14f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - w * 0.24f, y), D2D1::Point2F(cx - w * 0.14f, y - h * 0.22f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - w * 0.14f, y - h * 0.22f), D2D1::Point2F(cx + w * 0.14f, y - h * 0.22f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + w * 0.14f, y - h * 0.22f), D2D1::Point2F(cx + w * 0.24f, y), br, sw, st);
    float lr = h * 0.25f;
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, y + h * 0.5f), lr, lr), br, sw);
}

void Record(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    float sw = std::max(1.5f, sz * 0.082f);
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), sz * 0.39f, sz * 0.39f), br, sw);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), sz * 0.18f, sz * 0.18f), br);
}

void StopRecord(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    float sw = std::max(1.6f, sz * 0.084f);
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), sz * 0.40f, sz * 0.40f), br, sw);
    float sq = sz * 0.30f;
    float r  = sz * 0.07f;
    dc->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(cx - sq * 0.5f, cy - sq * 0.5f, cx + sq * 0.5f, cy + sq * 0.5f), r, r),
        br);
}

void SteamBigPicture(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.082f);
    float w = sz * 0.90f, h = sz * 0.60f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f - sz * 0.05f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), sz * 0.13f, sz * 0.13f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx, y + h), D2D1::Point2F(cx, y + h + sz * 0.14f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - w * 0.22f, y + h + sz * 0.14f), D2D1::Point2F(cx + w * 0.22f, y + h + sz * 0.14f), br, sw, st);

    ID2D1PathGeometry* tri = nullptr;
    if (SUCCEEDED(GpuEngine::Instance().D2DFactory()->CreatePathGeometry(&tri)) && tri) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(tri->Open(&sink)) && sink) {
            float pcy = y + h * 0.5f;
            sink->BeginFigure(D2D1::Point2F(cx - sz * 0.09f, pcy - sz * 0.12f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(cx - sz * 0.09f, pcy + sz * 0.12f));
            sink->AddLine(D2D1::Point2F(cx + sz * 0.13f, pcy));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            dc->FillGeometry(tri, br);
        }
        tri->Release();
    }
}

void DualPane(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.082f);
    float w = sz * 0.88f, h = sz * 0.68f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), sz * 0.13f, sz * 0.13f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx, y), D2D1::Point2F(cx, y + h), br, sw, st);
    dc->DrawLine(D2D1::Point2F(x + w * 0.13f, y + h * 0.34f), D2D1::Point2F(cx - w * 0.11f, y + h * 0.34f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(x + w * 0.13f, y + h * 0.62f), D2D1::Point2F(cx - w * 0.18f, y + h * 0.62f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + w * 0.12f, y + h * 0.34f), D2D1::Point2F(x + w * 0.87f, y + h * 0.34f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + w * 0.12f, y + h * 0.62f), D2D1::Point2F(x + w * 0.78f, y + h * 0.62f), br, sw, st);
}

void KillGame(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.082f);
    float w = sz * 0.84f, h = sz * 0.68f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), sz * 0.13f, sz * 0.13f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(x, y + h * 0.28f), D2D1::Point2F(x + w, y + h * 0.28f), br, sw, st);
    float xcy = y + h * 0.64f, xr = sz * 0.12f;
    dc->DrawLine(D2D1::Point2F(cx - xr, xcy - xr), D2D1::Point2F(cx + xr, xcy + xr), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + xr, xcy - xr), D2D1::Point2F(cx - xr, xcy + xr), br, sw, st);
}

void Power(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.6f, sz * 0.088f);
    float r  = sz * 0.35f;
    StrokeArc(dc, br, cx, cy + sz * 0.04f, r, -52.0f, 284.0f, sw);
    dc->DrawLine(D2D1::Point2F(cx, cy - r - sz * 0.06f), D2D1::Point2F(cx, cy + sz * 0.02f), br, sw, st);
}

void Moon(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    float sw = std::max(1.5f, sz * 0.084f);
    float r  = sz * 0.35f;
    StrokeArc(dc, br, cx, cy, r, 38.0f, 232.0f, sw);
    StrokeArc(dc, br, cx + r * 0.32f, cy - r * 0.28f, r * 0.78f, 128.0f, -118.0f, sw);
}

void Hibernate(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.082f);
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), sz * 0.37f, sz * 0.37f), br, sw);
    dc->DrawLine(D2D1::Point2F(cx, cy - sz * 0.16f), D2D1::Point2F(cx, cy + sz * 0.09f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.11f, cy), D2D1::Point2F(cx, cy + sz * 0.11f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + sz * 0.11f, cy), D2D1::Point2F(cx, cy + sz * 0.11f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.15f, cy + sz * 0.20f), D2D1::Point2F(cx + sz * 0.15f, cy + sz * 0.20f), br, sw, st);
}

void BackArrow(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.6f, sz * 0.088f);
    float r  = sz * 0.26f;
    dc->DrawLine(D2D1::Point2F(cx + r, cy), D2D1::Point2F(cx - r, cy), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - r * 0.15f, cy - r * 0.82f), D2D1::Point2F(cx - r, cy), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - r * 0.15f, cy + r * 0.82f), D2D1::Point2F(cx - r, cy), br, sw, st);
}

void CloseX(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.6f, sz * 0.092f);
    float r  = sz * 0.26f;
    dc->DrawLine(D2D1::Point2F(cx - r, cy - r), D2D1::Point2F(cx + r, cy + r), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + r, cy - r), D2D1::Point2F(cx - r, cy + r), br, sw, st);
}

void MinimizeDash(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.6f, sz * 0.092f);
    float r  = sz * 0.28f;
    dc->DrawLine(D2D1::Point2F(cx - r, cy + sz * 0.04f), D2D1::Point2F(cx + r, cy + sz * 0.04f), br, sw, st);
}

void Speaker(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, float level, bool muted, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.095f);

    ID2D1PathGeometry* cone = nullptr;
    if (SUCCEEDED(GpuEngine::Instance().D2DFactory()->CreatePathGeometry(&cone)) && cone) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(cone->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(cx - sz * 0.36f, cy - sz * 0.14f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(cx - sz * 0.16f, cy - sz * 0.14f));
            sink->AddLine(D2D1::Point2F(cx + sz * 0.04f, cy - sz * 0.32f));
            sink->AddLine(D2D1::Point2F(cx + sz * 0.04f, cy + sz * 0.32f));
            sink->AddLine(D2D1::Point2F(cx - sz * 0.16f, cy + sz * 0.14f));
            sink->AddLine(D2D1::Point2F(cx - sz * 0.36f, cy + sz * 0.14f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            dc->FillGeometry(cone, br);
        }
        cone->Release();
    }

    if (muted || level <= 0.005f) {
        float x0 = cx + sz * 0.16f, r = sz * 0.14f;
        dc->DrawLine(D2D1::Point2F(x0, cy - r), D2D1::Point2F(x0 + r * 1.9f, cy + r), br, sw, st);
        dc->DrawLine(D2D1::Point2F(x0 + r * 1.9f, cy - r), D2D1::Point2F(x0, cy + r), br, sw, st);
    } else {
        StrokeArc(dc, br, cx + sz * 0.06f, cy, sz * 0.21f, -45.0f, 90.0f, sw);
        if (level > 0.45f) {
            StrokeArc(dc, br, cx + sz * 0.06f, cy, sz * 0.34f, -45.0f, 90.0f, sw);
        }
    }
}

void Gamepad(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.075f);
    float w = sz * 0.94f, h = sz * 0.62f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), h * 0.42f, h * 0.42f), br, sw, st);
    float dx = x + w * 0.28f, dy = cy, arm = sz * 0.095f;
    dc->DrawLine(D2D1::Point2F(dx - arm, dy), D2D1::Point2F(dx + arm, dy), br, sw, st);
    dc->DrawLine(D2D1::Point2F(dx, dy - arm), D2D1::Point2F(dx, dy + arm), br, sw, st);
    float rx = x + w * 0.72f, ry = cy, dr = sz * 0.042f, sp = sz * 0.08f;
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rx, ry - sp), dr, dr), br);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rx, ry + sp), dr, dr), br);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rx - sp, ry), dr, dr), br);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rx + sp, ry), dr, dr), br);
}

void Drive(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.08f);
    float w = sz * 0.88f, h = sz * 0.58f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), sz * 0.12f, sz * 0.12f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(x, y + h * 0.58f), D2D1::Point2F(x + w, y + h * 0.58f), br, sw, st);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + w * 0.76f, y + h * 0.79f), sz * 0.06f, sz * 0.06f), br);
}

void Folder(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.08f);
    float w = sz * 0.86f, h = sz * 0.66f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f;

    ID2D1PathGeometry* p = nullptr;
    if (SUCCEEDED(GpuEngine::Instance().D2DFactory()->CreatePathGeometry(&p)) && p) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(p->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(x, y + h * 0.22f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(x, y + h * 0.90f));
            sink->AddLine(D2D1::Point2F(x + w, y + h * 0.90f));
            sink->AddLine(D2D1::Point2F(x + w, y + h * 0.22f));
            sink->AddLine(D2D1::Point2F(x + w * 0.46f, y + h * 0.22f));
            sink->AddLine(D2D1::Point2F(x + w * 0.36f, y + h * 0.05f));
            sink->AddLine(D2D1::Point2F(x, y + h * 0.05f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            dc->DrawGeometry(p, br, sw, st);
        }
        p->Release();
    }
}

void PlayExe(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    float sw = std::max(1.4f, sz * 0.082f);
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), sz * 0.39f, sz * 0.39f), br, sw);
    ID2D1PathGeometry* tri = nullptr;
    if (SUCCEEDED(GpuEngine::Instance().D2DFactory()->CreatePathGeometry(&tri)) && tri) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(tri->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(cx - sz * 0.10f, cy - sz * 0.16f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(cx - sz * 0.10f, cy + sz * 0.16f));
            sink->AddLine(D2D1::Point2F(cx + sz * 0.18f, cy));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            dc->FillGeometry(tri, br);
        }
        tri->Release();
    }
}

void FileDoc(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.08f);
    float w = sz * 0.64f, h = sz * 0.80f;
    float x = cx - w * 0.5f, y = cy - h * 0.5f;
    dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), sz * 0.10f, sz * 0.10f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(x + w * 0.22f, y + h * 0.38f), D2D1::Point2F(x + w * 0.78f, y + h * 0.38f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(x + w * 0.22f, y + h * 0.62f), D2D1::Point2F(x + w * 0.62f, y + h * 0.62f), br, sw, st);
}

void ShieldPause(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.09f);
    float r  = sz * 0.38f;
    dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), br, sw);
    float dx = sz * 0.12f, dy = sz * 0.16f;
    dc->DrawLine(D2D1::Point2F(cx - dx, cy - dy), D2D1::Point2F(cx - dx, cy + dy), br, sw * 1.15f, st);
    dc->DrawLine(D2D1::Point2F(cx + dx, cy - dy), D2D1::Point2F(cx + dx, cy + dy), br, sw * 1.15f, st);
}

void Bolt(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.09f);
    dc->DrawLine(D2D1::Point2F(cx + sz * 0.06f, cy - sz * 0.36f), D2D1::Point2F(cx - sz * 0.18f, cy + sz * 0.03f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.18f, cy + sz * 0.03f), D2D1::Point2F(cx + sz * 0.18f, cy + sz * 0.03f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + sz * 0.18f, cy + sz * 0.03f), D2D1::Point2F(cx - sz * 0.06f, cy + sz * 0.36f), br, sw, st);
}

void Bell(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.088f);
    StrokeArc(dc, br, cx, cy - sz * 0.05f, sz * 0.24f, 180.0f, 180.0f, sw);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.24f, cy - sz * 0.05f), D2D1::Point2F(cx - sz * 0.30f, cy + sz * 0.20f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + sz * 0.24f, cy - sz * 0.05f), D2D1::Point2F(cx + sz * 0.30f, cy + sz * 0.20f), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - sz * 0.34f, cy + sz * 0.20f), D2D1::Point2F(cx + sz * 0.34f, cy + sz * 0.20f), br, sw, st);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + sz * 0.31f), sz * 0.065f, sz * 0.065f), br);
}

void HapticWaves(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.088f);
    dc->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(cx - sz * 0.14f, cy - sz * 0.26f, cx + sz * 0.14f, cy + sz * 0.26f),
                          sz * 0.06f, sz * 0.06f), br, sw, st);
    StrokeArc(dc, br, cx - sz * 0.14f, cy, sz * 0.19f, 132.0f, 96.0f, sw);
    StrokeArc(dc, br, cx + sz * 0.14f, cy, sz * 0.19f, -48.0f, 96.0f, sw);
}

void Sliders(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.4f, sz * 0.088f);
    float hw = sz * 0.32f, dy = sz * 0.20f;
    dc->DrawLine(D2D1::Point2F(cx - hw, cy - dy), D2D1::Point2F(cx + hw, cy - dy), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - hw, cy + dy), D2D1::Point2F(cx + hw, cy + dy), br, sw, st);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - sz * 0.12f, cy - dy), sz * 0.09f, sz * 0.09f), br);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + sz * 0.12f, cy + dy), sz * 0.09f, sz * 0.09f), br);
}

void ChevronRight(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.13f);
    float dx = sz * 0.20f, dy = sz * 0.34f;
    dc->DrawLine(D2D1::Point2F(cx - dx, cy - dy), D2D1::Point2F(cx + dx, cy), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx + dx, cy), D2D1::Point2F(cx - dx, cy + dy), br, sw, st);
}

void ChevronLeft(ID2D1DeviceContext* dc, GpuSurface& s, float cx, float cy, float sz, const D2D1_COLOR_F& col) {
    auto* br = s.Brush(col);
    auto* st = GpuEngine::Instance().RoundStroke();
    float sw = std::max(1.5f, sz * 0.13f);
    float dx = sz * 0.20f, dy = sz * 0.34f;
    dc->DrawLine(D2D1::Point2F(cx + dx, cy - dy), D2D1::Point2F(cx - dx, cy), br, sw, st);
    dc->DrawLine(D2D1::Point2F(cx - dx, cy), D2D1::Point2F(cx + dx, cy + dy), br, sw, st);
}

} // namespace Icons
} // namespace Gfx

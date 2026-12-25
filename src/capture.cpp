#include "capture.h"
#include "config.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

template <typename T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

HMONITOR GetActiveTargetMonitor() {
    HWND fg = GetForegroundWindow();
    if (fg) {
        HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        if (mon) return mon;
    }
    POINT pt{0, 0};
    return MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
}

std::wstring BuildUniqueFilePath(const std::wstring& dir, const wchar_t* prefix, const wchar_t* ext) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t base[128]{};
    swprintf(base, std::size(base), L"%ls_%04u%02u%02u_%02u%02u%02u",
             prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    std::wstring folder = dir;
    while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) {
        folder.pop_back();
    }
    Config::EnsureDirectoryExists(folder);

    std::wstring candidate = folder + L"\\" + base + ext;
    if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return candidate;
    }
    for (int i = 1; i < 1000; ++i) {
        candidate = folder + L"\\" + base + L"_" + std::to_wstring(i) + ext;
        if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return candidate;
        }
    }
    return folder + L"\\" + base + L"_x" + ext;
}

// ============================================================================
// DXGI Desktop Duplication helper
// ============================================================================
class DxgiDuplicator {
public:
    enum class Status { NewFrame, NoChange, AccessLost, FatalError };

    ~DxgiDuplicator() { Shutdown(); }

    bool Init(HMONITOR targetMon) {
        Shutdown();

        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) {
            return false;
        }

        IDXGIAdapter1* chosenAdapter = nullptr;
        IDXGIOutput*   chosenOutput  = nullptr;

        for (UINT a = 0; ; ++a) {
            IDXGIAdapter1* adapter = nullptr;
            if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;

            for (UINT o = 0; ; ++o) {
                IDXGIOutput* output = nullptr;
                if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;

                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(output->GetDesc(&desc))) {
                    if (desc.AttachedToDesktop && (desc.Monitor == targetMon || (!chosenOutput && targetMon == nullptr))) {
                        chosenAdapter = adapter;
                        chosenOutput  = output;
                        m_width  = desc.DesktopCoordinates.right  - desc.DesktopCoordinates.left;
                        m_height = desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top;
                        break;
                    }
                }
                output->Release();
            }
            if (chosenOutput) break;
            adapter->Release();
        }

        factory->Release();
        if (!chosenAdapter || !chosenOutput || m_width <= 0 || m_height <= 0) {
            SafeRelease(chosenOutput);
            SafeRelease(chosenAdapter);
            return false;
        }

        D3D_FEATURE_LEVEL flOut{};
        const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
        HRESULT hr = D3D11CreateDevice(
            chosenAdapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, fls, static_cast<UINT>(std::size(fls)),
            D3D11_SDK_VERSION, &m_device, &flOut, &m_ctx);

        if (FAILED(hr)) {
            SafeRelease(chosenOutput);
            SafeRelease(chosenAdapter);
            return false;
        }

        IDXGIOutput1* output1 = nullptr;
        hr = chosenOutput->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(&output1));
        SafeRelease(chosenOutput);
        SafeRelease(chosenAdapter);
        if (FAILED(hr) || !output1) {
            Shutdown();
            return false;
        }

        hr = output1->DuplicateOutput(m_device, &m_dup);
        output1->Release();
        if (FAILED(hr) || !m_dup) {
            Shutdown();
            return false;
        }

        DXGI_OUTDUPL_DESC dd{};
        m_dup->GetDesc(&dd);
        if (dd.ModeDesc.Width > 0 && dd.ModeDesc.Height > 0) {
            m_width  = static_cast<int>(dd.ModeDesc.Width);
            m_height = static_cast<int>(dd.ModeDesc.Height);
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width              = static_cast<UINT>(m_width);
        td.Height             = static_cast<UINT>(m_height);
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count   = 1;
        td.Usage              = D3D11_USAGE_STAGING;
        td.CPUAccessFlags     = D3D11_CPU_ACCESS_READ;

        hr = m_device->CreateTexture2D(&td, nullptr, &m_staging);
        if (FAILED(hr)) {
            Shutdown();
            return false;
        }
        return true;
    }

    void Shutdown() {
        SafeRelease(m_staging);
        SafeRelease(m_dup);
        SafeRelease(m_ctx);
        SafeRelease(m_device);
        m_width = m_height = 0;
    }

    Status AcquireBGRA(UINT timeoutMs, std::vector<uint8_t>& outBgra) {
        if (!m_dup || !m_staging) return Status::FatalError;

        DXGI_OUTDUPL_FRAME_INFO info{};
        IDXGIResource* res = nullptr;
        HRESULT hr = m_dup->AcquireNextFrame(timeoutMs, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            return Status::NoChange;
        }
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            return Status::AccessLost;
        }
        if (FAILED(hr) || !res) {
            return Status::FatalError;
        }

        ID3D11Texture2D* tex = nullptr;
        hr = res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex));
        res->Release();
        if (FAILED(hr) || !tex) {
            m_dup->ReleaseFrame();
            return Status::FatalError;
        }

        D3D11_TEXTURE2D_DESC srcDesc{};
        tex->GetDesc(&srcDesc);
        if (static_cast<int>(srcDesc.Width) != m_width || static_cast<int>(srcDesc.Height) != m_height) {
            tex->Release();
            m_dup->ReleaseFrame();
            return Status::AccessLost;
        }

        m_ctx->CopyResource(m_staging, tex);
        tex->Release();
        m_dup->ReleaseFrame();

        D3D11_MAPPED_SUBRESOURCE mapped{};
        hr = m_ctx->Map(m_staging, 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr)) {
            return Status::FatalError;
        }

        const size_t rowBytes = static_cast<size_t>(m_width) * 4;
        outBgra.resize(rowBytes * static_cast<size_t>(m_height));
        const auto* src = static_cast<const uint8_t*>(mapped.pData);
        for (int y = 0; y < m_height; ++y) {
            std::memcpy(outBgra.data() + static_cast<size_t>(y) * rowBytes,
                        src + static_cast<size_t>(y) * mapped.RowPitch,
                        rowBytes);
        }
        m_ctx->Unmap(m_staging, 0);
        return Status::NewFrame;
    }

    int Width()  const { return m_width; }
    int Height() const { return m_height; }

private:
    ID3D11Device*           m_device  = nullptr;
    ID3D11DeviceContext*    m_ctx     = nullptr;
    IDXGIOutputDuplication* m_dup     = nullptr;
    ID3D11Texture2D*        m_staging = nullptr;
    int m_width  = 0;
    int m_height = 0;
};

// ============================================================================
// GDI BitBlt Fallback
// ============================================================================
bool CaptureMonitorGDI(HMONITOR mon, std::vector<uint8_t>& outBgra, int& outW, int& outH) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        outW = GetSystemMetrics(SM_CXSCREEN);
        outH = GetSystemMetrics(SM_CYSCREEN);
        mi.rcMonitor = {0, 0, outW, outH};
    } else {
        outW = mi.rcMonitor.right  - mi.rcMonitor.left;
        outH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    }
    if (outW <= 0 || outH <= 0) return false;

    HDC hScreen = GetDC(nullptr);
    if (!hScreen) return false;
    HDC hMem = CreateCompatibleDC(hScreen);
    if (!hMem) {
        ReleaseDC(nullptr, hScreen);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = outW;
    bmi.bmiHeader.biHeight      = -outH; // top-down BGRA
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        DeleteDC(hMem);
        ReleaseDC(nullptr, hScreen);
        return false;
    }

    HGDIOBJ old = SelectObject(hMem, hBmp);
    BOOL ok = BitBlt(hMem, 0, 0, outW, outH, hScreen, mi.rcMonitor.left, mi.rcMonitor.top, SRCCOPY | CAPTUREBLT);
    SelectObject(hMem, old);

    if (ok) {
        const size_t total = static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4;
        outBgra.resize(total);
        std::memcpy(outBgra.data(), bits, total);
    }

    DeleteObject(hBmp);
    DeleteDC(hMem);
    ReleaseDC(nullptr, hScreen);
    return ok != FALSE;
}

// ============================================================================
// WIC PNG Encoder (zero external libraries, opaque lossless PNG)
// ============================================================================
bool SaveBgraAsPngWIC(const std::wstring& filePath, const uint8_t* bgra, int w, int h) {
    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(IWICImagingFactory), reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || !factory) return false;

    IWICStream*            stream  = nullptr;
    IWICBitmapEncoder*     encoder = nullptr;
    IWICBitmapFrameEncode* frame   = nullptr;
    IPropertyBag2*         props   = nullptr;
    bool success = false;

    do {
        if (FAILED(factory->CreateStream(&stream))) break;
        if (FAILED(stream->InitializeFromFilename(filePath.c_str(), GENERIC_WRITE))) break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) break;
        if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) break;
        if (FAILED(encoder->CreateNewFrame(&frame, &props))) break;
        if (FAILED(frame->Initialize(props))) break;
        if (FAILED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)))) break;

        // GUID_WICPixelFormat32bppBGR ignores alpha channel -> crisp opaque 24-bit PNG
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGR;
        if (FAILED(frame->SetPixelFormat(&fmt))) break;

        const UINT stride = static_cast<UINT>(w) * 4;
        const UINT bufSz  = stride * static_cast<UINT>(h);
        if (FAILED(frame->WritePixels(static_cast<UINT>(h), stride, bufSz, const_cast<BYTE*>(bgra)))) break;
        if (FAILED(frame->Commit())) break;
        if (FAILED(encoder->Commit())) break;
        success = true;
    } while (false);

    SafeRelease(props);
    SafeRelease(frame);
    SafeRelease(encoder);
    SafeRelease(stream);
    SafeRelease(factory);
    return success;
}

// ============================================================================
// Fast BT.709 fixed-point BGRA -> NV12 converter
// ============================================================================
inline uint8_t ClampU8(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

void BgraToNv12(const uint8_t* bgra, int srcW, int /*srcH*/, int encW, int encH, uint8_t* nv12) {
    uint8_t* yPlane  = nv12;
    uint8_t* uvPlane = nv12 + static_cast<size_t>(encW) * encH;
    const int srcStride = srcW * 4;

    for (int y = 0; y < encH; y += 2) {
        const uint8_t* row0 = bgra + static_cast<size_t>(y) * srcStride;
        const uint8_t* row1 = row0 + srcStride;
        uint8_t* yRow0 = yPlane + static_cast<size_t>(y) * encW;
        uint8_t* yRow1 = yRow0 + encW;
        uint8_t* uvRow = uvPlane + static_cast<size_t>(y >> 1) * encW;

        for (int x = 0; x < encW; x += 2) {
            const uint8_t* p00 = row0 + x * 4;
            const uint8_t* p01 = p00 + 4;
            const uint8_t* p10 = row1 + x * 4;
            const uint8_t* p11 = p10 + 4;

            // BT.709 limited range Y
            yRow0[x]     = ClampU8(((47 * p00[2] + 157 * p00[1] + 16 * p00[0] + 128) >> 8) + 16);
            yRow0[x + 1] = ClampU8(((47 * p01[2] + 157 * p01[1] + 16 * p01[0] + 128) >> 8) + 16);
            yRow1[x]     = ClampU8(((47 * p10[2] + 157 * p10[1] + 16 * p10[0] + 128) >> 8) + 16);
            yRow1[x + 1] = ClampU8(((47 * p11[2] + 157 * p11[1] + 16 * p11[0] + 128) >> 8) + 16);

            // 2x2 averaged RGB for chroma subsampling
            int b = (p00[0] + p01[0] + p10[0] + p11[0] + 2) >> 2;
            int g = (p00[1] + p01[1] + p10[1] + p11[1] + 2) >> 2;
            int r = (p00[2] + p01[2] + p10[2] + p11[2] + 2) >> 2;

            uvRow[x]     = ClampU8(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128);
            uvRow[x + 1] = ClampU8(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
        }
    }
}

// ============================================================================
// WASAPI Loopback helper (48kHz / 44.1kHz stereo 16-bit PCM for AAC)
// ============================================================================
class WasapiLoopback {
public:
    ~WasapiLoopback() { Shutdown(); }

    bool Init() {
        Shutdown();

        IMMDeviceEnumerator* enumerator = nullptr;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr) || !enumerator) return false;

        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &m_device);
        enumerator->Release();
        if (FAILED(hr) || !m_device) return false;

        hr = m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&m_client));
        if (FAILED(hr) || !m_client) {
            Shutdown();
            return false;
        }

        // First try WASAPI auto-converted 48kHz 2ch 16-bit PCM (supported on Windows 10/11)
        WAVEFORMATEX desired{};
        desired.wFormatTag      = WAVE_FORMAT_PCM;
        desired.nChannels       = 2;
        desired.nSamplesPerSec  = 48000;
        desired.wBitsPerSample  = 16;
        desired.nBlockAlign     = 4;
        desired.nAvgBytesPerSec = 48000 * 4;

        const REFERENCE_TIME bufDuration = 2000000; // 200 ms
        hr = m_client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
            bufDuration, 0, &desired, nullptr);

        if (SUCCEEDED(hr)) {
            m_sampleRate  = 48000;
            m_srcChannels = 2;
            m_srcFloat    = false;
            m_srcBits     = 16;
        } else {
            // Fallback: use device mix format and convert in software
            WAVEFORMATEX* mix = nullptr;
            if (FAILED(m_client->GetMixFormat(&mix)) || !mix) {
                Shutdown();
                return false;
            }
            bool isFloat = false;
            if (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
                isFloat = true;
            } else if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) {
                static const GUID kSubFormatIeeeFloat = {
                    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}
                };
                auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix);
                if (IsEqualGUID(ext->SubFormat, kSubFormatIeeeFloat)) {
                    isFloat = true;
                }
            }
            // AAC encoder accepts 44100 or 48000 Hz
            if (mix->nSamplesPerSec != 48000 && mix->nSamplesPerSec != 44100) {
                CoTaskMemFree(mix);
                Shutdown();
                return false;
            }
            hr = m_client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                      bufDuration, 0, mix, nullptr);
            m_sampleRate  = mix->nSamplesPerSec;
            m_srcChannels = mix->nChannels;
            m_srcBits     = mix->wBitsPerSample;
            m_srcFloat    = isFloat;
            CoTaskMemFree(mix);
            if (FAILED(hr)) {
                Shutdown();
                return false;
            }
        }

        hr = m_client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&m_capture));
        if (FAILED(hr) || !m_capture) {
            Shutdown();
            return false;
        }
        return true;
    }

    bool Start() {
        return m_client && SUCCEEDED(m_client->Start());
    }

    void Shutdown() {
        if (m_client) m_client->Stop();
        SafeRelease(m_capture);
        SafeRelease(m_client);
        SafeRelease(m_device);
    }

    // Drain all queued loopback packets into stereo 16-bit PCM
    bool DrainPcm16Stereo(std::vector<int16_t>& outPcm) {
        outPcm.clear();
        if (!m_capture) return false;

        UINT32 pktFrames = 0;
        while (SUCCEEDED(m_capture->GetNextPacketSize(&pktFrames)) && pktFrames > 0) {
            BYTE*  data   = nullptr;
            UINT32 frames = 0;
            DWORD  flags  = 0;
            if (FAILED(m_capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) {
                break;
            }
            size_t oldSz = outPcm.size();
            outPcm.resize(oldSz + static_cast<size_t>(frames) * 2);
            int16_t* dst = outPcm.data() + oldSz;

            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                std::memset(dst, 0, static_cast<size_t>(frames) * 2 * sizeof(int16_t));
            } else if (!m_srcFloat && m_srcBits == 16 && m_srcChannels == 2) {
                std::memcpy(dst, data, static_cast<size_t>(frames) * 2 * sizeof(int16_t));
            } else if (m_srcFloat && m_srcBits == 32) {
                const auto* f = reinterpret_cast<const float*>(data);
                for (UINT32 i = 0; i < frames; ++i) {
                    float l = f[i * m_srcChannels];
                    float r = (m_srcChannels >= 2) ? f[i * m_srcChannels + 1] : l;
                    l = std::max(-1.0f, std::min(1.0f, l));
                    r = std::max(-1.0f, std::min(1.0f, r));
                    dst[i * 2]     = static_cast<int16_t>(l * 32767.0f);
                    dst[i * 2 + 1] = static_cast<int16_t>(r * 32767.0f);
                }
            } else if (!m_srcFloat && m_srcBits == 16) {
                const auto* s = reinterpret_cast<const int16_t*>(data);
                for (UINT32 i = 0; i < frames; ++i) {
                    int16_t l = s[i * m_srcChannels];
                    int16_t r = (m_srcChannels >= 2) ? s[i * m_srcChannels + 1] : l;
                    dst[i * 2]     = l;
                    dst[i * 2 + 1] = r;
                }
            } else {
                std::memset(dst, 0, static_cast<size_t>(frames) * 2 * sizeof(int16_t));
            }
            m_capture->ReleaseBuffer(frames);
        }
        return !outPcm.empty();
    }

    UINT32 SampleRate() const { return m_sampleRate; }

private:
    IMMDevice*           m_device      = nullptr;
    IAudioClient*        m_client      = nullptr;
    IAudioCaptureClient* m_capture     = nullptr;
    UINT32               m_sampleRate  = 48000;
    UINT16               m_srcChannels = 2;
    UINT16               m_srcBits     = 16;
    bool                 m_srcFloat    = false;
};

} // namespace

// ============================================================================
// CaptureEngine Implementation
// ============================================================================
CaptureEngine::~CaptureEngine() {
    StopRecordingAndWait();
}

bool CaptureEngine::TakeScreenshotAsync(HWND notifyHwnd, const std::wstring& saveDir) {
    bool expected = false;
    if (!m_shotBusy.compare_exchange_strong(expected, true)) {
        return false;
    }

    HMONITOR targetMon = GetActiveTargetMonitor();
    std::thread([this, notifyHwnd, saveDir, targetMon]() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        std::vector<uint8_t> bgra;
        int w = 0, h = 0;
        bool captured = false;

        // 1. Try DXGI Desktop Duplication (captures fullscreen/MPO DirectX/Vulkan games cleanly)
        {
            DxgiDuplicator dup;
            if (dup.Init(targetMon)) {
                w = dup.Width();
                h = dup.Height();
                for (int attempt = 0; attempt < 5; ++attempt) {
                    auto st = dup.AcquireBGRA(60, bgra);
                    if (st == DxgiDuplicator::Status::NewFrame) {
                        captured = true;
                        break;
                    }
                    if (st == DxgiDuplicator::Status::FatalError || st == DxgiDuplicator::Status::AccessLost) {
                        break;
                    }
                }
            }
        }

        // 2. Fallback to GDI BitBlt (instantaneous on static desktop / RDP / UAC)
        if (!captured) {
            captured = CaptureMonitorGDI(targetMon, bgra, w, h);
        }

        std::wstring resultMsg;
        bool ok = false;
        if (captured && w > 0 && h > 0) {
            std::wstring outPath = BuildUniqueFilePath(saveDir, L"Screenshot", L".png");
            if (SaveBgraAsPngWIC(outPath, bgra.data(), w, h)) {
                ok = true;
                resultMsg = outPath;
            } else {
                resultMsg = L"保存 PNG 失败，请检查目标目录写入权限";
            }
        } else {
            resultMsg = L"捕获屏幕画面失败";
        }

        CoUninitialize();
        m_shotBusy.store(false);

        if (notifyHwnd && IsWindow(notifyHwnd)) {
            auto* heapMsg = new std::wstring(std::move(resultMsg));
            if (!PostMessageW(notifyHwnd, WM_APP_SHOT_FINISHED, ok ? 1 : 0, reinterpret_cast<LPARAM>(heapMsg))) {
                delete heapMsg;
            }
        }
    }).detach();

    return true;
}

bool CaptureEngine::StartRecording(HWND notifyHwnd, const std::wstring& saveDir, int fps, bool recordAudio) {
    if (m_recording.load()) return false;
    if (m_recThread.joinable()) {
        m_recThread.join();
    }

    HMONITOR targetMon = GetActiveTargetMonitor();
    std::wstring outPath = BuildUniqueFilePath(saveDir, L"Recording", L".mp4");

    m_stopReq.store(false);
    m_recording.store(true);
    m_recStartTick.store(GetTickCount64());

    m_recThread = std::thread(&CaptureEngine::RecorderThreadProc, this,
                              notifyHwnd, std::move(outPath), targetMon, fps, recordAudio);
    return true;
}

void CaptureEngine::StopRecording() {
    m_stopReq.store(true);
}

void CaptureEngine::StopRecordingAndWait() {
    m_stopReq.store(true);
    if (m_recThread.joinable()) {
        m_recThread.join();
    }
}

uint64_t CaptureEngine::GetRecordingElapsedSeconds() const {
    if (!m_recording.load()) return 0;
    uint64_t start = m_recStartTick.load();
    uint64_t now   = GetTickCount64();
    return (now >= start) ? ((now - start) / 1000ULL) : 0ULL;
}

void CaptureEngine::RecorderThreadProc(HWND notifyHwnd, std::wstring outPath, HMONITOR targetMon, int fps, bool recordAudio) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool mfStarted = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));

    std::wstring finishMsg;
    bool ok = false;

    do {
        if (!mfStarted) {
            finishMsg = L"Media Foundation 初始化失败";
            break;
        }

        // Determine monitor resolution
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        int rawW = 0, rawH = 0;
        if (GetMonitorInfoW(targetMon, &mi)) {
            rawW = mi.rcMonitor.right  - mi.rcMonitor.left;
            rawH = mi.rcMonitor.bottom - mi.rcMonitor.top;
        }
        if (rawW <= 0 || rawH <= 0) {
            rawW = GetSystemMetrics(SM_CXSCREEN);
            rawH = GetSystemMetrics(SM_CYSCREEN);
        }

        DxgiDuplicator dup;
        bool useDxgi = dup.Init(targetMon);
        if (useDxgi) {
            rawW = dup.Width();
            rawH = dup.Height();
        }

        // H.264 requires even width and height
        const int encW = rawW & ~1;
        const int encH = rawH & ~1;
        if (encW < 64 || encH < 64) {
            finishMsg = L"无效的显示器分辨率";
            break;
        }

        // Choose balanced bitrate according to resolution & FPS
        const double pixels = static_cast<double>(encW) * encH;
        UINT32 bitrate = 8000000; // 8 Mbps default (1080p30)
        if (pixels > 3000000.0) {
            bitrate = (fps >= 60) ? 28000000 : 18000000; // 4K / 1440p+
        } else if (pixels > 2200000.0) {
            bitrate = (fps >= 60) ? 20000000 : 13000000; // 1440p
        } else {
            bitrate = (fps >= 60) ? 14000000 : 8000000;  // 1080p
        }

        // Create IMFSinkWriter with hardware transforms enabled
        IMFAttributes* attrs = nullptr;
        MFCreateAttributes(&attrs, 2);
        if (attrs) {
            attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        }

        IMFSinkWriter* writer = nullptr;
        HRESULT hr = MFCreateSinkWriterFromURL(outPath.c_str(), nullptr, attrs, &writer);
        SafeRelease(attrs);
        if (FAILED(hr) || !writer) {
            finishMsg = L"创建 MP4 写入器失败（系统可能缺少 Media Foundation 编码器）";
            break;
        }

        // Configure H.264 video output stream
        DWORD videoStream = 0;
        {
            IMFMediaType* outType = nullptr;
            MFCreateMediaType(&outType);
            outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
            outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
            MFSetAttributeSize(outType, MF_MT_FRAME_SIZE, static_cast<UINT32>(encW), static_cast<UINT32>(encH));
            MFSetAttributeRatio(outType, MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
            MFSetAttributeRatio(outType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            hr = writer->AddStream(outType, &videoStream);
            outType->Release();
            if (FAILED(hr)) {
                writer->Release();
                finishMsg = L"添加 H.264 视频流失败";
                break;
            }
        }

        // Configure NV12 video input format (natively accepted by all HW & SW H.264 encoders)
        {
            IMFMediaType* inType = nullptr;
            MFCreateMediaType(&inType);
            inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            inType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            inType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
            MFSetAttributeSize(inType, MF_MT_FRAME_SIZE, static_cast<UINT32>(encW), static_cast<UINT32>(encH));
            MFSetAttributeRatio(inType, MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
            MFSetAttributeRatio(inType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            hr = writer->SetInputMediaType(videoStream, inType, nullptr);
            inType->Release();
            if (FAILED(hr)) {
                writer->Release();
                finishMsg = L"配置 NV12 输入格式失败";
                break;
            }
        }

        // Optional WASAPI loopback audio -> AAC stream
        WasapiLoopback audio;
        bool audioReady = false;
        DWORD audioStream = 0;
        if (recordAudio && audio.Init()) {
            const UINT32 sr = audio.SampleRate();
            IMFMediaType* aOut = nullptr;
            IMFMediaType* aIn  = nullptr;
            MFCreateMediaType(&aOut);
            aOut->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            aOut->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
            aOut->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            aOut->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sr);
            aOut->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            aOut->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000); // 192 kbps

            if (SUCCEEDED(writer->AddStream(aOut, &audioStream))) {
                MFCreateMediaType(&aIn);
                aIn->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                aIn->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
                aIn->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                aIn->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sr);
                aIn->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
                aIn->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
                aIn->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, sr * 4);
                if (SUCCEEDED(writer->SetInputMediaType(audioStream, aIn, nullptr))) {
                    audioReady = true;
                }
            }
            SafeRelease(aIn);
            SafeRelease(aOut);
        }

        hr = writer->BeginWriting();
        if (FAILED(hr)) {
            audio.Shutdown();
            writer->Release();
            finishMsg = L"启动录屏编码器失败";
            break;
        }

        if (audioReady) {
            if (!audio.Start()) {
                audioReady = false;
                audio.Shutdown();
            }
        }

        const size_t nv12Size = static_cast<size_t>(encW) * encH * 3 / 2;
        std::vector<uint8_t> bgra;
        std::vector<uint8_t> nv12(nv12Size, 0);
        // Initialize NV12 to black (Y=16, UV=128)
        std::memset(nv12.data(), 16, static_cast<size_t>(encW) * encH);
        std::memset(nv12.data() + static_cast<size_t>(encW) * encH, 128, static_cast<size_t>(encW) * encH / 2);

        // Grab an immediate initial frame via GDI so even a static desktop isn't black at t=0
        int lastBgraW = 0, lastBgraH = 0;
        {
            int gw = 0, gh = 0;
            if (CaptureMonitorGDI(targetMon, bgra, gw, gh) && gw >= encW && gh >= encH) {
                BgraToNv12(bgra.data(), gw, gh, encW, encH, nv12.data());
                lastBgraW = gw;
                lastBgraH = gh;
            }
        }

        LARGE_INTEGER freq{}, qpcStart{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&qpcStart);

        const LONGLONG frameDur100ns = 10000000LL / fps;
        LONGLONG nextFramePts = 0;
        LONGLONG lastAudioEndPts = 0;
        std::vector<int16_t> pcmBuf;
        int dxgiReinitCooldown = 0;
        int writtenFrames = 0;

        while (!m_stopReq.load()) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const LONGLONG elapsed100ns = ((now.QuadPart - qpcStart.QuadPart) * 10000000LL) / freq.QuadPart;

            if (elapsed100ns < nextFramePts) {
                DWORD sleepMs = static_cast<DWORD>((nextFramePts - elapsed100ns) / 10000LL);
                if (sleepMs > 1) Sleep(std::min<DWORD>(sleepMs - 1, 10));
                else Sleep(1);
            }

            // Capture video frame
            bool gotNewBgra = false;
            int capW = rawW, capH = rawH;

            if (useDxgi) {
                auto st = dup.AcquireBGRA(4, bgra);
                if (st == DxgiDuplicator::Status::NewFrame) {
                    gotNewBgra = true;
                    capW = dup.Width();
                    capH = dup.Height();
                } else if (st == DxgiDuplicator::Status::AccessLost) {
                    dup.Shutdown();
                    if (!dup.Init(targetMon)) {
                        useDxgi = false;
                        dxgiReinitCooldown = fps * 2;
                    }
                } else if (st == DxgiDuplicator::Status::FatalError) {
                    dup.Shutdown();
                    useDxgi = false;
                    dxgiReinitCooldown = fps * 3;
                }
            } else {
                if (CaptureMonitorGDI(targetMon, bgra, capW, capH)) {
                    gotNewBgra = true;
                }
                if (--dxgiReinitCooldown <= 0) {
                    if (dup.Init(targetMon) && dup.Width() >= encW && dup.Height() >= encH) {
                        useDxgi = true;
                    } else {
                        dup.Shutdown();
                        dxgiReinitCooldown = fps * 5;
                    }
                }
            }

            if (gotNewBgra && capW >= encW && capH >= encH) {
                BgraToNv12(bgra.data(), capW, capH, encW, encH, nv12.data());
                lastBgraW = capW;
                lastBgraH = capH;
            }

            // Write video sample
            QueryPerformanceCounter(&now);
            const LONGLONG vidPts = ((now.QuadPart - qpcStart.QuadPart) * 10000000LL) / freq.QuadPart;
            {
                IMFMediaBuffer* buf = nullptr;
                IMFSample* sample   = nullptr;
                if (SUCCEEDED(MFCreateMemoryBuffer(static_cast<DWORD>(nv12Size), &buf))) {
                    BYTE* dst = nullptr;
                    if (SUCCEEDED(buf->Lock(&dst, nullptr, nullptr))) {
                        std::memcpy(dst, nv12.data(), nv12Size);
                        buf->Unlock();
                        buf->SetCurrentLength(static_cast<DWORD>(nv12Size));
                    }
                    if (SUCCEEDED(MFCreateSample(&sample))) {
                        sample->AddBuffer(buf);
                        sample->SetSampleTime(vidPts);
                        sample->SetSampleDuration(frameDur100ns);
                        writer->WriteSample(videoStream, sample);
                        sample->Release();
                        ++writtenFrames;
                    }
                    buf->Release();
                }
            }

            // Drain WASAPI loopback audio and write PCM sample
            if (audioReady && audio.DrainPcm16Stereo(pcmBuf)) {
                const DWORD bytes = static_cast<DWORD>(pcmBuf.size() * sizeof(int16_t));
                const UINT32 frames = static_cast<UINT32>(pcmBuf.size() / 2);
                const LONGLONG audDur = (static_cast<LONGLONG>(frames) * 10000000LL) / audio.SampleRate();
                QueryPerformanceCounter(&now);
                LONGLONG audPts = ((now.QuadPart - qpcStart.QuadPart) * 10000000LL) / freq.QuadPart - audDur;
                if (audPts < lastAudioEndPts) audPts = lastAudioEndPts;
                lastAudioEndPts = audPts + audDur;

                IMFMediaBuffer* abuf = nullptr;
                IMFSample* asample   = nullptr;
                if (SUCCEEDED(MFCreateMemoryBuffer(bytes, &abuf))) {
                    BYTE* dst = nullptr;
                    if (SUCCEEDED(abuf->Lock(&dst, nullptr, nullptr))) {
                        std::memcpy(dst, pcmBuf.data(), bytes);
                        abuf->Unlock();
                        abuf->SetCurrentLength(bytes);
                    }
                    if (SUCCEEDED(MFCreateSample(&asample))) {
                        asample->AddBuffer(abuf);
                        asample->SetSampleTime(audPts);
                        asample->SetSampleDuration(audDur);
                        writer->WriteSample(audioStream, asample);
                        asample->Release();
                    }
                    abuf->Release();
                }
            }

            nextFramePts = vidPts + frameDur100ns;
        }

        audio.Shutdown();
        dup.Shutdown();

        HRESULT finHr = writer->Finalize();
        writer->Release();

        if (SUCCEEDED(finHr) && writtenFrames > 0) {
            ok = true;
            finishMsg = outPath;

            // Downsample a crisp 240x135 16:9 thumbnail from the captured BGRA buffer for the dark toast
            const uint64_t durSecs = GetRecordingElapsedSeconds();
            constexpr int TW = 240;
            constexpr int TH = 135;
            std::vector<uint8_t> thumb;
            if (lastBgraW > 0 && lastBgraH > 0 &&
                bgra.size() >= static_cast<size_t>(lastBgraW) * lastBgraH * 4) {
                thumb.resize(static_cast<size_t>(TW) * TH * 4);
                const double srcRatio = static_cast<double>(lastBgraW) / static_cast<double>(lastBgraH);
                const double dstRatio = static_cast<double>(TW) / static_cast<double>(TH);
                double cropW = lastBgraW, cropH = lastBgraH, cropX = 0.0, cropY = 0.0;
                if (srcRatio > dstRatio) {
                    cropW = lastBgraH * dstRatio;
                    cropX = (lastBgraW - cropW) * 0.5;
                } else {
                    cropH = lastBgraW / dstRatio;
                    cropY = (lastBgraH - cropH) * 0.5;
                }
                for (int y = 0; y < TH; ++y) {
                    int sy = std::min(lastBgraH - 1, std::max(0, static_cast<int>(cropY + (y + 0.5) * cropH / TH)));
                    const uint8_t* srcRow = bgra.data() + static_cast<size_t>(sy) * lastBgraW * 4;
                    uint8_t* dstRow = thumb.data() + static_cast<size_t>(y) * TW * 4;
                    for (int x = 0; x < TW; ++x) {
                        int sx = std::min(lastBgraW - 1, std::max(0, static_cast<int>(cropX + (x + 0.5) * cropW / TW)));
                        dstRow[x * 4 + 0] = srcRow[sx * 4 + 0];
                        dstRow[x * 4 + 1] = srcRow[sx * 4 + 1];
                        dstRow[x * 4 + 2] = srcRow[sx * 4 + 2];
                        dstRow[x * 4 + 3] = 255;
                    }
                }
            }
            {
                std::lock_guard<std::mutex> lk(m_thumbMutex);
                m_thumbW         = thumb.empty() ? 0 : TW;
                m_thumbH         = thumb.empty() ? 0 : TH;
                m_lastRecDurSecs = durSecs;
                m_thumbBgra      = std::move(thumb);
            }
        } else {
            DeleteFileW(outPath.c_str());
            finishMsg = L"保存录屏 MP4 失败";
        }
    } while (false);

    if (mfStarted) MFShutdown();
    CoUninitialize();
    m_recording.store(false);

    if (notifyHwnd && IsWindow(notifyHwnd)) {
        auto* heapMsg = new std::wstring(std::move(finishMsg));
        if (!PostMessageW(notifyHwnd, WM_APP_REC_FINISHED, ok ? 1 : 0, reinterpret_cast<LPARAM>(heapMsg))) {
            delete heapMsg;
        }
    }
}

bool CaptureEngine::TakeLastRecThumbnail(int& outW, int& outH, std::vector<uint8_t>& outBgra, uint64_t& outDurSecs) {
    std::lock_guard<std::mutex> lk(m_thumbMutex);
    outDurSecs = m_lastRecDurSecs;
    if (m_thumbW <= 0 || m_thumbH <= 0 || m_thumbBgra.empty()) {
        outW = 0;
        outH = 0;
        outBgra.clear();
        return false;
    }
    outW    = m_thumbW;
    outH    = m_thumbH;
    outBgra = std::move(m_thumbBgra);
    m_thumbW = 0;
    m_thumbH = 0;
    return true;
}

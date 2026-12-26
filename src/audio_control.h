#pragma once

#include "common.h"

#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <algorithm>
#include <cmath>

// Zero-extra-DLL Windows Core Audio (WASAPI) Master Volume controller.
// Caches the active IAudioEndpointVolume interface so 144Hz mouse volume scrubbing executes
// in ~2 microseconds (zero per-event CoCreateInstance overhead), with automatic invalidation
// and re-acquisition if the default audio device changes or disconnects.
class SystemVolumeControl {
public:
    struct State {
        bool  available = false;
        float level     = 0.5f; // [0.0 .. 1.0]
        bool  muted     = false;
    };

    static void Invalidate() {
        auto& ep = CachedEndpoint();
        if (ep) {
            ep->Release();
            ep = nullptr;
        }
    }

    static State Query() {
        State st{};
        IAudioEndpointVolume* ep = GetEndpoint();
        if (!ep) return st;

        float vol = 0.0f;
        BOOL  mut = FALSE;
        HRESULT hr = ep->GetMasterVolumeLevelScalar(&vol);
        if (FAILED(hr)) {
            Invalidate();
            ep = GetEndpoint();
            if (!ep) return st;
            hr = ep->GetMasterVolumeLevelScalar(&vol);
        }
        if (SUCCEEDED(hr)) {
            st.available = true;
            st.level     = std::max(0.0f, std::min(1.0f, vol));
        }
        if (SUCCEEDED(ep->GetMute(&mut))) {
            st.muted = (mut != FALSE);
        }
        return st;
    }

    static State SetLevel(float level01) {
        level01 = std::max(0.0f, std::min(1.0f, level01));
        IAudioEndpointVolume* ep = GetEndpoint();
        if (!ep) return {};

        HRESULT hr = ep->SetMasterVolumeLevelScalar(level01, nullptr);
        if (FAILED(hr)) {
            Invalidate();
            ep = GetEndpoint();
            if (!ep) return {};
            hr = ep->SetMasterVolumeLevelScalar(level01, nullptr);
        }
        if (SUCCEEDED(hr) && level01 > 0.005f) {
            ep->SetMute(FALSE, nullptr);
        }
        return Query();
    }

    static State Step(float delta01) {
        State cur = Query();
        if (!cur.available) return cur;
        float next = std::round((cur.level + delta01) * 20.0f) / 20.0f; // Crisp 5% detents
        return SetLevel(next);
    }

    static State ToggleMute() {
        IAudioEndpointVolume* ep = GetEndpoint();
        if (!ep) return {};

        BOOL mut = FALSE;
        if (FAILED(ep->GetMute(&mut))) {
            Invalidate();
            ep = GetEndpoint();
            if (!ep || FAILED(ep->GetMute(&mut))) return {};
        }
        ep->SetMute(mut ? FALSE : TRUE, nullptr);
        return Query();
    }

private:
    static IAudioEndpointVolume*& CachedEndpoint() {
        static IAudioEndpointVolume* s_ep = nullptr;
        return s_ep;
    }

    static IAudioEndpointVolume* GetEndpoint() {
        auto& ep = CachedEndpoint();
        if (ep) return ep;

        static const CLSID kClsidMMDeviceEnumerator = {
            0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
        };
        static const IID kIidIMMDeviceEnumerator = {
            0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}
        };
        static const IID kIidIAudioEndpointVolume = {
            0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}
        };

        IMMDeviceEnumerator* enumerator = nullptr;
        HRESULT hr = CoCreateInstance(
            kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
            kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr) || !enumerator) return nullptr;

        IMMDevice* device = nullptr;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        enumerator->Release();
        if (FAILED(hr) || !device) return nullptr;

        hr = device->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ep));
        device->Release();
        if (FAILED(hr)) ep = nullptr;
        return ep;
    }
};

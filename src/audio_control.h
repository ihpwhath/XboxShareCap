#pragma once

#include "common.h"

#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <algorithm>
#include <cmath>

// Zero-extra-DLL Windows Core Audio (WASAPI) Master Volume controller.
// Uses standard COM (ole32.dll, already linked) so no new DLLs or runtimes are introduced.
class SystemVolumeControl {
public:
    struct State {
        bool  available = false;
        float level     = 0.5f; // [0.0 .. 1.0]
        bool  muted     = false;
    };

    static State Query() {
        State st{};
        IAudioEndpointVolume* ep = AcquireEndpoint();
        if (!ep) return st;

        float vol = 0.0f;
        BOOL  mut = FALSE;
        if (SUCCEEDED(ep->GetMasterVolumeLevelScalar(&vol))) {
            st.available = true;
            st.level     = std::max(0.0f, std::min(1.0f, vol));
        }
        if (SUCCEEDED(ep->GetMute(&mut))) {
            st.muted = (mut != FALSE);
        }
        ep->Release();
        return st;
    }

    static State SetLevel(float level01) {
        level01 = std::max(0.0f, std::min(1.0f, level01));
        State st{};
        IAudioEndpointVolume* ep = AcquireEndpoint();
        if (!ep) return st;

        if (SUCCEEDED(ep->SetMasterVolumeLevelScalar(level01, nullptr))) {
            // Unmute automatically when user explicitly raises volume above 0
            if (level01 > 0.005f) {
                ep->SetMute(FALSE, nullptr);
            }
        }
        ep->Release();
        return Query();
    }

    static State Step(float delta01) {
        State cur = Query();
        if (!cur.available) return cur;
        float next = std::round((cur.level + delta01) * 20.0f) / 20.0f; // Crisp 5% detents
        return SetLevel(next);
    }

    static State ToggleMute() {
        State st{};
        IAudioEndpointVolume* ep = AcquireEndpoint();
        if (!ep) return st;

        BOOL mut = FALSE;
        if (SUCCEEDED(ep->GetMute(&mut))) {
            ep->SetMute(mut ? FALSE : TRUE, nullptr);
        }
        ep->Release();
        return Query();
    }

private:
    static IAudioEndpointVolume* AcquireEndpoint() {
        // Standard CLSID_MMDeviceEnumerator & IID_IMMDeviceEnumerator / IID_IAudioEndpointVolume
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

        IAudioEndpointVolume* ep = nullptr;
        hr = device->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ep));
        device->Release();
        return SUCCEEDED(hr) ? ep : nullptr;
    }
};

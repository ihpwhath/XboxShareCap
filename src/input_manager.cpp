#include "input_manager.h"

extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <algorithm>

namespace {
constexpr DWORD  MS_VENDOR_ID       = 0x045E;
constexpr USHORT USAGE_PAGE_GENERIC = 0x01;
constexpr USHORT USAGE_GAMEPAD      = 0x05;
constexpr USHORT USAGE_PAGE_CONSUMER = 0x0C;
constexpr USHORT USAGE_CONSUMER_CTL  = 0x01;
constexpr USHORT USAGE_CONSUMER_REC  = 0x00B2; // Xbox Series Share button over BT HID
constexpr USHORT USAGE_CONSUMER_HOME = 0x0223; // Xbox Guide (Home) button over BT HID (AC Home)

constexpr WORD XINPUT_BTN_DPAD_UP    = 0x0001;
constexpr WORD XINPUT_BTN_DPAD_DOWN  = 0x0002;
constexpr WORD XINPUT_BTN_DPAD_LEFT  = 0x0004;
constexpr WORD XINPUT_BTN_DPAD_RIGHT = 0x0008;
constexpr WORD XINPUT_BTN_START      = 0x0010; // Menu
constexpr WORD XINPUT_BTN_BACK       = 0x0020; // View
constexpr WORD XINPUT_BTN_LB         = 0x0100;
constexpr WORD XINPUT_BTN_RB         = 0x0200;
constexpr WORD XINPUT_BTN_GUIDE      = 0x0400; // Guide (via ordinal 100)
constexpr WORD XINPUT_BTN_A          = 0x1000;
constexpr WORD XINPUT_BTN_B          = 0x2000;
constexpr WORD XINPUT_BTN_X          = 0x4000;
constexpr WORD XINPUT_BTN_Y          = 0x8000;

bool IsKnownXboxBluetoothPid(DWORD pid) {
    // 0x0B13 = Xbox Series X|S (BLE), 0x02FD / 0x02E0 = Xbox One S BT,
    // 0x0B20 / 0x0B05 / 0x0B22 = Elite 2 / Adaptive BT
    return pid == 0x0B13 || pid == 0x02FD || pid == 0x02E0 || pid == 0x0B20 || pid == 0x0B22;
}

bool IsKnownXboxUsbOrAdapterPid(DWORD pid) {
    // 0x0B12 = Xbox Series X|S USB, 0x02FF = xboxgip virtual HID facade,
    // 0x02EA / 0x02DD / 0x02E3 / 0x0B00 / 0x0B0A = Xbox One / Elite USB/Adapter
    return pid == 0x0B12 || pid == 0x02FF || pid == 0x02EA || pid == 0x02DD ||
           pid == 0x02E3 || pid == 0x0B00 || pid == 0x0B0A;
}
} // namespace

InputManager::~InputManager() {
    Shutdown();
}

bool InputManager::Initialize(HWND hwnd) {
    m_hwnd = hwnd;
    InitXInput();
    InitGameInput();
    InitRawInput();
    return m_gameInputActive || m_rawInputActive;
}

void InputManager::Shutdown() {
    ShutdownGameInput();
    ShutdownRawInput();
    ShutdownXInput();
    m_hwnd = nullptr;
}

void InputManager::Reinitialize() {
    // Release any stuck virtual down states first
    if (m_rawShareDown && m_hwnd) {
        m_rawShareDown = false;
        PostMessageW(m_hwnd, WM_APP_SHARE_STATE, 0, SRC_RAWINPUT);
    }
    if (m_rawGuideDown && m_hwnd) {
        m_rawGuideDown = false;
        PostMessageW(m_hwnd, WM_APP_GUIDE_STATE, 0, SRC_RAWINPUT);
    }
    if (m_xinputFallbackDown && m_hwnd) {
        m_xinputFallbackDown = false;
        PostMessageW(m_hwnd, WM_APP_SHARE_STATE, 0, SRC_XINPUT);
    }
    if (m_xinputGuideDown && m_hwnd) {
        m_xinputGuideDown = false;
        PostMessageW(m_hwnd, WM_APP_GUIDE_STATE, 0, SRC_XINPUT);
    }
    if (m_hwnd) {
        PostMessageW(m_hwnd, WM_APP_SHARE_STATE, 0, SRC_GAMEINPUT);
        PostMessageW(m_hwnd, WM_APP_GUIDE_STATE, 0, SRC_GAMEINPUT);
    }

    ShutdownGameInput();
    ShutdownRawInput();

    InitGameInput();
    InitRawInput();
}

bool InputManager::InitGameInput() {
    m_gameInputActive  = false;
    m_gameInputMissing = false;

    // Load inbox C:\Windows\System32\GameInput.dll (or installed GameInputRedist)
    m_hGameInputDll = LoadLibraryW(L"GameInput.dll");
    if (!m_hGameInputDll) {
        m_gameInputMissing = true;
        return false;
    }

    // Verify ABI safety: RegisterSystemButtonCallback at vtable slot 10 requires
    // Windows 11 24H2+ (build >= 26031, which includes all Windows 11 LTSC 2024 builds)
    // OR an updated GameInput runtime exporting GameInputInitialize.
    DWORD build = GetRealWindowsBuild();
    bool hasNewApi = (build >= 26031) || (GetProcAddress(m_hGameInputDll, "GameInputInitialize") != nullptr);
    if (!hasNewApi) {
        FreeLibrary(m_hGameInputDll);
        m_hGameInputDll = nullptr;
        m_gameInputMissing = true;
        return false;
    }

    auto pCreate = reinterpret_cast<GameInputCreateFn>(GetProcAddress(m_hGameInputDll, "GameInputCreate"));
    if (!pCreate) {
        FreeLibrary(m_hGameInputDll);
        m_hGameInputDll = nullptr;
        m_gameInputMissing = true;
        return false;
    }

    HRESULT hr = pCreate(&m_gameInput);
    if (FAILED(hr) || !m_gameInput) {
        m_gameInput = nullptr;
        FreeLibrary(m_hGameInputDll);
        m_hGameInputDll = nullptr;
        m_gameInputMissing = true;
        return false;
    }

    // Enable background input + background Guide & Share button events
    m_gameInput->SetFocusPolicy(GameInputEnableBackgroundInput);
    m_gameInput->SetFocusPolicy(static_cast<GameInputFocusPolicy>(
        GameInputEnableBackgroundInput |
        GameInputEnableBackgroundGuideButton |
        GameInputEnableBackgroundShareButton));

    m_giToken = GAMEINPUT_INVALID_CALLBACK_TOKEN_VALUE;
    hr = m_gameInput->RegisterSystemButtonCallback(
        nullptr,
        static_cast<GameInputSystemButtons>(GameInputSystemButtonGuide | GameInputSystemButtonShare),
        this,
        &InputManager::OnGameInputSystemButton,
        &m_giToken);

    if (FAILED(hr)) {
        m_gameInput->Release();
        m_gameInput = nullptr;
        FreeLibrary(m_hGameInputDll);
        m_hGameInputDll = nullptr;
        m_gameInputMissing = true;
        return false;
    }

    m_gameInputActive = true;
    return true;
}

void InputManager::ShutdownGameInput() {
    if (m_gameInput) {
        if (m_giToken != GAMEINPUT_INVALID_CALLBACK_TOKEN_VALUE) {
            m_gameInput->StopCallback(m_giToken);
            m_gameInput->UnregisterCallback(m_giToken, 3000000ULL);
            m_giToken = GAMEINPUT_INVALID_CALLBACK_TOKEN_VALUE;
        }
        m_gameInput->Release();
        m_gameInput = nullptr;
    }
    if (m_hGameInputDll) {
        FreeLibrary(m_hGameInputDll);
        m_hGameInputDll = nullptr;
    }
    m_gameInputActive = false;
}

void CALLBACK InputManager::OnGameInputSystemButton(
    GameInputCallbackToken /*callbackToken*/,
    void* context,
    IGameInputDevice* /*device*/,
    uint64_t /*timestamp*/,
    GameInputSystemButtons currentButtons,
    GameInputSystemButtons previousButtons)
{
    auto* self = static_cast<InputManager*>(context);
    if (!self || !self->m_hwnd) return;

    const bool shareNow  = (currentButtons  & GameInputSystemButtonShare) != 0;
    const bool sharePrev = (previousButtons & GameInputSystemButtonShare) != 0;
    if (shareNow != sharePrev) {
        PostMessageW(self->m_hwnd, WM_APP_SHARE_STATE, shareNow ? 1 : 0, SRC_GAMEINPUT);
    }

    const bool guideNow  = (currentButtons  & GameInputSystemButtonGuide) != 0;
    const bool guidePrev = (previousButtons & GameInputSystemButtonGuide) != 0;
    if (guideNow != guidePrev) {
        PostMessageW(self->m_hwnd, WM_APP_GUIDE_STATE, guideNow ? 1 : 0, SRC_GAMEINPUT);
    }
}

bool InputManager::InitRawInput() {
    m_hidCache.clear();
    m_rawShareDown = false;
    m_rawGuideDown = false;

    if (!m_hwnd) return false;

    RAWINPUTDEVICE rids[2]{};
    // 1. Gamepad collection (Xbox Series BT reports Consumer Record 0x0C/0x00B2 & AC Home 0x0C/0x0223)
    rids[0].usUsagePage = USAGE_PAGE_GENERIC;
    rids[0].usUsage     = USAGE_GAMEPAD;
    rids[0].dwFlags     = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    rids[0].hwndTarget  = m_hwnd;

    // 2. Consumer Control collection (some firmware/BT stacks split Consumer usages into their own TLC)
    rids[1].usUsagePage = USAGE_PAGE_CONSUMER;
    rids[1].usUsage     = USAGE_CONSUMER_CTL;
    rids[1].dwFlags     = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    rids[1].hwndTarget  = m_hwnd;

    if (RegisterRawInputDevices(rids, 2, sizeof(RAWINPUTDEVICE))) {
        m_rawInputActive = true;
        return true;
    }
    if (RegisterRawInputDevices(&rids[0], 1, sizeof(RAWINPUTDEVICE))) {
        m_rawInputActive = true;
        return true;
    }
    m_rawInputActive = false;
    return false;
}

void InputManager::ShutdownRawInput() {
    if (m_rawInputActive) {
        RAWINPUTDEVICE rids[2]{};
        rids[0].usUsagePage = USAGE_PAGE_GENERIC;
        rids[0].usUsage     = USAGE_GAMEPAD;
        rids[0].dwFlags     = RIDEV_REMOVE;
        rids[0].hwndTarget  = nullptr;

        rids[1].usUsagePage = USAGE_PAGE_CONSUMER;
        rids[1].usUsage     = USAGE_CONSUMER_CTL;
        rids[1].dwFlags     = RIDEV_REMOVE;
        rids[1].hwndTarget  = nullptr;

        RegisterRawInputDevices(rids, 2, sizeof(RAWINPUTDEVICE));
    }
    m_hidCache.clear();
    m_rawShareDown   = false;
    m_rawGuideDown   = false;
    m_rawInputActive = false;
}

InputManager::CachedHidDev* InputManager::GetOrCacheHidDevice(HANDLE hDev) {
    auto it = m_hidCache.find(hDev);
    if (it != m_hidCache.end()) {
        return &it->second;
    }

    CachedHidDev entry{};
    RID_DEVICE_INFO info{};
    info.cbSize = sizeof(info);
    UINT infoSize = sizeof(info);
    if (GetRawInputDeviceInfoW(hDev, RIDI_DEVICEINFO, &info, &infoSize) == static_cast<UINT>(-1) ||
        info.dwType != RIM_TYPEHID) {
        auto [ins, _] = m_hidCache.emplace(hDev, std::move(entry));
        return &ins->second;
    }

    entry.vendorId  = info.hid.dwVendorId;
    entry.productId = info.hid.dwProductId;
    entry.usagePage = info.hid.usUsagePage;
    entry.usage     = info.hid.usUsage;

    // For Consumer Control collection, restrict to Microsoft devices (0x045E) so media keyboards never false-trigger
    if (entry.usagePage == USAGE_PAGE_CONSUMER && entry.vendorId != MS_VENDOR_ID) {
        auto [ins, _] = m_hidCache.emplace(hDev, std::move(entry));
        return &ins->second;
    }

    UINT ppdSize = 0;
    if (GetRawInputDeviceInfoW(hDev, RIDI_PREPARSEDDATA, nullptr, &ppdSize) == 0 && ppdSize > 0) {
        entry.preparsed.resize(ppdSize);
        if (GetRawInputDeviceInfoW(hDev, RIDI_PREPARSEDDATA, entry.preparsed.data(), &ppdSize) != static_cast<UINT>(-1)) {
            auto ppd = reinterpret_cast<PHIDP_PREPARSED_DATA>(entry.preparsed.data());

            USHORT capLen = 0;
            NTSTATUS st = HidP_GetSpecificButtonCaps(
                HidP_Input, USAGE_PAGE_CONSUMER, 0, USAGE_CONSUMER_REC, nullptr, &capLen, ppd);
            if (capLen > 0 || st == HIDP_STATUS_BUFFER_TOO_SMALL) {
                entry.hasShare = true;
            }

            capLen = 0;
            st = HidP_GetSpecificButtonCaps(
                HidP_Input, USAGE_PAGE_CONSUMER, 0, USAGE_CONSUMER_HOME, nullptr, &capLen, ppd);
            if (capLen > 0 || st == HIDP_STATUS_BUFFER_TOO_SMALL) {
                entry.hasGuide = true;
            }
        }
    }

    if (!entry.hasShare && !entry.hasGuide) {
        entry.preparsed.clear();
        entry.preparsed.shrink_to_fit();
    }

    auto [ins, _] = m_hidCache.emplace(hDev, std::move(entry));
    return &ins->second;
}

void InputManager::HandleRawInput(HRAWINPUT hRawInput) {
    UINT size = 0;
    if (GetRawInputData(hRawInput, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) {
        return;
    }
    if (m_rawBuf.size() < size) {
        m_rawBuf.resize(size);
    }
    if (GetRawInputData(hRawInput, RID_INPUT, m_rawBuf.data(), &size, sizeof(RAWINPUTHEADER)) != size) {
        return;
    }

    const auto* raw = reinterpret_cast<const RAWINPUT*>(m_rawBuf.data());
    if (raw->header.dwType != RIM_TYPEHID) {
        return;
    }

    CachedHidDev* dev = GetOrCacheHidDevice(raw->header.hDevice);
    if (!dev || (!dev->hasShare && !dev->hasGuide) || dev->preparsed.empty()) {
        return;
    }

    auto ppd = reinterpret_cast<PHIDP_PREPARSED_DATA>(dev->preparsed.data());
    const DWORD reportSize  = raw->data.hid.dwSizeHid;
    const DWORD reportCount = raw->data.hid.dwCount;
    if (reportSize == 0 || reportCount == 0) return;

    const BYTE* base = raw->data.hid.bRawData;
    for (DWORD i = 0; i < reportCount; ++i) {
        const BYTE* report = base + i * reportSize;
        USAGE usages[16]{};
        ULONG usageCount = 16;
        NTSTATUS st = HidP_GetUsages(
            HidP_Input, USAGE_PAGE_CONSUMER, 0,
            usages, &usageCount, ppd,
            reinterpret_cast<PCHAR>(const_cast<BYTE*>(report)),
            reportSize);
        if (st == HIDP_STATUS_SUCCESS) {
            bool sharePressed = false;
            bool guidePressed = false;
            for (ULONG u = 0; u < usageCount; ++u) {
                if (usages[u] == USAGE_CONSUMER_REC)  sharePressed = true;
                if (usages[u] == USAGE_CONSUMER_HOME) guidePressed = true;
            }

            if (dev->hasShare && sharePressed != dev->shareDown) {
                dev->shareDown = sharePressed;
                bool anyDown = false;
                for (const auto& kv : m_hidCache) {
                    if (kv.second.shareDown) { anyDown = true; break; }
                }
                if (anyDown != m_rawShareDown) {
                    m_rawShareDown = anyDown;
                    if (m_hwnd) {
                        PostMessageW(m_hwnd, WM_APP_SHARE_STATE, anyDown ? 1 : 0, SRC_RAWINPUT);
                    }
                }
            }

            if (dev->hasGuide && guidePressed != dev->guideDown) {
                dev->guideDown = guidePressed;
                bool anyGuide = false;
                for (const auto& kv : m_hidCache) {
                    if (kv.second.guideDown) { anyGuide = true; break; }
                }
                if (anyGuide != m_rawGuideDown) {
                    m_rawGuideDown = anyGuide;
                    if (m_hwnd) {
                        PostMessageW(m_hwnd, WM_APP_GUIDE_STATE, anyGuide ? 1 : 0, SRC_RAWINPUT);
                    }
                }
            }
        }
    }
}

void InputManager::HandleDeviceChange(WPARAM wParam, HANDLE hDevice) {
    if (wParam == GIDC_REMOVAL) {
        auto it = m_hidCache.find(hDevice);
        if (it != m_hidCache.end()) {
            bool wasShare = it->second.shareDown;
            bool wasGuide = it->second.guideDown;
            m_hidCache.erase(it);
            if (wasShare && m_rawShareDown) {
                bool anyDown = false;
                for (const auto& kv : m_hidCache) {
                    if (kv.second.shareDown) { anyDown = true; break; }
                }
                if (!anyDown) {
                    m_rawShareDown = false;
                    if (m_hwnd) PostMessageW(m_hwnd, WM_APP_SHARE_STATE, 0, SRC_RAWINPUT);
                }
            }
            if (wasGuide && m_rawGuideDown) {
                bool anyGuide = false;
                for (const auto& kv : m_hidCache) {
                    if (kv.second.guideDown) { anyGuide = true; break; }
                }
                if (!anyGuide) {
                    m_rawGuideDown = false;
                    if (m_hwnd) PostMessageW(m_hwnd, WM_APP_GUIDE_STATE, 0, SRC_RAWINPUT);
                }
            }
        }
    } else if (wParam == GIDC_ARRIVAL) {
        m_hidCache.erase(hDevice);
    }
    if (m_hwnd) {
        PostMessageW(m_hwnd, WM_APP_DEVICE_REFRESH, 0, 0);
    }
}

void InputManager::InitXInput() {
    const wchar_t* dlls[] = { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" };
    for (const wchar_t* name : dlls) {
        m_hXInputDll = LoadLibraryW(name);
        if (m_hXInputDll) break;
    }
    if (!m_hXInputDll) return;

    m_xinputGetState = reinterpret_cast<XInputGetStateFn>(GetProcAddress(m_hXInputDll, "XInputGetState"));
    m_xinputSetState = reinterpret_cast<XInputSetStateFn>(GetProcAddress(m_hXInputDll, "XInputSetState"));
    // Undocumented ordinal 100 exposes the Xbox Guide button (0x0400)
    m_xinputGetEx    = reinterpret_cast<XInputGetStateFn>(GetProcAddress(m_hXInputDll, reinterpret_cast<LPCSTR>(100)));
}

void InputManager::ShutdownXInput() {
    StopHaptics();
    if (m_hXInputDll) {
        FreeLibrary(m_hXInputDll);
        m_hXInputDll = nullptr;
    }
    m_xinputGetState     = nullptr;
    m_xinputGetEx        = nullptr;
    m_xinputSetState     = nullptr;
    m_xinputFallbackDown = false;
    m_xinputGuideDown    = false;
}

void InputManager::SetAllMotors(WORD leftSpeed, WORD rightSpeed) {
    if (!m_xinputSetState || !m_xinputGetState) return;
    XInputVibration vib{leftSpeed, rightSpeed};
    for (DWORD i = 0; i < 4; ++i) {
        XInputStateEx st{};
        if (m_xinputGetState(i, &st) == ERROR_SUCCESS) {
            m_xinputSetState(i, &vib);
        }
    }
    m_motorsRunning = (leftSpeed != 0 || rightSpeed != 0);
}

void InputManager::StopHaptics() {
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_HAPTIC_STEP);
    }
    m_hapticStage = 0;
    if (m_motorsRunning) {
        SetAllMotors(0, 0);
    }
}

void InputManager::PlayHaptic(HapticCue cue) {
    if (!m_hwnd || !m_xinputSetState || !m_xinputGetState) return;
    KillTimer(m_hwnd, TIMER_HAPTIC_STEP);
    m_hapticStage  = 0;
    m_hapticL2     = 0;
    m_hapticR2     = 0;
    m_hapticDur2Ms = 0;

    WORD l1 = 0, r1 = 0;
    UINT d1 = 16;

    switch (cue) {
        case HapticCue::Tick:
            // Ultra-crisp Apple Taptic-like high-frequency click
            l1 = 0; r1 = 10500; d1 = 14;
            m_hapticStage = 1;
            break;
        case HapticCue::Confirm:
            l1 = 7500; r1 = 18500; d1 = 22;
            m_hapticStage = 1;
            break;
        case HapticCue::Shutter:
            // Distinct crisp camera shutter click
            l1 = 9000; r1 = 24000; d1 = 20;
            m_hapticStage = 1;
            break;
        case HapticCue::DoublePulse:
            // Crisp two-beat tactile pulse for recording start/stop
            l1 = 11000; r1 = 22000; d1 = 20;
            m_hapticL2 = 14000; m_hapticR2 = 26000; m_hapticDur2Ms = 24;
            m_hapticStage = 2;
            break;
        case HapticCue::Warning:
            // Low-frequency caution thump
            l1 = 24000; r1 = 7000; d1 = 34;
            m_hapticStage = 1;
            break;
    }

    SetAllMotors(l1, r1);
    SetTimer(m_hwnd, TIMER_HAPTIC_STEP, d1, nullptr);
}

void InputManager::OnHapticTimer() {
    if (!m_hwnd) return;
    KillTimer(m_hwnd, TIMER_HAPTIC_STEP);

    if (m_hapticStage == 2) {
        // End of first beat in DoublePulse -> brief 42ms silent gap
        SetAllMotors(0, 0);
        m_hapticStage = 3;
        SetTimer(m_hwnd, TIMER_HAPTIC_STEP, 42, nullptr);
    } else if (m_hapticStage == 3) {
        // Start second beat
        SetAllMotors(m_hapticL2, m_hapticR2);
        m_hapticStage = 1;
        SetTimer(m_hwnd, TIMER_HAPTIC_STEP, m_hapticDur2Ms > 0 ? m_hapticDur2Ms : 22, nullptr);
    } else {
        m_hapticStage = 0;
        SetAllMotors(0, 0);
    }
}

void InputManager::PollXInputFallback(int fallbackMode, bool pollGuideBackup) {
    auto fn = m_xinputGetEx ? m_xinputGetEx : m_xinputGetState;
    if (!fn) return;

    bool sharePressed = false;
    bool guidePressed = false;

    for (DWORD i = 0; i < 4; ++i) {
        XInputStateEx st{};
        if (fn(i, &st) == ERROR_SUCCESS) {
            WORD b = st.Gamepad.wButtons;
            if (fallbackMode == FALLBACK_VIEW_MENU &&
                (b & (XINPUT_BTN_BACK | XINPUT_BTN_START)) == (XINPUT_BTN_BACK | XINPUT_BTN_START)) {
                sharePressed = true;
            } else if (fallbackMode == FALLBACK_GUIDE && (b & XINPUT_BTN_GUIDE) != 0) {
                sharePressed = true;
            }
            if (pollGuideBackup && (b & XINPUT_BTN_GUIDE) != 0) {
                guidePressed = true;
            }
        }
    }

    if (fallbackMode == FALLBACK_NONE) sharePressed = false;
    if (!pollGuideBackup)              guidePressed = false;

    if (sharePressed != m_xinputFallbackDown) {
        m_xinputFallbackDown = sharePressed;
        if (m_hwnd) {
            PostMessageW(m_hwnd, WM_APP_SHARE_STATE, sharePressed ? 1 : 0, SRC_XINPUT);
        }
    }
    if (guidePressed != m_xinputGuideDown) {
        m_xinputGuideDown = guidePressed;
        if (m_hwnd) {
            PostMessageW(m_hwnd, WM_APP_GUIDE_STATE, guidePressed ? 1 : 0, SRC_XINPUT);
        }
    }
}

void InputManager::ResetOverlayNavState() {
    // Capture current button state as "already held" so opening overlay/browser never fires stale edges
    m_navPrevA = m_navPrevB = m_navPrevX = m_navPrevY = m_navPrevLB = m_navPrevRB = false;
    m_navHeldDir   = OVNAV_NONE;
    m_navDirNextMs = GetTickCount64() + 340;
    auto fn = m_xinputGetState;
    if (!fn) return;
    for (DWORD i = 0; i < 4; ++i) {
        XInputStateEx st{};
        if (fn(i, &st) == ERROR_SUCCESS) {
            WORD b = st.Gamepad.wButtons;
            if (b & XINPUT_BTN_A)  m_navPrevA  = true;
            if (b & XINPUT_BTN_B)  m_navPrevB  = true;
            if (b & XINPUT_BTN_X)  m_navPrevX  = true;
            if (b & XINPUT_BTN_Y)  m_navPrevY  = true;
            if (b & XINPUT_BTN_LB) m_navPrevLB = true;
            if (b & XINPUT_BTN_RB) m_navPrevRB = true;
            if (b & XINPUT_BTN_DPAD_UP)    m_navHeldDir = OVNAV_UP;
            else if (b & XINPUT_BTN_DPAD_DOWN)  m_navHeldDir = OVNAV_DOWN;
            else if (b & XINPUT_BTN_DPAD_LEFT)  m_navHeldDir = OVNAV_LEFT;
            else if (b & XINPUT_BTN_DPAD_RIGHT) m_navHeldDir = OVNAV_RIGHT;
            else if (st.Gamepad.sThumbLY >  18000) m_navHeldDir = OVNAV_UP;
            else if (st.Gamepad.sThumbLY < -18000) m_navHeldDir = OVNAV_DOWN;
            else if (st.Gamepad.sThumbLX < -18000) m_navHeldDir = OVNAV_LEFT;
            else if (st.Gamepad.sThumbLX >  18000) m_navHeldDir = OVNAV_RIGHT;
        }
    }
}

OverlayNavKey InputManager::PollOverlayNav() {
    auto fn = m_xinputGetState;
    if (!fn) return OVNAV_NONE;

    bool btnA = false, btnB = false, btnX = false, btnY = false, btnLB = false, btnRB = false;
    OverlayNavKey curDir = OVNAV_NONE;

    for (DWORD i = 0; i < 4; ++i) {
        XInputStateEx st{};
        if (fn(i, &st) == ERROR_SUCCESS) {
            WORD b = st.Gamepad.wButtons;
            if (b & XINPUT_BTN_A)  btnA  = true;
            if (b & XINPUT_BTN_B)  btnB  = true;
            if (b & XINPUT_BTN_X)  btnX  = true;
            if (b & XINPUT_BTN_Y)  btnY  = true;
            if (b & XINPUT_BTN_LB) btnLB = true;
            if (b & XINPUT_BTN_RB) btnRB = true;

            if (curDir == OVNAV_NONE) {
                if (b & XINPUT_BTN_DPAD_UP)         curDir = OVNAV_UP;
                else if (b & XINPUT_BTN_DPAD_DOWN)  curDir = OVNAV_DOWN;
                else if (b & XINPUT_BTN_DPAD_LEFT)  curDir = OVNAV_LEFT;
                else if (b & XINPUT_BTN_DPAD_RIGHT) curDir = OVNAV_RIGHT;
                else {
                    int lx = static_cast<int>(st.Gamepad.sThumbLX);
                    int ly = static_cast<int>(st.Gamepad.sThumbLY);
                    int ax = lx < 0 ? -lx : lx;
                    int ay = ly < 0 ? -ly : ly;
                    // Dominant-axis stick deadzone (18000) prevents diagonal jitter
                    if (ax > 18000 || ay > 18000) {
                        if (ay >= ax) curDir = (ly > 0) ? OVNAV_UP : OVNAV_DOWN;
                        else          curDir = (lx < 0) ? OVNAV_LEFT : OVNAV_RIGHT;
                    }
                }
            }
        }
    }

    OverlayNavKey result = OVNAV_NONE;
    if      (btnB  && !m_navPrevB)  result = OVNAV_B;
    else if (btnA  && !m_navPrevA)  result = OVNAV_A;
    else if (btnX  && !m_navPrevX)  result = OVNAV_X;
    else if (btnY  && !m_navPrevY)  result = OVNAV_Y;
    else if (btnLB && !m_navPrevLB) result = OVNAV_LB;
    else if (btnRB && !m_navPrevRB) result = OVNAV_RB;

    m_navPrevA  = btnA;
    m_navPrevB  = btnB;
    m_navPrevX  = btnX;
    m_navPrevY  = btnY;
    m_navPrevLB = btnLB;
    m_navPrevRB = btnRB;

    const ULONGLONG now = GetTickCount64();
    if (curDir == OVNAV_NONE) {
        m_navHeldDir   = OVNAV_NONE;
        m_navDirNextMs = 0;
    } else if (curDir != m_navHeldDir) {
        m_navHeldDir   = curDir;
        m_navDirNextMs = now + 320; // Crisp initial repeat delay
        if (result == OVNAV_NONE) result = curDir;
    } else if (now >= m_navDirNextMs) {
        m_navDirNextMs = now + 85;  // Snappy repeat speed for long lists
        if (result == OVNAV_NONE) result = curDir;
    }

    return result;
}

ControllerStatus InputManager::QueryStatus(bool watchdogActive) const {
    ControllerStatus st{};
    st.gameInputActive  = m_gameInputActive;
    st.rawInputActive   = m_rawInputActive;
    st.gameInputMissing = m_gameInputMissing;
    st.watchdogActive   = watchdogActive;

    // 1. Check XInput slots 0..3 for fast, accurate Xbox controller count
    if (m_xinputGetState) {
        for (DWORD i = 0; i < 4; ++i) {
            XInputStateEx xs{};
            if (m_xinputGetState(i, &xs) == ERROR_SUCCESS) {
                st.connected = true;
                st.connectedCount++;
            }
        }
    }

    // 2. Inspect Raw Input HID list (reusing m_devListScratch — zero per-second heap churn)
    UINT numDevs = 0;
    if (GetRawInputDeviceList(nullptr, &numDevs, sizeof(RAWINPUTDEVICELIST)) == 0 && numDevs > 0) {
        if (m_devListScratch.size() < numDevs) {
            m_devListScratch.resize(numDevs);
        }
        if (GetRawInputDeviceList(m_devListScratch.data(), &numDevs, sizeof(RAWINPUTDEVICELIST)) != static_cast<UINT>(-1)) {
            for (UINT i = 0; i < numDevs; ++i) {
                if (m_devListScratch[i].dwType != RIM_TYPEHID) continue;
                RID_DEVICE_INFO info{};
                info.cbSize = sizeof(info);
                UINT cb = sizeof(info);
                if (GetRawInputDeviceInfoW(m_devListScratch[i].hDevice, RIDI_DEVICEINFO, &info, &cb) == static_cast<UINT>(-1)) {
                    continue;
                }
                if (info.hid.dwVendorId == MS_VENDOR_ID &&
                    info.hid.usUsagePage == USAGE_PAGE_GENERIC &&
                    info.hid.usUsage == USAGE_GAMEPAD) {
                    st.connected = true;
                    if (IsKnownXboxBluetoothPid(info.hid.dwProductId)) {
                        st.viaBluetooth = true;
                    } else if (IsKnownXboxUsbOrAdapterPid(info.hid.dwProductId)) {
                        st.viaUsbOrAdapter = true;
                    } else {
                        UINT nameLen = 0;
                        if (GetRawInputDeviceInfoW(m_devListScratch[i].hDevice, RIDI_DEVICENAME, nullptr, &nameLen) == 0 && nameLen > 0) {
                            std::wstring name(nameLen, L'\0');
                            if (GetRawInputDeviceInfoW(m_devListScratch[i].hDevice, RIDI_DEVICENAME, name.data(), &nameLen) != static_cast<UINT>(-1)) {
                                if (name.find(L"BTHLE") != std::wstring::npos || name.find(L"BTHENUM") != std::wstring::npos) {
                                    st.viaBluetooth = true;
                                } else {
                                    st.viaUsbOrAdapter = true;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (st.connected) {
        if (st.viaBluetooth && st.viaUsbOrAdapter) {
            st.deviceHint = L"蓝牙 + USB/接收器";
        } else if (st.viaBluetooth) {
            st.deviceHint = L"蓝牙连接";
        } else if (st.viaUsbOrAdapter) {
            st.deviceHint = L"USB / 无线接收器";
        } else {
            st.deviceHint = L"XInput 手柄";
        }
        if (st.connectedCount == 0) st.connectedCount = 1;
    }

    return st;
}

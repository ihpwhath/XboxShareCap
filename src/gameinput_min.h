#pragma once

// Minimal, verified COM interface definitions for Windows 11 24H2 (SDK 10.0.26100.0)
// inbox C:\Windows\System32\GameInput.dll (v0 IGameInput IID: 11BE2A7E-4254-445A-9C09-FFC40F006918).
// Dynamically loaded at runtime via LoadLibraryW(L"GameInput.dll") - zero import dependency.

#include <windows.h>
#include <unknwn.h>
#include <cstdint>

struct IGameInput;
struct IGameInputDevice;
struct IGameInputReading : public IUnknown {};
struct IGameInputDispatcher;

using GameInputCallbackToken = uint64_t;
inline constexpr GameInputCallbackToken GAMEINPUT_INVALID_CALLBACK_TOKEN_VALUE = 0x0000000000000000ULL;

enum GameInputKind : uint32_t {
    GameInputKindUnknown          = 0x00000000,
    GameInputKindRawDeviceReport  = 0x00000001,
    GameInputKindControllerAxis   = 0x00000002,
    GameInputKindControllerButton = 0x00000004,
    GameInputKindControllerSwitch = 0x00000008,
    GameInputKindController       = 0x0000000E,
    GameInputKindGamepad          = 0x00040000,
};

enum GameInputSystemButtons : uint32_t {
    GameInputSystemButtonNone  = 0x00000000,
    GameInputSystemButtonGuide = 0x00000001,
    GameInputSystemButtonShare = 0x00000002,
};

enum GameInputFocusPolicy : uint32_t {
    GameInputDefaultFocusPolicy               = 0x00000000,
    GameInputDisableBackgroundInput           = 0x00000001,
    GameInputExclusiveForegroundInput         = 0x00000002,
    GameInputDisableBackgroundGuideButton     = 0x00000004,
    GameInputExclusiveForegroundGuideButton   = 0x00000008,
    GameInputDisableBackgroundShareButton     = 0x00000010,
    GameInputExclusiveForegroundShareButton   = 0x00000020,
    GameInputEnableBackgroundInput            = 0x00000040,
    GameInputEnableBackgroundGuideButton      = 0x00000080,
    GameInputEnableBackgroundShareButton      = 0x00000100,
};

using GameInputReadingCallback = void(CALLBACK*)(
    GameInputCallbackToken callbackToken,
    void* context,
    IGameInputReading* reading,
    bool hasOverrunOccurred);

using GameInputDeviceCallback = void(CALLBACK*)(
    GameInputCallbackToken callbackToken,
    void* context,
    IGameInputDevice* device,
    uint64_t timestamp,
    uint32_t currentStatus,
    uint32_t previousStatus);

using GameInputSystemButtonCallback = void(CALLBACK*)(
    GameInputCallbackToken callbackToken,
    void* context,
    IGameInputDevice* device,
    uint64_t timestamp,
    GameInputSystemButtons currentButtons,
    GameInputSystemButtons previousButtons);

using GameInputKeyboardLayoutCallback = void(CALLBACK*)(
    GameInputCallbackToken callbackToken,
    void* context,
    IGameInputDevice* device,
    uint64_t timestamp,
    uint32_t currentLayout,
    uint32_t previousLayout);

struct APP_LOCAL_DEVICE_ID_MIN {
    uint8_t value[32];
};

// Exact vtable matching Windows SDK 10.0.26100.0 GameInput.h (IGameInput v0)
struct IGameInput : public IUnknown {
    virtual uint64_t STDMETHODCALLTYPE GetCurrentTimestamp() = 0;                                         // slot 3
    virtual HRESULT  STDMETHODCALLTYPE GetCurrentReading(uint32_t inputKind, IGameInputDevice* device,
                                                         IGameInputReading** reading) = 0;                // slot 4
    virtual HRESULT  STDMETHODCALLTYPE GetNextReading(IGameInputReading* referenceReading,
                                                      uint32_t inputKind, IGameInputDevice* device,
                                                      IGameInputReading** reading) = 0;                   // slot 5
    virtual HRESULT  STDMETHODCALLTYPE GetPreviousReading(IGameInputReading* referenceReading,
                                                          uint32_t inputKind, IGameInputDevice* device,
                                                          IGameInputReading** reading) = 0;               // slot 6
    virtual HRESULT  STDMETHODCALLTYPE GetTemporalReading(uint64_t timestamp, IGameInputDevice* device,
                                                          IGameInputReading** reading) = 0;               // slot 7
    virtual HRESULT  STDMETHODCALLTYPE RegisterReadingCallback(IGameInputDevice* device,
                                                               uint32_t inputKind, float analogThreshold,
                                                               void* context,
                                                               GameInputReadingCallback callbackFunc,
                                                               GameInputCallbackToken* callbackToken) = 0;// slot 8
    virtual HRESULT  STDMETHODCALLTYPE RegisterDeviceCallback(IGameInputDevice* device,
                                                              uint32_t inputKind, uint32_t statusFilter,
                                                              int32_t enumerationKind, void* context,
                                                              GameInputDeviceCallback callbackFunc,
                                                              GameInputCallbackToken* callbackToken) = 0; // slot 9
    virtual HRESULT  STDMETHODCALLTYPE RegisterSystemButtonCallback(IGameInputDevice* device,
                                                                    GameInputSystemButtons buttonFilter,
                                                                    void* context,
                                                                    GameInputSystemButtonCallback callbackFunc,
                                                                    GameInputCallbackToken* callbackToken) = 0; // slot 10
    virtual HRESULT  STDMETHODCALLTYPE RegisterKeyboardLayoutCallback(IGameInputDevice* device,
                                                                      void* context,
                                                                      GameInputKeyboardLayoutCallback callbackFunc,
                                                                      GameInputCallbackToken* callbackToken) = 0; // slot 11
    virtual void     STDMETHODCALLTYPE StopCallback(GameInputCallbackToken callbackToken) = 0;            // slot 12
    virtual bool     STDMETHODCALLTYPE UnregisterCallback(GameInputCallbackToken callbackToken,
                                                          uint64_t timeoutInMicroseconds) = 0;            // slot 13
    virtual HRESULT  STDMETHODCALLTYPE CreateDispatcher(IGameInputDispatcher** dispatcher) = 0;             // slot 14
    virtual HRESULT  STDMETHODCALLTYPE CreateAggregateDevice(uint32_t inputKind,
                                                             IGameInputDevice** device) = 0;              // slot 15
    virtual HRESULT  STDMETHODCALLTYPE FindDeviceFromId(const APP_LOCAL_DEVICE_ID_MIN* value,
                                                        IGameInputDevice** device) = 0;                   // slot 16
    virtual HRESULT  STDMETHODCALLTYPE FindDeviceFromObject(IUnknown* value,
                                                            IGameInputDevice** device) = 0;               // slot 17
    virtual HRESULT  STDMETHODCALLTYPE FindDeviceFromPlatformHandle(HANDLE value,
                                                                    IGameInputDevice** device) = 0;       // slot 18
    virtual HRESULT  STDMETHODCALLTYPE FindDeviceFromPlatformString(LPCWSTR value,
                                                                    IGameInputDevice** device) = 0;       // slot 19
    virtual HRESULT  STDMETHODCALLTYPE EnableOemDeviceSupport(uint16_t vendorId, uint16_t productId,
                                                              uint8_t interfaceNumber,
                                                              uint8_t collectionNumber) = 0;              // slot 20
    virtual void     STDMETHODCALLTYPE SetFocusPolicy(GameInputFocusPolicy policy) = 0;                   // slot 21
};

using GameInputCreateFn = HRESULT(WINAPI*)(IGameInput** gameInput);

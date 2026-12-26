#pragma once

#include "common.h"

#include <gdiplus.h>
#include <algorithm>
#include <cwctype>
#include <memory>
#include <string>

namespace GfxUtil {

// Cached DPI query (resolves shcore.dll!GetDpiForMonitor ONCE per process — zero repeated LoadLibrary)
inline UINT GetMonitorDpiCached(HMONITOR mon) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static GetDpiForMonitorFn s_fn = []() -> GetDpiForMonitorFn {
        HMODULE h = LoadLibraryW(L"shcore.dll");
        if (!h) return nullptr;
        return reinterpret_cast<GetDpiForMonitorFn>(
            reinterpret_cast<void*>(GetProcAddress(h, "GetDpiForMonitor")));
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

inline UINT GetWindowDpiCached(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static GetDpiForWindowFn s_fn = []() -> GetDpiForWindowFn {
        HMODULE h = GetModuleHandleW(L"user32.dll");
        if (!h) return nullptr;
        return reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(h, "GetDpiForWindow")));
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

// Explicit-lifetime GDI+ resource cache (initialized after GdiplusStartup, destroyed before GdiplusShutdown)
struct SharedResources {
    Gdiplus::FontFamily   uiFamily{L"Microsoft YaHei UI"};
    Gdiplus::StringFormat sfLeft{};
    Gdiplus::StringFormat sfPath{};
    Gdiplus::StringFormat sfRight{};
    Gdiplus::StringFormat sfCenter{};

    SharedResources() {
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        sfPath.SetAlignment(Gdiplus::StringAlignmentNear);
        sfPath.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfPath.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfPath.SetTrimming(Gdiplus::StringTrimmingEllipsisPath);

        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
        sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    }
};

inline SharedResources*& SharedPtr() {
    static SharedResources* s_res = nullptr;
    return s_res;
}

inline void InitSharedResources() {
    if (!SharedPtr()) {
        SharedPtr() = new SharedResources();
    }
}

inline void ShutdownSharedResources() {
    delete SharedPtr();
    SharedPtr() = nullptr;
}

inline const SharedResources& Shared() {
    if (!SharedPtr()) InitSharedResources();
    return *SharedPtr();
}

// Zero-DLL Windows Explorer / macOS Finder natural numeric string comparator:
// Ensures "Game 2" < "Game 10" and "Episode 03" < "Episode 12".
inline int NaturalCompareW(const wchar_t* a, const wchar_t* b) {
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
            const ptrdiff_t aZeros = aDig - aStart;
            const ptrdiff_t bZeros = bDig - bStart;
            if (aZeros != bZeros) return (aZeros < bZeros) ? -1 : 1;
        } else {
            const wint_t ca = towlower(*a);
            const wint_t cb = towlower(*b);
            if (ca != cb) return (ca < cb) ? -1 : 1;
            ++a;
            ++b;
        }
    }
    if (*a == *b) return 0;
    return (*a == L'\0') ? -1 : 1;
}

} // namespace GfxUtil

#pragma once

#include "common.h"

#include <algorithm>
#include <cmath>

// SwiftUI / iOS CASpringAnimation damped harmonic oscillator.
// Exact 2-substep integration — unconditionally stable across 30Hz..360Hz VSync displays.
struct Spring {
    float value    = 0.0f;
    float target   = 0.0f;
    float velocity = 0.0f;

    void Snap(float v) {
        value    = v;
        target   = v;
        velocity = 0.0f;
    }

    bool IsSettled(float epsPos = 0.0008f, float epsVel = 0.004f) const {
        return std::fabs(target - value) <= epsPos && std::fabs(velocity) <= epsVel;
    }

    bool Step(float dt, float response = 0.30f, float damping = 0.82f) {
        if (dt <= 0.0f) return !IsSettled();
        if (dt > 0.033f) dt = 0.033f;

        const float omega = 6.28318530718f / std::max(0.05f, response);
        const float k     = omega * omega;
        const float c     = 2.0f * damping * omega;

        const float subDt = dt * 0.5f;
        for (int i = 0; i < 2; ++i) {
            const float accel = -k * (value - target) - c * velocity;
            velocity += accel * subDt;
            value    += velocity * subDt;
        }

        if (IsSettled()) {
            value    = target;
            velocity = 0.0f;
            return false;
        }
        return true;
    }
};

struct AnimClock {
    LARGE_INTEGER freq{};
    LARGE_INTEGER last{};
    bool          started = false;

    void Reset() {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&last);
        started = true;
    }

    float Tick() {
        if (!started || freq.QuadPart == 0) {
            Reset();
            return 1.0f / 120.0f;
        }
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart);
        last = now;
        if (dt < 0.0005f) dt = 0.0005f;
        if (dt > 0.033f)  dt = 0.033f;
        return dt;
    }
};

// Reliably brings a window to the real OS foreground even when invoked from a background
// GameInput/RawInput/XInput callback while a fullscreen game or Steam Big Picture holds focus.
inline void ForceForegroundWindow(HWND target) {
    if (!target || !IsWindow(target)) return;

    HWND fg = GetForegroundWindow();
    if (fg == target) {
        SetFocus(target);
        return;
    }

    // Grant calling thread legitimate LastInput foreground permission in win32kfull.sys
    // via a zero-delta mouse move (invisible, zero cursor motion, never triggers game Alt menus).
    INPUT zeroMouse{};
    zeroMouse.type       = INPUT_MOUSE;
    zeroMouse.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &zeroMouse, sizeof(INPUT));

    DWORD myTid = GetCurrentThreadId();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;

    // Attach OUR thread (idAttach = myTid) to the current foreground thread (idAttachTo = fgTid)
    bool attached = (fgTid != 0 && fgTid != myTid)
                    ? (AttachThreadInput(myTid, fgTid, TRUE) != FALSE)
                    : false;

    DWORD oldTimeout = 0;
    const bool gotTimeout = (SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &oldTimeout, 0) != FALSE);
    if (gotTimeout && oldTimeout != 0) {
        SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, nullptr, 0);
    }

    LockSetForegroundWindow(LSFW_UNLOCK);
    AllowSetForegroundWindow(ASFW_ANY);

    const LONG_PTR exStyle = GetWindowLongPtrW(target, GWL_EXSTYLE);
    const HWND zOrder = (exStyle & WS_EX_TOPMOST) ? HWND_TOPMOST : HWND_TOP;
    SetWindowPos(target, zOrder, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(target);
    SetForegroundWindow(target);
    SetActiveWindow(target);
    SetFocus(target);

    if (gotTimeout && oldTimeout != 0) {
        SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0,
                              reinterpret_cast<PVOID>(static_cast<ULONG_PTR>(oldTimeout)), 0);
    }

    if (attached) {
        AttachThreadInput(myTid, fgTid, FALSE);
    }

    // Fallback: SwitchToThisWindow performs OS Alt-Tab-class foreground transfer if lock resisted
    if (GetForegroundWindow() != target) {
        using SwitchToThisWindowFn = void(WINAPI*)(HWND, BOOL);
        static SwitchToThisWindowFn s_switch = []() -> SwitchToThisWindowFn {
            HMODULE h = GetModuleHandleW(L"user32.dll");
            return h ? reinterpret_cast<SwitchToThisWindowFn>(
                reinterpret_cast<void*>(GetProcAddress(h, "SwitchToThisWindow"))) : nullptr;
        }();
        if (s_switch) {
            s_switch(target, TRUE);
        }
        SetForegroundWindow(target);
        SetActiveWindow(target);
        SetFocus(target);
    }
}

// Restores foreground focus cleanly back to the previously active game/app window.
inline void RestoreForegroundWindow(HWND prevWnd) {
    if (!prevWnd || !IsWindow(prevWnd) || !IsWindowVisible(prevWnd) || IsIconic(prevWnd)) return;

    DWORD pid = 0;
    DWORD prvTid = GetWindowThreadProcessId(prevWnd, &pid);
    if (pid == GetCurrentProcessId()) {
        SetForegroundWindow(prevWnd);
        SetActiveWindow(prevWnd);
        SetFocus(prevWnd);
        return;
    }

    INPUT zeroMouse{};
    zeroMouse.type       = INPUT_MOUSE;
    zeroMouse.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &zeroMouse, sizeof(INPUT));

    HWND  curFg  = GetForegroundWindow();
    DWORD myTid  = GetCurrentThreadId();
    DWORD curTid = curFg ? GetWindowThreadProcessId(curFg, nullptr) : 0;

    bool att1 = (curTid != 0 && curTid != myTid) ? (AttachThreadInput(myTid, curTid, TRUE) != FALSE) : false;
    bool att2 = (prvTid != 0 && prvTid != myTid && prvTid != curTid)
                ? (AttachThreadInput(myTid, prvTid, TRUE) != FALSE) : false;

    AllowSetForegroundWindow(pid);
    SetForegroundWindow(prevWnd);

    if (att2) AttachThreadInput(myTid, prvTid, FALSE);
    if (att1) AttachThreadInput(myTid, curTid, FALSE);
}

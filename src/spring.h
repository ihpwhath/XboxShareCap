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

// Reliably brings a window to the real foreground even when invoked from a background
// GameInput/XInput callback while a game holds foreground focus.
inline void ForceForegroundWindow(HWND target) {
    if (!target || !IsWindow(target)) return;

    HWND  fg    = GetForegroundWindow();
    DWORD myTid = GetCurrentThreadId();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;

    bool attached = (fgTid != 0 && fgTid != myTid) ? (AttachThreadInput(fgTid, myTid, TRUE) != FALSE) : false;

    AllowSetForegroundWindow(ASFW_ANY);
    BringWindowToTop(target);
    SetWindowPos(target, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(target);
    SetActiveWindow(target);
    SetFocus(target);

    if (attached) {
        AttachThreadInput(fgTid, myTid, FALSE);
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
        SetFocus(target);
    }
}

// Restores foreground focus cleanly back to the previously active game/app window.
inline void RestoreForegroundWindow(HWND prevWnd) {
    if (!prevWnd || !IsWindow(prevWnd) || !IsWindowVisible(prevWnd) || IsIconic(prevWnd)) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(prevWnd, &pid);
    if (pid == GetCurrentProcessId()) return;

    HWND  curFg  = GetForegroundWindow();
    DWORD myTid  = GetCurrentThreadId();
    DWORD curTid = curFg ? GetWindowThreadProcessId(curFg, nullptr) : 0;
    DWORD prvTid = GetWindowThreadProcessId(prevWnd, nullptr);

    bool att1 = (curTid != 0 && curTid != myTid) ? (AttachThreadInput(curTid, myTid, TRUE) != FALSE) : false;
    bool att2 = (prvTid != 0 && prvTid != myTid && prvTid != curTid)
                ? (AttachThreadInput(prvTid, myTid, TRUE) != FALSE) : false;

    SetForegroundWindow(prevWnd);

    if (att2) AttachThreadInput(prvTid, myTid, FALSE);
    if (att1) AttachThreadInput(curTid, myTid, FALSE);
}

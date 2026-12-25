#pragma once

#include "common.h"

#include <algorithm>
#include <cmath>

// SwiftUI / iOS CASpringAnimation damped harmonic oscillator.
// response: natural period in seconds (smaller = snappier, e.g. 0.22..0.38)
// damping:  damping ratio (1.0 = critical / no overshoot, 0.72..0.86 = iOS silky bounce)
struct Spring {
    float value    = 0.0f;
    float target   = 0.0f;
    float velocity = 0.0f;

    void Snap(float v) {
        value    = v;
        target   = v;
        velocity = 0.0f;
    }

    bool IsSettled(float epsPos = 0.0012f, float epsVel = 0.006f) const {
        return std::fabs(target - value) <= epsPos && std::fabs(velocity) <= epsVel;
    }

    // Advances the spring by dt seconds. Returns true if still in motion.
    bool Step(float dt, float response = 0.30f, float damping = 0.82f) {
        if (dt <= 0.0f) return !IsSettled();
        if (dt > 0.033f) dt = 0.033f;

        const float omega = 6.28318530718f / std::max(0.05f, response);
        const float k     = omega * omega;
        const float c     = 2.0f * damping * omega;

        // 2-substep semi-implicit Euler keeps snappy springs unconditionally stable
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

// High-resolution monotonic delta-time clock for silky 60/120/144Hz animation stepping.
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
            return 1.0f / 60.0f;
        }
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart);
        last = now;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.033f) dt = 0.033f;
        return dt;
    }
};

// Reliably brings a topmost window to the real foreground even when invoked from a
// background gamepad press while a game owns foreground focus.
inline void ForceForegroundWindow(HWND target) {
    if (!target || !IsWindow(target)) return;

    HWND  fg    = GetForegroundWindow();
    DWORD myTid = GetCurrentThreadId();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;

    bool attached = false;
    if (fgTid != 0 && fgTid != myTid) {
        attached = (AttachThreadInput(fgTid, myTid, TRUE) != FALSE);
    }

    BringWindowToTop(target);
    SetWindowPos(target, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(target);
    SetActiveWindow(target);
    SetFocus(target);

    if (attached) {
        AttachThreadInput(fgTid, myTid, FALSE);
    }
}

// Restores foreground focus cleanly back to the previously active game/app window.
inline void RestoreForegroundWindow(HWND prevWnd) {
    if (!prevWnd || !IsWindow(prevWnd) || !IsWindowVisible(prevWnd)) return;
    if (IsIconic(prevWnd)) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(prevWnd, &pid);
    if (pid == GetCurrentProcessId()) return;

    HWND  curFg = GetForegroundWindow();
    DWORD myTid = GetCurrentThreadId();
    DWORD curTid = curFg ? GetWindowThreadProcessId(curFg, nullptr) : 0;
    DWORD prvTid = GetWindowThreadProcessId(prevWnd, nullptr);

    bool att1 = (curTid != 0 && curTid != myTid) ? (AttachThreadInput(curTid, myTid, TRUE) != FALSE) : false;
    bool att2 = (prvTid != 0 && prvTid != myTid && prvTid != curTid)
                ? (AttachThreadInput(prvTid, myTid, TRUE) != FALSE) : false;

    SetForegroundWindow(prevWnd);

    if (att2) AttachThreadInput(prvTid, myTid, FALSE);
    if (att1) AttachThreadInput(curTid, myTid, FALSE);
}

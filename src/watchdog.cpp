#include "watchdog.h"
#include "game_freeze.h"

#include <deque>

namespace Watchdog {

namespace {

bool g_sessionEnding = false;

LRESULT CALLBACK GuardianWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_QUERYENDSESSION) {
        return TRUE;
    }
    if (msg == WM_ENDSESSION) {
        if (wParam) {
            g_sessionEnding = true;
            PostQuitMessage(0);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool SpawnWorker(bool minimized, bool recovered, PROCESS_INFORMATION& piOut) {
    std::wstring cmd = L"\"" + GetExePath() + L"\" --worker";
    if (minimized) cmd += L" --minimized";
    if (recovered) cmd += L" --recovered";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    ZeroMemory(&piOut, sizeof(piOut));

    std::wstring mutableCmd = cmd;
    BOOL ok = CreateProcessW(
        nullptr,
        mutableCmd.data(),
        nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW,
        nullptr, nullptr,
        &si, &piOut);
    return ok != FALSE;
}

} // namespace

int RunGuardian(bool startMinimized) {
    // Prevent crash popups in guardian
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, WATCHDOG_MUTEX);
    if (!hMutex) return 1;

    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Already running: if user double-clicked exe (not --minimized), ask existing worker to show Settings
        if (!startMinimized) {
            UINT showMsg = RegisterWindowMessageW(SHOW_UI_MSG_NAME);
            if (showMsg != 0) {
                PostMessageW(HWND_BROADCAST, showMsg, 0, 0);
            }
        }
        CloseHandle(hMutex);
        return 0;
    }

    // Create a tiny hidden window so we receive WM_QUERYENDSESSION / WM_ENDSESSION cleanly on logoff/shutdown
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = GuardianWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"XboxShareCap_GuardianWnd";
    RegisterClassExW(&wc);

    HWND hGuardWnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPED,
                                     0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);

    // Assign worker children to a Job Object so if the guardian is explicitly killed, no orphan worker remains
    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    bool nextMinimized = startMinimized;
    bool nextRecovered = false;
    std::deque<ULONGLONG> crashTicks;

    while (!g_sessionEnding) {
        PROCESS_INFORMATION pi{};
        if (!SpawnWorker(nextMinimized, nextRecovered, pi)) {
            Sleep(2000);
            continue;
        }
        if (hJob) {
            AssignProcessToJobObject(hJob, pi.hProcess);
        }
        CloseHandle(pi.hThread);

        // Block with 0% CPU until either the worker exits OR Windows sends a session-end message
        bool workerExited = false;
        while (!workerExited && !g_sessionEnding) {
            DWORD wait = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, INFINITE, QS_ALLINPUT);
            if (wait == WAIT_OBJECT_0) {
                workerExited = true;
            } else if (wait == WAIT_OBJECT_0 + 1) {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) {
                        g_sessionEnding = true;
                        break;
                    }
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            } else {
                break;
            }
        }

        DWORD exitCode = 0;
        if (workerExited) {
            GetExitCodeProcess(pi.hProcess, &exitCode);
        }
        CloseHandle(pi.hProcess);

        // Ironclad safety: if worker crashed/died while pausing a game, immediately resume it!
        GameFreezeGuard::ResumeFromSharedMemory();

        // Clean exit (user clicked Exit or system shutting down): guardian exits too
        if (g_sessionEnding || exitCode == 0) {
            break;
        }

        // Unexpected exit / crash! Rate-limit rapid crash loops, then relaunch silently into tray
        ULONGLONG now = GetTickCount64();
        crashTicks.push_back(now);
        while (!crashTicks.empty() && (now - crashTicks.front() > 60000ULL)) {
            crashTicks.pop_front();
        }

        DWORD backoffMs = 800;
        if (crashTicks.size() >= 8) {
            backoffMs = 15000;
        } else if (crashTicks.size() >= 4) {
            backoffMs = 4000;
        }

        // Interruptible backoff sleep (respects Windows shutdown)
        ULONGLONG sleepUntil = GetTickCount64() + backoffMs;
        while (!g_sessionEnding && GetTickCount64() < sleepUntil) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { g_sessionEnding = true; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(50);
        }

        nextMinimized = true;
        nextRecovered = true;
    }

    if (hGuardWnd) DestroyWindow(hGuardWnd);
    if (hJob)      CloseHandle(hJob);
    ReleaseMutex(hMutex);
    CloseHandle(hMutex);
    return 0;
}

} // namespace Watchdog

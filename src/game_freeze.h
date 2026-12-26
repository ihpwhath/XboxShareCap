#pragma once

#include "common.h"

#include <string>

// Crash-safe, Watchdog-backed Foreground Game Pause Guard.
// Suspends a foreground single-player game while XboxShareCap Overlay / PadCommander is open
// so games that poll XInputGetState in the background cannot move or receive stray presses.
// Stores { pid, creationTime } in a named shared section so even if the worker crashes or is
// forcefully killed, the Watchdog guardian immediately resumes the process — zero freeze leaks.
class GameFreezeGuard {
public:
    static constexpr wchar_t SHARED_MEM_NAME[] = L"Local\\XboxShareCap_FrozenPid_v1";

    struct SharedRecord {
        volatile LONG pid;
        FILETIME      creationTime;
    };

    GameFreezeGuard()  = default;
    ~GameFreezeGuard() { Shutdown(); }

    void Initialize() {
        if (m_hMap) return;
        m_hMap = CreateFileMappingW(
            INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedRecord), SHARED_MEM_NAME);
        if (m_hMap) {
            m_shared = static_cast<SharedRecord*>(MapViewOfFile(m_hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedRecord)));
        }
        // Recover any stale process from an abrupt prior exit
        ResumeFromSharedMemory();
    }

    void Shutdown() {
        Resume();
        if (m_shared) {
            UnmapViewOfFile(m_shared);
            m_shared = nullptr;
        }
        if (m_hMap) {
            CloseHandle(m_hMap);
            m_hMap = nullptr;
        }
    }

    bool Freeze(DWORD pid, const std::wstring& exeName) {
        if (pid == 0 || pid == GetCurrentProcessId()) return false;
        if (m_frozenPid == pid) return true;
        if (m_frozenPid != 0) Resume();
        if (IsExcludedFromFreeze(exeName)) return false;

        auto fnSuspend = GetNtSuspend();
        if (!fnSuspend) return false;

        HANDLE hProc = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hProc) return false;

        FILETIME ftCreate{}, ftExit{}, ftKern{}, ftUser{};
        if (!GetProcessTimes(hProc, &ftCreate, &ftExit, &ftKern, &ftUser)) {
            CloseHandle(hProc);
            return false;
        }

        // Write shared crash-recovery record BEFORE calling NtSuspendProcess
        if (m_shared) {
            m_shared->creationTime = ftCreate;
            InterlockedExchange(&m_shared->pid, static_cast<LONG>(pid));
        }

        LONG status = fnSuspend(hProc);
        CloseHandle(hProc);

        if (status >= 0) {
            m_frozenPid    = pid;
            m_frozenCreate = ftCreate;
            return true;
        }

        ClearSharedRecord();
        return false;
    }

    void Resume() {
        if (m_frozenPid == 0) {
            ClearSharedRecord();
            return;
        }
        ResumeProcessIfMatches(m_frozenPid, m_frozenCreate);
        m_frozenPid    = 0;
        m_frozenCreate = {};
        ClearSharedRecord();
    }

    void ClearIfPidTerminated(DWORD pid) {
        if (m_frozenPid == pid) {
            m_frozenPid    = 0;
            m_frozenCreate = {};
            ClearSharedRecord();
        }
    }

    DWORD GetFrozenPid() const { return m_frozenPid; }

    // Safe to call from Watchdog guardian or WorkerUnhandledExceptionFilter!
    static void ResumeFromSharedMemory() {
        HANDLE hMap = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SHARED_MEM_NAME);
        if (!hMap) return;
        auto* rec = static_cast<SharedRecord*>(MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedRecord)));
        if (rec) {
            DWORD pid = static_cast<DWORD>(InterlockedExchange(&rec->pid, 0));
            FILETIME ct = rec->creationTime;
            rec->creationTime = {};
            if (pid != 0 && pid != GetCurrentProcessId()) {
                ResumeProcessIfMatches(pid, ct);
            }
            UnmapViewOfFile(rec);
        }
        CloseHandle(hMap);
    }

    static bool IsExcludedFromFreeze(const std::wstring& exeName) {
        if (exeName.empty()) return true;
        static const wchar_t* kExcluded[] = {
            // Core Windows OS & Shell
            L"explorer.exe", L"dwm.exe", L"csrss.exe", L"winlogon.exe", L"wininit.exe",
            L"lsass.exe", L"services.exe", L"smss.exe", L"sihost.exe", L"audiodg.exe",
            L"shellexperiencehost.exe", L"startmenuexperiencehost.exe", L"searchhost.exe",
            L"searchapp.exe", L"lockapp.exe", L"textinputhost.exe", L"applicationframehost.exe",
            L"taskmgr.exe", L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"windowsterminal.exe",
            L"conhost.exe", L"msiexec.exe", L"mmc.exe", L"regedit.exe", L"systemsettings.exe",
            // NVIDIA / Capture / Overlay / Launchers / Chat / Browsers
            L"nvcontainer.exe", L"nvidia overlay.exe", L"nvidia share.exe", L"nvidia app.exe",
            L"steam.exe", L"steamwebhelper.exe", L"epicgameslauncher.exe", L"eadesktop.exe",
            L"upc.exe", L"battle.net.exe", L"playnite.desktopapp.exe", L"playnite.fullscreenapp.exe",
            L"discord.exe", L"obs64.exe", L"obs32.exe",
            L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe",
            L"code.exe", L"devenv.exe", L"notepad.exe", L"notepad++.exe",
            L"wechat.exe", L"weixin.exe", L"qq.exe", L"telegram.exe",
        };
        for (const wchar_t* ex : kExcluded) {
            if (_wcsicmp(exeName.c_str(), ex) == 0) return true;
        }
        return false;
    }

private:
    using NtProcessFn = LONG(NTAPI*)(HANDLE);

    static NtProcessFn GetNtSuspend() {
        static NtProcessFn s_fn = []() -> NtProcessFn {
            HMODULE h = GetModuleHandleW(L"ntdll.dll");
            return h ? reinterpret_cast<NtProcessFn>(
                reinterpret_cast<void*>(GetProcAddress(h, "NtSuspendProcess"))) : nullptr;
        }();
        return s_fn;
    }

    static NtProcessFn GetNtResume() {
        static NtProcessFn s_fn = []() -> NtProcessFn {
            HMODULE h = GetModuleHandleW(L"ntdll.dll");
            return h ? reinterpret_cast<NtProcessFn>(
                reinterpret_cast<void*>(GetProcAddress(h, "NtResumeProcess"))) : nullptr;
        }();
        return s_fn;
    }

    static void ResumeProcessIfMatches(DWORD pid, FILETIME expectedCreate) {
        auto fnResume = GetNtResume();
        if (!fnResume || pid == 0) return;
        HANDLE hProc = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hProc) return;

        FILETIME ftCreate{}, ftExit{}, ftKern{}, ftUser{};
        bool match = (expectedCreate.dwLowDateTime == 0 && expectedCreate.dwHighDateTime == 0);
        if (!match && GetProcessTimes(hProc, &ftCreate, &ftExit, &ftKern, &ftUser)) {
            match = (ftCreate.dwLowDateTime == expectedCreate.dwLowDateTime &&
                     ftCreate.dwHighDateTime == expectedCreate.dwHighDateTime);
        }
        if (match) {
            fnResume(hProc);
        }
        CloseHandle(hProc);
    }

    void ClearSharedRecord() {
        if (m_shared) {
            InterlockedExchange(&m_shared->pid, 0);
            m_shared->creationTime = {};
        }
    }

    HANDLE        m_hMap         = nullptr;
    SharedRecord* m_shared       = nullptr;
    DWORD         m_frozenPid    = 0;
    FILETIME      m_frozenCreate{};
};

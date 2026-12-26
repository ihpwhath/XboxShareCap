#include "config.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <cwctype>

namespace {

constexpr wchar_t RUN_REG_SUBKEY[]          = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t APPROVED_RUN_SUBKEY[]     = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t APPROVED_STARTUP_SUBKEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";
constexpr wchar_t RUN_REG_VALUE[]           = L"XboxShareCap";
constexpr wchar_t STARTUP_LNK_NAME[]        = L"XboxShareCap.lnk";
constexpr wchar_t SCHTASK_NAME[]            = L"XboxShareCapAutoStart";

enum AutoStartMethod : int {
    ASM_NONE     = 0,
    ASM_RUN      = 1,
    ASM_SHORTCUT = 2,
    ASM_TASK     = 3,
};

bool IsDirectoryWritable(const std::wstring& dir) {
    std::wstring probe = dir + L"\\.__xboxsharecap_probe.tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    return false;
}

std::wstring GetAppDataDir() {
    PWSTR path = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path)) && path) {
        dir = std::wstring(path) + L"\\XboxShareCap";
        CoTaskMemFree(path);
    } else {
        dir = GetExeDir();
    }
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return dir;
}

std::wstring ReadIniString(const wchar_t* section, const wchar_t* key, const std::wstring& iniPath) {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetPrivateProfileStringW(section, key, L"", buf, static_cast<DWORD>(std::size(buf)), iniPath.c_str());
    return std::wstring(buf, n);
}

std::wstring ToLowerCopy(std::wstring s) {
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}

bool ContainsMinimizedArg(const std::wstring& s) {
    std::wstring low = ToLowerCopy(s);
    return low.find(L"--minimized") != std::wstring::npos ||
           low.find(L"/minimized")  != std::wstring::npos ||
           low.find(L"--silent")    != std::wstring::npos ||
           low.find(L"--autostart") != std::wstring::npos;
}

std::wstring ExpectedRunCommand() {
    return L"\"" + GetExePath() + L"\" --minimized";
}

bool IsProcessElevated() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken) || !hToken) {
        return false;
    }
    TOKEN_ELEVATION elev{};
    DWORD cb = sizeof(elev);
    bool elevated = (GetTokenInformation(hToken, TokenElevation, &elev, cb, &cb) != FALSE &&
                     elev.TokenIsElevated != 0);
    CloseHandle(hToken);
    return elevated;
}

// ============================================================================
// Windows 10/11 Task Manager StartupApproved helpers
// ============================================================================
bool IsStartupApprovedEnabled(const wchar_t* subkey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return true; // Absent means enabled by default
    }
    BYTE data[32]{};
    DWORD cb = sizeof(data);
    DWORD type = 0;
    LONG st = RegQueryValueExW(hKey, valueName, nullptr, &type, data, &cb);
    RegCloseKey(hKey);
    if (st != ERROR_SUCCESS || type != REG_BINARY || cb == 0) {
        return true;
    }
    // Windows marks approved/enabled startup items with leading byte 0x02 or 0x06;
    // disabled items have odd leading bytes (0x03, 0x01, 0x07, ...).
    return (data[0] == 0x02 || data[0] == 0x06);
}

void MarkStartupApprovedEnabled(const wchar_t* subkey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        static constexpr BYTE kEnabled[12] = { 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        RegSetValueExW(hKey, valueName, 0, REG_BINARY, kEnabled, sizeof(kEnabled));
        RegCloseKey(hKey);
    }
}

void DeleteStartupApprovedValue(const wchar_t* subkey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        RegDeleteValueW(hKey, valueName);
        RegCloseKey(hKey);
    }
}

// ============================================================================
// Method 1: HKCU\...\Run
// ============================================================================
bool QueryRegistryRun(std::wstring& outVal) {
    outVal.clear();
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_SUBKEY, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    wchar_t val[MAX_PATH * 4]{};
    DWORD cb = sizeof(val);
    DWORD type = 0;
    bool ok = (RegQueryValueExW(hKey, RUN_REG_VALUE, nullptr, &type,
                                reinterpret_cast<LPBYTE>(val), &cb) == ERROR_SUCCESS &&
               (type == REG_SZ || type == REG_EXPAND_SZ) && val[0] != L'\0');
    RegCloseKey(hKey);
    if (ok) outVal = val;
    return ok;
}

bool WriteRegistryRun(const std::wstring& cmd) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_REG_SUBKEY, 0, nullptr, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG status = RegSetValueExW(hKey, RUN_REG_VALUE, 0, REG_SZ,
                                 reinterpret_cast<const BYTE*>(cmd.c_str()),
                                 static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);
    if (status != ERROR_SUCCESS) return false;

    MarkStartupApprovedEnabled(APPROVED_RUN_SUBKEY, RUN_REG_VALUE);

    // Read-back verification (catches silent AV/security interceptions)
    std::wstring verify;
    return QueryRegistryRun(verify) && (_wcsicmp(verify.c_str(), cmd.c_str()) == 0);
}

bool DeleteRegistryRun() {
    HKEY hKey = nullptr;
    LONG status = ERROR_SUCCESS;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_SUBKEY, 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        status = RegDeleteValueW(hKey, RUN_REG_VALUE);
        if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
        RegCloseKey(hKey);
    }
    DeleteStartupApprovedValue(APPROVED_RUN_SUBKEY, RUN_REG_VALUE);
    return status == ERROR_SUCCESS;
}

// ============================================================================
// Method 2: Windows Startup Folder (shell:startup\XboxShareCap.lnk)
// ============================================================================
std::wstring GetStartupShortcutPath() {
    PWSTR path = nullptr;
    std::wstring lnk;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &path)) && path) {
        lnk = std::wstring(path) + L"\\" + STARTUP_LNK_NAME;
        CoTaskMemFree(path);
    }
    return lnk;
}

bool ReadStartupShortcut(std::wstring& outTarget, std::wstring& outArgs) {
    outTarget.clear();
    outArgs.clear();
    std::wstring lnk = GetStartupShortcutPath();
    if (lnk.empty() || GetFileAttributesW(lnk.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&psl))) || !psl) {
        return true; // File exists even if COM unavailable
    }

    IPersistFile* ppf = nullptr;
    bool loaded = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
        if (SUCCEEDED(ppf->Load(lnk.c_str(), STGM_READ))) {
            wchar_t tgt[MAX_PATH * 4]{};
            wchar_t arg[MAX_PATH * 2]{};
            if (SUCCEEDED(psl->GetPath(tgt, static_cast<int>(std::size(tgt)), nullptr, SLGP_RAWPATH))) {
                outTarget = tgt;
            }
            if (SUCCEEDED(psl->GetArguments(arg, static_cast<int>(std::size(arg))))) {
                outArgs = arg;
            }
            loaded = true;
        }
        ppf->Release();
    }
    psl->Release();
    return loaded || (GetFileAttributesW(lnk.c_str()) != INVALID_FILE_ATTRIBUTES);
}

bool CreateStartupShortcut(const std::wstring& exePath) {
    std::wstring lnk = GetStartupShortcutPath();
    if (lnk.empty()) return false;

    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&psl))) || !psl) {
        return false;
    }

    psl->SetPath(exePath.c_str());
    psl->SetArguments(L"--minimized");
    psl->SetWorkingDirectory(GetExeDir().c_str());
    psl->SetIconLocation(exePath.c_str(), 0);
    psl->SetDescription(L"XboxShareCap Silent AutoStart");

    bool ok = false;
    IPersistFile* ppf = nullptr;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnk.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();

    if (ok) {
        MarkStartupApprovedEnabled(APPROVED_STARTUP_SUBKEY, STARTUP_LNK_NAME);
        ok = (GetFileAttributesW(lnk.c_str()) != INVALID_FILE_ATTRIBUTES);
    }
    return ok;
}

void DeleteStartupShortcut() {
    std::wstring lnk = GetStartupShortcutPath();
    if (!lnk.empty()) {
        DeleteFileW(lnk.c_str());
    }
    DeleteStartupApprovedValue(APPROVED_STARTUP_SUBKEY, STARTUP_LNK_NAME);
}

// ============================================================================
// Method 3: Elevated Logon Scheduled Task (when user runs exe as Administrator)
// Uses XML so Chinese/spaced paths, battery mode, and unlimited runtime work cleanly.
// ============================================================================
std::wstring XmlEscape(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 16);
    for (wchar_t c : s) {
        switch (c) {
            case L'&':  out += L"&amp;";  break;
            case L'<':  out += L"&lt;";   break;
            case L'>':  out += L"&gt;";   break;
            case L'"':  out += L"&quot;"; break;
            case L'\'': out += L"&apos;"; break;
            default:    out.push_back(c); break;
        }
    }
    return out;
}

bool RunSchtasksSilent(const std::wstring& args) {
    wchar_t sysDir[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring schtasks = (n > 0) ? (std::wstring(sysDir, n) + L"\\schtasks.exe") : L"schtasks.exe";
    std::wstring cmd = L"\"" + schtasks + L"\" " + args;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};

    std::wstring mutableCmd = cmd;
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }

    DWORD wait = WaitForSingleObject(pi.hProcess, 6000);
    DWORD exitCode = 1;
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exitCode);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (wait == WAIT_OBJECT_0 && exitCode == 0);
}

bool CreateElevatedLogonTask(const std::wstring& exePath) {
    wchar_t tmpDir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tmpDir) == 0) return false;
    std::wstring xmlPath = std::wstring(tmpDir) + L"XboxShareCap_AutoStartTask.xml";

    std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <RegistrationInfo>\r\n"
        L"    <Description>XboxShareCap Silent Background Service</Description>\r\n"
        L"  </RegistrationInfo>\r\n"
        L"  <Triggers>\r\n"
        L"    <LogonTrigger>\r\n"
        L"      <Enabled>true</Enabled>\r\n"
        L"    </LogonTrigger>\r\n"
        L"  </Triggers>\r\n"
        L"  <Principals>\r\n"
        L"    <Principal id=\"Author\">\r\n"
        L"      <LogonType>InteractiveToken</LogonType>\r\n"
        L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
        L"    </Principal>\r\n"
        L"  </Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"    <Priority>7</Priority>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\">\r\n"
        L"    <Exec>\r\n"
        L"      <Command>" + XmlEscape(exePath) + L"</Command>\r\n"
        L"      <Arguments>--minimized</Arguments>\r\n"
        L"      <WorkingDirectory>" + XmlEscape(GetExeDir()) + L"</WorkingDirectory>\r\n"
        L"    </Exec>\r\n"
        L"  </Actions>\r\n"
        L"</Task>\r\n";

    HANDLE hFile = CreateFileW(xmlPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    const WORD bom = 0xFEFF;
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, &bom, sizeof(bom), &written, nullptr) &&
              WriteFile(hFile, xml.c_str(), static_cast<DWORD>(xml.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(hFile);

    bool created = false;
    if (ok) {
        created = RunSchtasksSilent(L"/Create /TN \"" + std::wstring(SCHTASK_NAME) +
                                    L"\" /XML \"" + xmlPath + L"\" /F");
    }
    DeleteFileW(xmlPath.c_str());
    return created;
}

void DeleteElevatedLogonTask() {
    RunSchtasksSilent(L"/Delete /TN \"" + std::wstring(SCHTASK_NAME) + L"\" /F");
}

bool QueryElevatedLogonTaskExists() {
    return RunSchtasksSilent(L"/Query /TN \"" + std::wstring(SCHTASK_NAME) + L"\"");
}

void PersistAutoStartMethod(int method) {
    std::wstring ini = Config::GetConfigFilePath();
    std::wstring str = std::to_wstring(method);
    WritePrivateProfileStringW(L"General", L"AutoStartMethod", str.c_str(), ini.c_str());
}

int ReadPersistedAutoStartMethod() {
    std::wstring ini = Config::GetConfigFilePath();
    return static_cast<int>(GetPrivateProfileIntW(L"General", L"AutoStartMethod", ASM_NONE, ini.c_str()));
}

} // namespace

namespace Config {

std::wstring GetConfigFilePath() {
    std::wstring exeDir = GetExeDir();
    std::wstring portableIni = exeDir + L"\\XboxShareCap.ini";
    if (GetFileAttributesW(portableIni.c_str()) != INVALID_FILE_ATTRIBUTES || IsDirectoryWritable(exeDir)) {
        return portableIni;
    }
    return GetAppDataDir() + L"\\XboxShareCap.ini";
}

bool IsAutoStartEnabled() {
    // 1. Check HKCU\...\Run (must also be approved in Task Manager StartupApproved)
    std::wstring runVal;
    if (QueryRegistryRun(runVal) && IsStartupApprovedEnabled(APPROVED_RUN_SUBKEY, RUN_REG_VALUE)) {
        return true;
    }

    // 2. Check Windows Startup Folder shortcut (.lnk)
    std::wstring lnkTarget, lnkArgs;
    if (ReadStartupShortcut(lnkTarget, lnkArgs) &&
        IsStartupApprovedEnabled(APPROVED_STARTUP_SUBKEY, STARTUP_LNK_NAME)) {
        return true;
    }

    // 3. Check Elevated Logon Task (only spawn schtasks if previously configured as ASM_TASK)
    if (ReadPersistedAutoStartMethod() == ASM_TASK && QueryElevatedLogonTaskExists()) {
        return true;
    }

    return false;
}

bool SetAutoStartEnabled(bool enable) {
    const std::wstring exePath = GetExePath();
    const std::wstring runCmd  = ExpectedRunCommand();

    if (!enable) {
        const bool hadTask = (ReadPersistedAutoStartMethod() == ASM_TASK) || IsProcessElevated();
        DeleteRegistryRun();
        DeleteStartupShortcut();
        if (hadTask) DeleteElevatedLogonTask();
        PersistAutoStartMethod(ASM_NONE);
        return !IsAutoStartEnabled();
    }

    // Enabling silent boot auto-start (--minimized):
    // A) If running as Administrator, HKCU\Run and shell:startup are silently skipped by Windows UAC;
    //    register an XML Logon Scheduled Task with HighestAvailable so it ALWAYS launches silently!
    if (IsProcessElevated()) {
        if (CreateElevatedLogonTask(exePath)) {
            DeleteRegistryRun();
            DeleteStartupShortcut();
            PersistAutoStartMethod(ASM_TASK);
            return true;
        }
    }

    // B) Standard user primary method: HKCU\...\Run + explicit StartupApproved enabled + read-back verify
    if (WriteRegistryRun(runCmd)) {
        DeleteStartupShortcut(); // Prevent duplicate or non-minimized manual startup shortcut
        if (ReadPersistedAutoStartMethod() == ASM_TASK) DeleteElevatedLogonTask();
        PersistAutoStartMethod(ASM_RUN);
        return true;
    }

    // C) Automatic fallback if security software blocked HKCU\...\Run: shell:startup\XboxShareCap.lnk
    if (CreateStartupShortcut(exePath)) {
        DeleteRegistryRun();
        if (ReadPersistedAutoStartMethod() == ASM_TASK) DeleteElevatedLogonTask();
        PersistAutoStartMethod(ASM_SHORTCUT);
        return true;
    }

    PersistAutoStartMethod(ASM_NONE);
    return false;
}

AppConfig Load() {
    AppConfig cfg{};
    std::wstring ini = GetConfigFilePath();

    cfg.enableLongPressRec = GetPrivateProfileIntW(L"General", L"EnableLongPressRec", 1, ini.c_str()) != 0;
    cfg.showNotifications  = GetPrivateProfileIntW(L"General", L"ShowNotifications",  1, ini.c_str()) != 0;
    cfg.enableHaptics      = GetPrivateProfileIntW(L"General", L"EnableHaptics",      1, ini.c_str()) != 0;
    cfg.longPressMs        = std::clamp<int>(
        static_cast<int>(GetPrivateProfileIntW(L"General", L"LongPressMs", 600, ini.c_str())), 300, 2000);
    cfg.fallbackMode       = std::clamp<int>(
        static_cast<int>(GetPrivateProfileIntW(L"General", L"FallbackMode", FALLBACK_NONE, ini.c_str())),
        FALLBACK_NONE, FALLBACK_GUIDE);

    cfg.leftPaneDir        = ReadIniString(L"PadCommander", L"LeftPaneDir",  ini);
    cfg.rightPaneDir       = ReadIniString(L"PadCommander", L"RightPaneDir", ini);

    // Check real OS auto-start state AND auto-heal stale paths / missing --minimized flag!
    const std::wstring expectedCmd = ExpectedRunCommand();
    const std::wstring exePath     = GetExePath();

    std::wstring runVal;
    const bool hasRun = QueryRegistryRun(runVal) &&
                        IsStartupApprovedEnabled(APPROVED_RUN_SUBKEY, RUN_REG_VALUE);

    std::wstring lnkTarget, lnkArgs;
    const bool hasLnk = ReadStartupShortcut(lnkTarget, lnkArgs) &&
                        IsStartupApprovedEnabled(APPROVED_STARTUP_SUBKEY, STARTUP_LNK_NAME);

    const bool hasTask = (ReadPersistedAutoStartMethod() == ASM_TASK) && QueryElevatedLogonTaskExists();

    if (hasRun || hasLnk || hasTask) {
        cfg.autoStart = true;

        // Auto-heal if exe moved to a new folder, if running elevated now, or if --minimized was missing
        bool needsHeal = false;
        if (IsProcessElevated() && !hasTask) {
            needsHeal = true;
        } else if (hasRun && (_wcsicmp(runVal.c_str(), expectedCmd.c_str()) != 0 || !ContainsMinimizedArg(runVal))) {
            needsHeal = true;
        } else if (hasLnk && !hasRun &&
                   (_wcsicmp(lnkTarget.c_str(), exePath.c_str()) != 0 || !ContainsMinimizedArg(lnkArgs))) {
            needsHeal = true;
        } else if (hasRun && hasLnk) {
            // Remove duplicate startup entry so Windows won't launch twice
            needsHeal = true;
        }

        if (needsHeal) {
            SetAutoStartEnabled(true);
        }
    } else {
        cfg.autoStart = false;
    }

    return cfg;
}

bool Save(const AppConfig& cfg, bool syncAutoStart) {
    std::wstring ini = GetConfigFilePath();

    WritePrivateProfileStringW(L"General", L"EnableLongPressRec", cfg.enableLongPressRec ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"General", L"ShowNotifications",  cfg.showNotifications  ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"General", L"EnableHaptics",      cfg.enableHaptics      ? L"1" : L"0", ini.c_str());

    std::wstring lpStr = std::to_wstring(cfg.longPressMs);
    std::wstring fbStr = std::to_wstring(cfg.fallbackMode);
    WritePrivateProfileStringW(L"General", L"LongPressMs",  lpStr.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"General", L"FallbackMode", fbStr.c_str(), ini.c_str());

    WritePrivateProfileStringW(L"PadCommander", L"LeftPaneDir",  cfg.leftPaneDir.c_str(),  ini.c_str());
    WritePrivateProfileStringW(L"PadCommander", L"RightPaneDir", cfg.rightPaneDir.c_str(), ini.c_str());

    return syncAutoStart ? SetAutoStartEnabled(cfg.autoStart) : true;
}

} // namespace Config

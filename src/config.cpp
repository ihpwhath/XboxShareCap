#include "config.h"

#include <shlobj.h>
#include <shlwapi.h>

namespace Config {

static constexpr wchar_t RUN_KEY[]       = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t RUN_VAL_NAME[]  = L"XboxShareCap";
static constexpr wchar_t INI_SECTION[]   = L"Settings";

std::wstring GetDefaultPicturesDir() {
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &path)) && path) {
        std::wstring result(path);
        CoTaskMemFree(path);
        return result;
    }
    wchar_t profile[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) > 0) {
        return std::wstring(profile) + L"\\Pictures";
    }
    return GetExeDir();
}

static bool IsDirectoryWritable(const std::wstring& dir) {
    std::wstring probe = dir + L"\\.xboxsharecap_write_test.tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    return false;
}

std::wstring GetConfigFilePath() {
    // Portable-first: keep XboxShareCap.ini next to the .exe if writable
    std::wstring exeDir = GetExeDir();
    std::wstring localIni = exeDir + L"\\XboxShareCap.ini";
    if (GetFileAttributesW(localIni.c_str()) != INVALID_FILE_ATTRIBUTES || IsDirectoryWritable(exeDir)) {
        return localIni;
    }
    // Fallback to %APPDATA%\XboxShareCap\XboxShareCap.ini (e.g. if placed in Program Files)
    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        std::wstring dir = std::wstring(appData) + L"\\XboxShareCap";
        CoTaskMemFree(appData);
        EnsureDirectoryExists(dir);
        return dir + L"\\XboxShareCap.ini";
    }
    return localIni;
}

bool EnsureDirectoryExists(const std::wstring& dir) {
    if (dir.empty()) return false;
    int r = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return (r == ERROR_SUCCESS || r == ERROR_ALREADY_EXISTS || r == ERROR_FILE_EXISTS);
}

bool IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    LONG rc = RegQueryValueExW(hKey, RUN_VAL_NAME, nullptr, &type, nullptr, &cb);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(wchar_t));
}

bool SetAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, nullptr, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG rc = ERROR_SUCCESS;
    if (enable) {
        std::wstring cmd = L"\"" + GetExePath() + L"\" --minimized";
        DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(hKey, RUN_VAL_NAME, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()), bytes);
    } else {
        rc = RegDeleteValueW(hKey, RUN_VAL_NAME);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS);
}

AppConfig Load() {
    AppConfig cfg;
    cfg.saveDir = GetDefaultPicturesDir();

    std::wstring ini = GetConfigFilePath();
    wchar_t dirBuf[MAX_PATH * 2]{};
    DWORD n = GetPrivateProfileStringW(INI_SECTION, L"SaveDir", cfg.saveDir.c_str(),
                                       dirBuf, static_cast<DWORD>(std::size(dirBuf)), ini.c_str());
    if (n > 0) {
        cfg.saveDir.assign(dirBuf, n);
    }

    cfg.enableLongPressRec = GetPrivateProfileIntW(INI_SECTION, L"EnableLongPressRec", 1, ini.c_str()) != 0;
    cfg.recordSystemAudio  = GetPrivateProfileIntW(INI_SECTION, L"RecordSystemAudio",  1, ini.c_str()) != 0;
    cfg.showNotifications  = GetPrivateProfileIntW(INI_SECTION, L"ShowNotifications",  1, ini.c_str()) != 0;
    cfg.recordFps          = GetPrivateProfileIntW(INI_SECTION, L"RecordFps",         30, ini.c_str());
    if (cfg.recordFps != 30 && cfg.recordFps != 60) cfg.recordFps = 30;
    cfg.longPressMs        = GetPrivateProfileIntW(INI_SECTION, L"LongPressMs",      600, ini.c_str());
    if (cfg.longPressMs < 250 || cfg.longPressMs > 3000) cfg.longPressMs = 600;
    cfg.fallbackMode       = GetPrivateProfileIntW(INI_SECTION, L"FallbackMode",       0, ini.c_str());
    if (cfg.fallbackMode < 0 || cfg.fallbackMode > FALLBACK_GUIDE) cfg.fallbackMode = FALLBACK_NONE;

    // Authoritative auto-start state comes from the Windows Run registry key (default OFF)
    cfg.autoStart = IsAutoStartEnabled();
    return cfg;
}

bool Save(const AppConfig& cfg) {
    std::wstring ini = GetConfigFilePath();
    WritePrivateProfileStringW(INI_SECTION, L"SaveDir",            cfg.saveDir.c_str(), ini.c_str());
    WritePrivateProfileStringW(INI_SECTION, L"EnableLongPressRec", cfg.enableLongPressRec ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(INI_SECTION, L"RecordSystemAudio",  cfg.recordSystemAudio  ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(INI_SECTION, L"ShowNotifications",  cfg.showNotifications  ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(INI_SECTION, L"RecordFps",          std::to_wstring(cfg.recordFps).c_str(), ini.c_str());
    WritePrivateProfileStringW(INI_SECTION, L"LongPressMs",        std::to_wstring(cfg.longPressMs).c_str(), ini.c_str());
    WritePrivateProfileStringW(INI_SECTION, L"FallbackMode",       std::to_wstring(cfg.fallbackMode).c_str(), ini.c_str());
    return SetAutoStartEnabled(cfg.autoStart);
}

} // namespace Config

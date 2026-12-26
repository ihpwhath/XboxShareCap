#include "config.h"

#include <shlobj.h>
#include <algorithm>

namespace {

constexpr wchar_t RUN_REG_SUBKEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RUN_REG_VALUE[]  = L"XboxShareCap";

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
    return ok;
}

bool SetAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_REG_SUBKEY, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    LONG status = ERROR_SUCCESS;
    if (enable) {
        std::wstring cmd = L"\"" + GetExePath() + L"\" --minimized";
        status = RegSetValueExW(hKey, RUN_REG_VALUE, 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(cmd.c_str()),
                                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        status = RegDeleteValueW(hKey, RUN_REG_VALUE);
        if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
    }

    RegCloseKey(hKey);
    return status == ERROR_SUCCESS;
}

AppConfig Load() {
    AppConfig cfg{};
    std::wstring ini = GetConfigFilePath();

    cfg.enableLongPressRec = GetPrivateProfileIntW(L"General", L"EnableLongPressRec", 1, ini.c_str()) != 0;
    cfg.pauseGameOnOverlay = GetPrivateProfileIntW(L"General", L"PauseGameOnOverlay", 1, ini.c_str()) != 0;
    cfg.showNotifications  = GetPrivateProfileIntW(L"General", L"ShowNotifications",  1, ini.c_str()) != 0;
    cfg.enableHaptics      = GetPrivateProfileIntW(L"General", L"EnableHaptics",      1, ini.c_str()) != 0;
    cfg.longPressMs        = std::clamp<int>(
        static_cast<int>(GetPrivateProfileIntW(L"General", L"LongPressMs", 600, ini.c_str())), 300, 2000);
    cfg.fallbackMode       = std::clamp<int>(
        static_cast<int>(GetPrivateProfileIntW(L"General", L"FallbackMode", FALLBACK_NONE, ini.c_str())),
        FALLBACK_NONE, FALLBACK_GUIDE);

    cfg.leftPaneDir        = ReadIniString(L"PadCommander", L"LeftPaneDir",  ini);
    cfg.rightPaneDir       = ReadIniString(L"PadCommander", L"RightPaneDir", ini);

    // Registry is the source of truth for AutoStart (default OFF)
    cfg.autoStart = IsAutoStartEnabled();
    return cfg;
}

bool Save(const AppConfig& cfg) {
    std::wstring ini = GetConfigFilePath();

    WritePrivateProfileStringW(L"General", L"EnableLongPressRec", cfg.enableLongPressRec ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"General", L"PauseGameOnOverlay", cfg.pauseGameOnOverlay ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"General", L"ShowNotifications",  cfg.showNotifications  ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(L"General", L"EnableHaptics",      cfg.enableHaptics      ? L"1" : L"0", ini.c_str());

    std::wstring lpStr = std::to_wstring(cfg.longPressMs);
    std::wstring fbStr = std::to_wstring(cfg.fallbackMode);
    WritePrivateProfileStringW(L"General", L"LongPressMs",  lpStr.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"General", L"FallbackMode", fbStr.c_str(), ini.c_str());

    WritePrivateProfileStringW(L"PadCommander", L"LeftPaneDir",  cfg.leftPaneDir.c_str(),  ini.c_str());
    WritePrivateProfileStringW(L"PadCommander", L"RightPaneDir", cfg.rightPaneDir.c_str(), ini.c_str());

    SetAutoStartEnabled(cfg.autoStart);
    return true;
}

} // namespace Config

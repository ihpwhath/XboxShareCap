#pragma once

#include "common.h"
#include <shellapi.h>

enum TrayMenuCmd : UINT {
    IDM_TRAY_OPEN_SETTINGS  = 40001,
    IDM_TRAY_TOGGLE_OVERLAY = 40002,
    IDM_TRAY_FILE_BROWSER   = 40003,
    IDM_TRAY_SCREENSHOT     = 40004,
    IDM_TRAY_TOGGLE_REC     = 40005,
    IDM_TRAY_OPEN_FOLDER    = 40006,
    IDM_TRAY_AUTOSTART      = 40007,
    IDM_TRAY_EXIT           = 40008,
};

class TrayManager {
public:
    TrayManager() = default;
    ~TrayManager();

    bool Initialize(HWND hwnd);
    void Shutdown();

    // Call on WM_TASKBARCREATED to restore icon after explorer.exe restarts
    void Restore();

    void SetRecordingState(bool recording, const std::wstring& tooltipExtra = L"");
    void ShowBalloon(const std::wstring& title, const std::wstring& message, DWORD infoFlags = NIIF_INFO);
    void ShowContextMenu(bool isRecording, bool autoStartEnabled);

    HICON GetAppIcon() const { return m_iconNormal; }

private:
    static HICON CreateVectorTrayIcon(bool recording, int size);

    HWND  m_hwnd       = nullptr;
    HICON m_iconNormal = nullptr;
    HICON m_iconRec    = nullptr;
    bool  m_added      = false;
    bool  m_recording  = false;
};

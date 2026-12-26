#pragma once

#include "common.h"
#include <shellapi.h>

enum TrayMenuCmd : UINT {
    IDM_TRAY_OPEN_SETTINGS  = 40001,
    IDM_TRAY_TOGGLE_OVERLAY = 40002,
    IDM_TRAY_FILE_MANAGER   = 40003,
    IDM_TRAY_STEAM_BP       = 40004,
    IDM_TRAY_SCREENSHOT     = 40005,
    IDM_TRAY_TOGGLE_REC     = 40006,
    IDM_TRAY_SLEEP          = 40007,
    IDM_TRAY_HIBERNATE      = 40008,
    IDM_TRAY_SHUTDOWN       = 40009,
    IDM_TRAY_AUTOSTART      = 40010,
    IDM_TRAY_EXIT           = 40011,
};

class TrayManager {
public:
    TrayManager() = default;
    ~TrayManager();

    bool Initialize(HWND hwnd);
    void Shutdown();
    void Restore();

    void SetTooltip(const std::wstring& tooltipExtra = L"");
    void ShowContextMenu(bool autoStartEnabled, bool isRecording);

    HICON GetAppIcon() const { return m_iconNormal; }
    bool  IsAdded()    const { return m_added; }
    bool  IsMenuOpen() const { return m_menuOpen; }

private:
    HWND  m_hwnd       = nullptr;
    HICON m_iconNormal = nullptr;
    bool  m_added      = false;
    bool  m_menuOpen   = false;
};

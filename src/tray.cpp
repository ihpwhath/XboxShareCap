#include "tray.h"

#include <cstring>

namespace {
constexpr UINT TRAY_ICON_ID = 1001;
}

TrayManager::~TrayManager() {
    Shutdown();
}

bool TrayManager::Initialize(HWND hwnd) {
    m_hwnd = hwnd;
    if (!m_iconNormal) {
        int sm = GetSystemMetrics(SM_CXSMICON);
        if (sm < 16) sm = 32;
        m_iconNormal = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, sm, sm, LR_DEFAULTCOLOR));
    }

    NOTIFYICONDATAW nid{};
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = m_hwnd;
    nid.uID              = TRAY_ICON_ID;
    nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon            = m_iconNormal;
    wcsncpy(nid.szTip, L"XboxShareCap", std::size(nid.szTip) - 1);

    m_added = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
    return m_added;
}

void TrayManager::Restore() {
    if (!m_hwnd) return;
    m_added = false;
    Initialize(m_hwnd);
}

void TrayManager::Shutdown() {
    if (m_added && m_hwnd) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd   = m_hwnd;
        nid.uID    = TRAY_ICON_ID;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        m_added = false;
    }
    if (m_iconNormal) {
        DestroyIcon(m_iconNormal);
        m_iconNormal = nullptr;
    }
    m_hwnd = nullptr;
}

void TrayManager::SetTooltip(const std::wstring& tooltipExtra) {
    if (!m_added || !m_hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd   = m_hwnd;
    nid.uID    = TRAY_ICON_ID;
    nid.uFlags = NIF_TIP;
    std::wstring tip = L"XboxShareCap";
    if (!tooltipExtra.empty()) tip += L"\n" + tooltipExtra;
    wcsncpy(nid.szTip, tip.c_str(), std::size(nid.szTip) - 1);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayManager::ShowContextMenu(bool autoStartEnabled, bool isRecording) {
    if (!m_hwnd) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    HMENU pwrMenu = CreatePopupMenu();
    if (pwrMenu) {
        AppendMenuW(pwrMenu, MF_STRING, IDM_TRAY_SLEEP,     L"睡眠");
        AppendMenuW(pwrMenu, MF_STRING, IDM_TRAY_HIBERNATE, L"休眠");
        AppendMenuW(pwrMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(pwrMenu, MF_STRING, IDM_TRAY_SHUTDOWN,  L"关机...");
    }

    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN_SETTINGS,  L"打开设置");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_TOGGLE_OVERLAY, L"Xbox 浮层");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_FILE_MANAGER,   L"文件管理 (PadCommander)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_STEAM_BP,       L"Steam 大屏幕模式");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SCREENSHOT,     L"立即截图");
    AppendMenuW(menu, MF_STRING | (isRecording ? MF_CHECKED : MF_UNCHECKED),
                IDM_TRAY_TOGGLE_REC, isRecording ? L"停止录屏" : L"开始录屏");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (pwrMenu) {
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(pwrMenu), L"电源");
    }
    AppendMenuW(menu, MF_STRING | (autoStartEnabled ? MF_CHECKED : MF_UNCHECKED),
                IDM_TRAY_AUTOSTART, L"开机自动启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT,           L"退出程序");

    SetMenuDefaultItem(menu, IDM_TRAY_OPEN_SETTINGS, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    m_menuOpen = true;
    SetForegroundWindow(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    m_menuOpen = false;
}

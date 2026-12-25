#include "tray.h"

#include <shellapi.h>
#include <algorithm>
#include <gdiplus.h>
#include <cstring>

namespace {
constexpr UINT TRAY_ICON_ID = 1001;
}

TrayManager::~TrayManager() {
    Shutdown();
}

HICON TrayManager::CreateVectorTrayIcon(bool recording, int size) {
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    const float s = static_cast<float>(size);
    const float pad = s * 0.06f;
    const float d = s - pad * 2.0f;

    // Rounded squircle background
    const float r = d * 0.28f;
    Gdiplus::GraphicsPath bg;
    bg.AddArc(pad, pad, r * 2, r * 2, 180, 90);
    bg.AddArc(pad + d - r * 2, pad, r * 2, r * 2, 270, 90);
    bg.AddArc(pad + d - r * 2, pad + d - r * 2, r * 2, r * 2, 0, 90);
    bg.AddArc(pad, pad + d - r * 2, r * 2, r * 2, 90, 90);
    bg.CloseFigure();

    Gdiplus::Color cTop = recording ? Gdiplus::Color(255, 239, 68, 68) : Gdiplus::Color(255, 34, 197, 94);
    Gdiplus::Color cBot = recording ? Gdiplus::Color(255, 185, 28, 28) : Gdiplus::Color(255, 16, 124, 16);
    Gdiplus::LinearGradientBrush bgBrush(
        Gdiplus::PointF(0, pad), Gdiplus::PointF(0, pad + d), cTop, cBot);
    g.FillPath(&bgBrush, &bg);

    if (recording) {
        // White pulsing-style inner record dot
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        float dot = s * 0.36f;
        g.FillEllipse(&white, (s - dot) * 0.5f, (s - dot) * 0.5f, dot, dot);
    } else {
        // Crisp Xbox Share-button style upload arrow + tray bracket
        Gdiplus::Pen pen(Gdiplus::Color(255, 255, 255, 255), std::max(1.8f, s * 0.095f));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);

        // Vertical arrow shaft
        g.DrawLine(&pen, s * 0.50f, s * 0.62f, s * 0.50f, s * 0.27f);
        // Arrow head
        Gdiplus::PointF head[3] = {
            { s * 0.33f, s * 0.43f },
            { s * 0.50f, s * 0.25f },
            { s * 0.67f, s * 0.43f }
        };
        g.DrawLines(&pen, head, 3);
        // Bottom tray U-bracket
        Gdiplus::PointF tray[4] = {
            { s * 0.26f, s * 0.62f },
            { s * 0.26f, s * 0.74f },
            { s * 0.74f, s * 0.74f },
            { s * 0.74f, s * 0.62f }
        };
        g.DrawLines(&pen, tray, 4);
    }

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

bool TrayManager::Initialize(HWND hwnd) {
    m_hwnd = hwnd;
    if (!m_iconNormal) m_iconNormal = CreateVectorTrayIcon(false, 32);
    if (!m_iconRec)    m_iconRec    = CreateVectorTrayIcon(true, 32);

    NOTIFYICONDATAW nid{};
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = m_hwnd;
    nid.uID              = TRAY_ICON_ID;
    nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon            = m_recording ? m_iconRec : m_iconNormal;
    wcsncpy(nid.szTip, L"Xbox 分享键捕获 - 后台监听中", std::size(nid.szTip) - 1);

    m_added = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
    return m_added;
}

void TrayManager::Restore() {
    if (!m_hwnd) return;
    m_added = false;
    Initialize(m_hwnd);
    if (m_recording) {
        SetRecordingState(true);
    }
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
    if (m_iconNormal) { DestroyIcon(m_iconNormal); m_iconNormal = nullptr; }
    if (m_iconRec)    { DestroyIcon(m_iconRec);    m_iconRec    = nullptr; }
    m_hwnd = nullptr;
}

void TrayManager::SetRecordingState(bool recording, const std::wstring& tooltipExtra) {
    m_recording = recording;
    if (!m_added || !m_hwnd) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd   = m_hwnd;
    nid.uID    = TRAY_ICON_ID;
    nid.uFlags = NIF_ICON | NIF_TIP;
    nid.hIcon  = recording ? m_iconRec : m_iconNormal;

    std::wstring tip = recording ? L"Xbox 分享键捕获 - 正在录屏..." : L"Xbox 分享键捕获 - 后台监听中";
    if (!tooltipExtra.empty()) {
        tip += L"\n" + tooltipExtra;
    }
    wcsncpy(nid.szTip, tip.c_str(), std::size(nid.szTip) - 1);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayManager::ShowBalloon(const std::wstring& title, const std::wstring& message, DWORD infoFlags) {
    if (!m_added || !m_hwnd) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize      = sizeof(nid);
    nid.hWnd        = m_hwnd;
    nid.uID         = TRAY_ICON_ID;
    nid.uFlags      = NIF_INFO;
    nid.dwInfoFlags = infoFlags | NIIF_NOSOUND;
    wcsncpy(nid.szInfoTitle, title.c_str(),   std::size(nid.szInfoTitle) - 1);
    wcsncpy(nid.szInfo,      message.c_str(), std::size(nid.szInfo) - 1);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayManager::ShowContextMenu(bool isRecording, bool autoStartEnabled) {
    if (!m_hwnd) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN_SETTINGS,  L"打开设置界面");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_TOGGLE_OVERLAY, L"打开快捷浮层 (Xbox 键)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SCREENSHOT,    L"立即截图 (PNG)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_TOGGLE_REC,    isRecording ? L"停止录屏 (MP4)" : L"开始录屏 (MP4)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN_FOLDER,   L"打开保存目录");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (autoStartEnabled ? MF_CHECKED : MF_UNCHECKED),
                IDM_TRAY_AUTOSTART, L"开机自动启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT,          L"退出程序");

    SetMenuDefaultItem(menu, IDM_TRAY_OPEN_SETTINGS, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

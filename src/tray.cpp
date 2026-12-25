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
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    const float s   = static_cast<float>(size);
    const float pad = s * 0.05f;
    const float d   = s - pad * 2.0f;
    const float cx  = pad + d * 0.5f;
    const float cy  = pad + d * 0.5f;
    const float r   = d * 0.5f;

    // Circular glossy orb (Xbox emerald when idle, crimson when recording)
    Gdiplus::GraphicsPath circle;
    circle.AddEllipse(pad, pad, d, d);

    Gdiplus::Color cTop = recording ? Gdiplus::Color(255, 248, 86, 86) : Gdiplus::Color(255, 44, 224, 107);
    Gdiplus::Color cBot = recording ? Gdiplus::Color(255, 175, 24, 24) : Gdiplus::Color(255, 13, 108, 19);
    Gdiplus::LinearGradientBrush bgBrush(
        Gdiplus::PointF(pad, pad), Gdiplus::PointF(pad + d, pad + d), cTop, cBot);
    g.FillPath(&bgBrush, &circle);

    // Subtle top-left dome sheen clipped to sphere
    g.SetClip(&circle);
    {
        Gdiplus::SolidBrush sheen(Gdiplus::Color(48, 255, 255, 255));
        g.FillEllipse(&sheen, pad + d * 0.08f, pad - d * 0.08f, d * 0.62f, d * 0.44f);
    }

    if (recording) {
        // White inner record dot inside crimson sphere
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        float dot = d * 0.38f;
        g.FillEllipse(&white, cx - dot * 0.5f, cy - dot * 0.5f, dot, dot);
    } else {
        // Two symmetric curved white X arcs wrapping the green sphere
        Gdiplus::GraphicsPath innerClip;
        float rim = d * 0.03f;
        innerClip.AddEllipse(pad + rim, pad + rim, d - rim * 2.0f, d - rim * 2.0f);
        g.SetClip(&innerClip);

        Gdiplus::Pen pen(Gdiplus::Color(252, 255, 255, 255), std::max(2.0f, d * 0.145f));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);

        // Top-left to bottom-right sweeping arc
        g.DrawBezier(&pen,
                     cx - r * 0.66f, cy - r * 0.78f,
                     cx - r * 0.10f, cy - r * 0.42f,
                     cx + r * 0.36f, cy + r * 0.06f,
                     cx + r * 0.78f, cy + r * 0.72f);
        // Top-right to bottom-left sweeping arc
        g.DrawBezier(&pen,
                     cx + r * 0.66f, cy - r * 0.78f,
                     cx + r * 0.10f, cy - r * 0.42f,
                     cx - r * 0.36f, cy + r * 0.06f,
                     cx - r * 0.78f, cy + r * 0.72f);
    }
    g.ResetClip();

    // Subtle crisp edge ring
    Gdiplus::Pen rimPen(recording ? Gdiplus::Color(110, 120, 14, 14) : Gdiplus::Color(110, 8, 72, 12),
                        std::max(1.0f, d * 0.03f));
    g.DrawEllipse(&rimPen, pad, pad, d, d);

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

bool TrayManager::Initialize(HWND hwnd) {
    m_hwnd = hwnd;
    if (!m_iconNormal) {
        int sm = GetSystemMetrics(SM_CXSMICON);
        if (sm < 16) sm = 32;
        m_iconNormal = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, sm, sm, LR_DEFAULTCOLOR));
        if (!m_iconNormal) m_iconNormal = CreateVectorTrayIcon(false, 32);
    }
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
    AppendMenuW(menu, MF_STRING, IDM_TRAY_FILE_BROWSER,   L"打开手柄文件管理器");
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

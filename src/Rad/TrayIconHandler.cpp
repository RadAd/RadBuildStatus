#define STRICT
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "TrayIconHandler.h"

#include "Windowxx.h"

#include <shellapi.h>

void TrayIconHandler::Update()
{
    AddTrayIcon(NIM_MODIFY);
}

void TrayIconHandler::Notify(LPCTSTR strTitle, LPCTSTR strText, HICON hIcon)
{
    NOTIFYICONDATA nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_hWnd;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON | NIIF_RESPECT_QUIET_TIME;
    nid.hBalloonIcon = hIcon;
    wcsncpy_s(nid.szInfoTitle, strTitle, _TRUNCATE);
    wcsncpy_s(nid.szInfo, strText, _TRUNCATE);
    Shell_NotifyIcon(NIM_MODIFY, &nid);
}

void TrayIconHandler::HandleMessage(const HWND hWnd, const UINT uMsg, const WPARAM wParam, const LPARAM lParam)
{
    m_hWnd = hWnd;
    m_bHandled = false;

    static const UINT s_uTaskbarRestart = RegisterWindowMessage(TEXT("TaskbarCreated"));
    if (uMsg == s_uTaskbarRestart)
        AddTrayIcon(NIM_ADD);

    LRESULT ret = 0;
    switch (uMsg)
    {
        HANDLE_MSG(WM_CREATE, OnCreate);
        HANDLE_MSG(WM_DESTROY, OnDestroy);

    case WM_TRAY:
        switch (LOWORD(lParam))
        {
        case WM_LBUTTONDBLCLK:
        case NIN_KEYSELECT:
        {
            SetForegroundWindow(m_hWnd);
            ShowWindow(m_hWnd, SW_NORMAL);
            break;
        }
        case WM_CONTEXTMENU:
        {
            SetForegroundWindow(m_hWnd);
            SendMessage(m_hWnd, WM_CONTEXTMENU, 0, (LPARAM) wParam);
            break;
        }
        }
        break;
    }
}

BOOL TrayIconHandler::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
    AddTrayIcon(NIM_ADD);
    return true;
}

void TrayIconHandler::OnDestroy()
{
    AddTrayIcon(NIM_DELETE);
}

void TrayIconHandler::AddTrayIcon(DWORD dwMessage)
{
    NOTIFYICONDATA nid = {};
    nid.cbSize = sizeof(nid);
    nid.uVersion = NOTIFYICON_VERSION_4;
    nid.hWnd = m_hWnd;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.uCallbackMessage = WM_TRAY;
    wcscpy_s(nid.szTip, m_strTitle);
    nid.hIcon = (HICON) SendMessage(m_hWnd, WM_GETICON, ICON_SMALL, 0);
    if (nid.hIcon == NULL)
        nid.hIcon = (HICON) SendMessage(m_hWnd, WM_GETICON, ICON_BIG, 0);
    if (nid.hIcon == NULL)
        nid.hIcon = (HICON) GetClassLongPtr(m_hWnd, GCLP_HICONSM);
    if (nid.hIcon == NULL)
        nid.hIcon = (HICON) GetClassLongPtr(m_hWnd, GCLP_HICON);
    if (nid.hIcon == NULL)
        nid.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    Shell_NotifyIcon(dwMessage, &nid);
    // Without NIF_SHOWTIP this version sends NIN_POPUPOPEN instead of showing the standard tooltip
    if (dwMessage == NIM_ADD)
        Shell_NotifyIcon(NIM_SETVERSION, &nid);
}

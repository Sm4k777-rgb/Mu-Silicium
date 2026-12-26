//
// SantoniWifiApp.c — "4X Wi-Fi" (Stage 1 Hardware Probe & Live 2.4 GHz Scanner)
// Dark-mode native Win32 ARM64 utility talking to \\.\SantoniWifi
//

#define UNICODE
#define _UNICODE
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include "SantoniWifi.h"

typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);

#define IDC_BTN_SCAN  101
#define IDC_LIST_APS  102
#define IDC_LBL_STAT  103

static HWND   gList = NULL;
static HWND   gStat = NULL;
static HFONT  gFont = NULL;
static HBRUSH gBgBrush = NULL;
static HBRUSH gListBrush = NULL;

static void RefreshStatusAndScan(BOOL doScan)
{
    HANDLE h = CreateFileW(SANTONI_WIFI_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        SetWindowTextW(gStat, L"Драйвер SantoniWifi не найден (установите install_wifi.bat)");
        return;
    }

    SANTONI_WIFI_STATUS st;
    ZeroMemory(&st, sizeof(st));
    DWORD ret = 0;
    DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);

    WCHAR statusBuf[256];
    swprintf(
        statusBuf, 256,
        L"Stage=%lu/4  FW=%u.%u.%u.%u  DXE=0x%08lX  CCU=0x%08lX  NV=%lu  RX=%lu/%lu  Err=%lu",
        st.Stage, st.FwMajor, st.FwMinor, st.FwVersion, st.FwRevision,
        st.DxeCsrRaw, st.CcuIntRaw, st.NvChunks, st.RxPacketsTotal, st.RxBeaconsTotal, st.LastError
    );
    SetWindowTextW(gStat, statusBuf);

    if (doScan && st.Stage >= 4) {
        SendMessageW(gList, LB_RESETCONTENT, 0, 0);
        SendMessageW(gList, LB_ADDSTRING, 0, (LPARAM)L"Сканирую каналы 1..11 (2.4 ГГц)...");
        UpdateWindow(gList);

        SANTONI_WIFI_SCAN_RESULT res;
        ZeroMemory(&res, sizeof(res));
        if (DeviceIoControl(h, IOCTL_SANTONI_WIFI_SCAN, NULL, 0, &res, sizeof(res), &ret, NULL)) {
            SendMessageW(gList, LB_RESETCONTENT, 0, 0);
            if (res.Count == 0) {
                WCHAR msg[128];
                swprintf(msg, 128, L"Сетей не найдено (DXE RX пакетов за скан: %lu)", res.RxDuringScan);
                SendMessageW(gList, LB_ADDSTRING, 0, (LPARAM)msg);
            } else {
                for (ULONG i = 0; i < res.Count; i++) {
                    SANTONI_WIFI_AP *ap = &res.Aps[i];
                    WCHAR ssidW[36];
                    if (ap->SsidLen == 0) {
                        lstrcpyW(ssidW, L"<Скрытая сеть>");
                    } else {
                        MultiByteToWideChar(CP_UTF8, 0, ap->Ssid, -1, ssidW, 36);
                    }
                    WCHAR line[160];
                    swprintf(
                        line, 160,
                        L"%-24ls  | %d dBm | Ch %2u | %ls | %02X:%02X:%02X:%02X:%02X:%02X",
                        ssidW, (int)ap->Rssi, (unsigned)ap->Channel,
                        ap->Security ? L"WPA2" : L"OPEN",
                        ap->Bssid[0], ap->Bssid[1], ap->Bssid[2],
                        ap->Bssid[3], ap->Bssid[4], ap->Bssid[5]
                    );
                    SendMessageW(gList, LB_ADDSTRING, 0, (LPARAM)line);
                }
            }
            // Refresh counters after scan
            DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);
            swprintf(
                statusBuf, 256,
                L"Stage=%lu/4  FW=%u.%u.%u.%u  DXE=0x%08lX  RX=%lu (Beacons=%lu)  Найдено=%lu",
                st.Stage, st.FwMajor, st.FwMinor, st.FwVersion, st.FwRevision,
                st.DxeCsrRaw, st.RxPacketsTotal, st.RxBeaconsTotal, res.Count
            );
            SetWindowTextW(gStat, statusBuf);
        }
    }

    CloseHandle(h);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_CREATE: {
            HWND btn = CreateWindowW(L"BUTTON", L"Сканировать Wi-Fi (2.4 ГГц)",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                14, 14, 240, 36, hwnd, (HMENU)IDC_BTN_SCAN, NULL, NULL);
            gStat = CreateWindowW(L"STATIC", L"Инициализация...",
                WS_CHILD | WS_VISIBLE,
                14, 58, 560, 24, hwnd, (HMENU)IDC_LBL_STAT, NULL, NULL);
            gList = CreateWindowW(L"LISTBOX", NULL,
                WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                14, 88, 560, 290, hwnd, (HMENU)IDC_LIST_APS, NULL, NULL);

            SendMessageW(btn,   WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(gStat, WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(gList, WM_SETFONT, (WPARAM)gFont, TRUE);
            RefreshStatusAndScan(FALSE);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(210, 215, 225));
            SetBkColor(hdc, RGB(24, 24, 28));
            return (LRESULT)gBgBrush;
        }
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(235, 238, 245));
            SetBkColor(hdc, RGB(34, 36, 42));
            return (LRESULT)gListBrush;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_BTN_SCAN) {
                RefreshStatusAndScan(TRUE);
                return 0;
            }
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int showCmd)
{
    (void)hPrev; (void)cmdLine;
    gFont      = CreateFontW(17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    gBgBrush   = CreateSolidBrush(RGB(24, 24, 28));
    gListBrush = CreateSolidBrush(RGB(34, 36, 42));

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hbrBackground = gBgBrush;
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"Santoni4XWifiWnd";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, L"Santoni4XWifiWnd", L"4X Wi-Fi (Stage 1 Scanner)",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 606, 434,
        NULL, NULL, hInst, NULL
    );

    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (hDwm) {
        PFN_DwmSetWindowAttribute pDwm = (PFN_DwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        if (pDwm) { BOOL dark = TRUE; pDwm(hwnd, 20, &dark, sizeof(dark)); }
    }

    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(gFont);
    DeleteObject(gBgBrush);
    DeleteObject(gListBrush);
    return 0;
}

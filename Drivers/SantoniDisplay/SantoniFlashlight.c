//
// SantoniFlashlight.c
// Simple dark-mode Win32 ARM64 Flashlight toggle app for Xiaomi Redmi 4X (santoni).
// Talks directly to SantoniDisplay.sys (PMI8950 FLASH_LED via D3DKMTEscape).
//

#define UNICODE
#define _UNICODE
#include <windows.h>

typedef LONG NTSTATUS;
typedef UINT D3DKMT_HANDLE;

typedef struct _D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME {
    WCHAR         DeviceName[32];
    D3DKMT_HANDLE hAdapter;
    LUID          AdapterLuid;
    UINT          VidPnSourceId;
} D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME;

typedef struct _D3DKMT_CLOSEADAPTER {
    D3DKMT_HANDLE hAdapter;
} D3DKMT_CLOSEADAPTER;

typedef struct _D3DKMT_ESCAPE {
    D3DKMT_HANDLE hAdapter;
    D3DKMT_HANDLE hDevice;
    UINT          Type; // 0 = D3DKMT_ESCAPE_DRIVERPRIVATE
    UINT          Flags;
    VOID         *pPrivateDriverData;
    UINT          PrivateDriverDataSize;
    D3DKMT_HANDLE hContext;
} D3DKMT_ESCAPE;

typedef NTSTATUS (APIENTRY *PFN_D3DKMTOpenAdapterFromGdiDisplayName)(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *);
typedef NTSTATUS (APIENTRY *PFN_D3DKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);
typedef NTSTATUS (APIENTRY *PFN_D3DKMTEscape)(const D3DKMT_ESCAPE *);

#define SANTONI_ESCAPE_MAGIC        0x544E4153UL
#define SANTONI_ESCAPE_FLASH_GET    1UL
#define SANTONI_ESCAPE_FLASH_SET    2UL

typedef struct _SANTONI_FLASH_ESCAPE {
    ULONG Magic;
    ULONG Command;
    ULONG Enabled;
    ULONG Ready;
} SANTONI_FLASH_ESCAPE;

static PFN_D3DKMTOpenAdapterFromGdiDisplayName pOpenAdapter  = NULL;
static PFN_D3DKMTCloseAdapter                  pCloseAdapter = NULL;
static PFN_D3DKMTEscape                        pEscape       = NULL;

static BOOL  gFlashOn    = FALSE;
static BOOL  gFlashReady = FALSE;
static BOOL  gDriverOk   = FALSE;
static RECT  gBtnRect    = { 40, 60, 280, 180 };
static HFONT gFontBig    = NULL;
static HFONT gFontSmall  = NULL;

static BOOL CallFlashEscape(ULONG cmd, BOOL setOn)
{
    if (!pOpenAdapter || !pCloseAdapter || !pEscape) {
        return FALSE;
    }

    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME open;
    ZeroMemory(&open, sizeof(open));
    lstrcpynW(open.DeviceName, L"\\\\.\\DISPLAY1", 32);

    if (pOpenAdapter(&open) != 0) {
        return FALSE;
    }

    SANTONI_FLASH_ESCAPE data;
    data.Magic   = SANTONI_ESCAPE_MAGIC;
    data.Command = cmd;
    data.Enabled = setOn ? 1UL : 0UL;
    data.Ready   = 0UL;

    D3DKMT_ESCAPE esc;
    ZeroMemory(&esc, sizeof(esc));
    esc.hAdapter              = open.hAdapter;
    esc.Type                  = 0; // D3DKMT_ESCAPE_DRIVERPRIVATE
    esc.pPrivateDriverData    = &data;
    esc.PrivateDriverDataSize = sizeof(data);

    NTSTATUS st = pEscape(&esc);

    D3DKMT_CLOSEADAPTER close;
    close.hAdapter = open.hAdapter;
    pCloseAdapter(&close);

    if (st != 0) {
        return FALSE;
    }

    gDriverOk   = TRUE;
    gFlashReady = (data.Ready != 0);
    gFlashOn    = (data.Enabled != 0);
    return TRUE;
}

static void DrawWindow(HWND hwnd, HDC hdc)
{
    RECT rc;
    GetClientRect(hwnd, &rc);

    // Dark background
    HBRUSH bgBrush = CreateSolidBrush(RGB(24, 24, 28));
    FillRect(hdc, &rc, bgBrush);
    DeleteObject(bgBrush);

    // Compute centered button rect
    int bw = (rc.right - rc.left) - 60;
    int bh = 120;
    if (bw < 180) bw = 180;
    gBtnRect.left   = (rc.right - bw) / 2;
    gBtnRect.right  = gBtnRect.left + bw;
    gBtnRect.top    = ((rc.bottom - bh) / 2) - 10;
    gBtnRect.bottom = gBtnRect.top + bh;

    // Button fill (amber when ON, slate when OFF)
    COLORREF btnColor  = gFlashOn ? RGB(255, 196, 36) : RGB(56, 58, 66);
    COLORREF textColor = gFlashOn ? RGB(20, 20, 20)   : RGB(240, 240, 245);
    HBRUSH btnBrush = CreateSolidBrush(btnColor);
    HPEN   btnPen   = CreatePen(PS_SOLID, 2, gFlashOn ? RGB(255, 224, 110) : RGB(90, 94, 108));
    HGDIOBJ oldBr   = SelectObject(hdc, btnBrush);
    HGDIOBJ oldPen  = SelectObject(hdc, btnPen);

    RoundRect(hdc, gBtnRect.left, gBtnRect.top, gBtnRect.right, gBtnRect.bottom, 24, 24);

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(btnBrush);
    DeleteObject(btnPen);

    // Button label
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, textColor);
    HGDIOBJ oldFont = SelectObject(hdc, gFontBig);
    LPCWSTR label = gFlashOn ? L"ВЫКЛЮЧИТЬ" : L"ВКЛЮЧИТЬ";
    DrawTextW(hdc, label, -1, &gBtnRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Status line at bottom
    SelectObject(hdc, gFontSmall);
    SetTextColor(hdc, RGB(160, 165, 178));
    RECT stRc = { 10, gBtnRect.bottom + 18, rc.right - 10, rc.bottom - 10 };
    LPCWSTR status = L"";
    if (!gDriverOk) {
        status = L"Обновите SantoniDisplay v1.0.8";
    } else if (!gFlashReady) {
        status = L"PMI8950 FLASH_LED не найден";
    } else if (gFlashOn) {
        status = L"Фонарик: ВКЛ";
    } else {
        status = L"Фонарик: ВЫКЛ";
    }
    DrawTextW(hdc, status, -1, &stRc, DT_CENTER | DT_TOP | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            DrawWindow(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT pt = { (SHORT)LOWORD(lp), (SHORT)HIWORD(lp) };
            if (PtInRect(&gBtnRect, pt)) {
                CallFlashEscape(SANTONI_ESCAPE_FLASH_SET, !gFlashOn);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_SPACE || wp == VK_RETURN) {
                CallFlashEscape(SANTONI_ESCAPE_FLASH_SET, !gFlashOn);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            break;
        case WM_DESTROY:
            if (gFlashOn) {
                CallFlashEscape(SANTONI_ESCAPE_FLASH_SET, FALSE);
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int showCmd)
{
    (void)hPrev; (void)cmdLine;

    HMODULE hGdi = LoadLibraryW(L"gdi32.dll");
    if (hGdi) {
        pOpenAdapter  = (PFN_D3DKMTOpenAdapterFromGdiDisplayName)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromGdiDisplayName");
        pCloseAdapter = (PFN_D3DKMTCloseAdapter)GetProcAddress(hGdi, "D3DKMTCloseAdapter");
        pEscape       = (PFN_D3DKMTEscape)GetProcAddress(hGdi, "D3DKMTEscape");
    }

    CallFlashEscape(SANTONI_ESCAPE_FLASH_GET, FALSE);

    gFontBig   = CreateFontW(30, 0, 0, 0, FW_BOLD,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    gFontSmall = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(NULL, IDC_HAND);
    wc.lpszClassName = L"SantoniFlashlightWnd";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        L"SantoniFlashlightWnd",
        L"Фонарик Redmi 4X",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 340, 280,
        NULL, NULL, hInst, NULL
    );

    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (gFontBig)   DeleteObject(gFontBig);
    if (gFontSmall) DeleteObject(gFontSmall);
    return 0;
}

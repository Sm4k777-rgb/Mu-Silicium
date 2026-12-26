//
// SantoniFlashlight.c — "4X Flashlight"
// Minimalist dark-mode Win32 ARM64 Flashlight app for Xiaomi Redmi 4X (santoni).
// Square window, zero in-window text, crisp anti-aliased flashlight icon matching
// user reference, dark slate + white icon when OFF, amber yellow + black icon when ON.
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
    UINT          Type;
    UINT          Flags;
    VOID         *pPrivateDriverData;
    UINT          PrivateDriverDataSize;
    D3DKMT_HANDLE hContext;
} D3DKMT_ESCAPE;

typedef NTSTATUS (APIENTRY *PFN_D3DKMTOpenAdapterFromGdiDisplayName)(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *);
typedef NTSTATUS (APIENTRY *PFN_D3DKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);
typedef NTSTATUS (APIENTRY *PFN_D3DKMTEscape)(const D3DKMT_ESCAPE *);
typedef HRESULT  (WINAPI   *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);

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

static BOOL gFlashOn = FALSE;
static RECT gBtnRect = { 20, 20, 200, 200 };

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
    esc.Type                  = 0;
    esc.pPrivateDriverData    = &data;
    esc.PrivateDriverDataSize = sizeof(data);

    NTSTATUS st = pEscape(&esc);

    D3DKMT_CLOSEADAPTER close;
    close.hAdapter = open.hAdapter;
    pCloseAdapter(&close);

    if (st != 0) {
        return FALSE;
    }

    gFlashOn = (data.Enabled != 0);
    return TRUE;
}

// Signed-distance / analytic pixel coverage for the exact flashlight icon silhouette
// Normalized coordinates: x in [-0.5, +0.5], y in [0.0, 1.0]
static BOOL InsideFlashlightIcon(float x, float y)
{
    float ax = (x < 0.0f) ? -x : x;

    // Outside vertical bounds
    if (y < 0.04f || y > 0.96f) return FALSE;

    // Horizontal gap separating lens cap from body
    if (y >= 0.175f && y <= 0.235f) return FALSE;

    // Center circular button cutout (cx=0, cy=0.50, r=0.062)
    {
        float dy = y - 0.50f;
        if ((x * x + dy * dy) <= (0.062f * 0.062f)) return FALSE;
    }

    // 1. Top cap (y: 0.04 .. 0.175, half-width = 0.245, rounded top corners r = 0.055)
    if (y < 0.175f) {
        float hw = 0.245f;
        float r  = 0.055f;
        if (ax > hw) return FALSE;
        if (y < 0.04f + r && ax > hw - r) {
            float dx = ax - (hw - r);
            float dy = (0.04f + r) - y;
            return (dx * dx + dy * dy) <= (r * r);
        }
        return TRUE;
    }

    // 2. Tapered reflector head (y: 0.235 .. 0.415) smoothly curving from hw=0.245 down to hw=0.122
    if (y < 0.415f) {
        float t = (y - 0.235f) / (0.415f - 0.235f);
        // Smooth S-curve taper matching the reference icon
        float s = t * t * (3.0f - 2.0f * t);
        float hw = 0.245f - (0.245f - 0.122f) * s;
        return ax <= hw;
    }

    // 3. Handle (y: 0.415 .. 0.96, half-width = 0.122, rounded bottom corners r = 0.055)
    {
        float hw = 0.122f;
        float r  = 0.055f;
        if (ax > hw) return FALSE;
        if (y > 0.96f - r && ax > hw - r) {
            float dx = ax - (hw - r);
            float dy = y - (0.96f - r);
            return (dx * dx + dy * dy) <= (r * r);
        }
        return TRUE;
    }
}

static void DrawWindow(HWND hwnd, HDC hdc)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    // Double-buffered 32-bit DIB for smooth anti-aliased rendering with zero flicker
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h; // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    DWORD *pixels = NULL;
    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, (VOID **)&pixels, NULL, 0);
    if (!hBmp || !pixels) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(memDC);
        return;
    }
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    // Colors
    const int bgR = 24, bgG = 24, bgB = 28;
    const int btnR = gFlashOn ? 255 : 52;
    const int btnG = gFlashOn ? 196 : 54;
    const int btnB = gFlashOn ? 36  : 62;
    const int icoR = gFlashOn ? 20  : 242;
    const int icoG = gFlashOn ? 20  : 242;
    const int icoB = gFlashOn ? 20  : 246;

    // Button bounds (square with 18px margin)
    int pad = 18;
    int side = ((w < h) ? w : h) - pad * 2;
    if (side < 80) side = 80;
    int bx0 = (w - side) / 2;
    int by0 = (h - side) / 2;
    int bx1 = bx0 + side;
    int by1 = by0 + side;
    gBtnRect.left = bx0; gBtnRect.top = by0; gBtnRect.right = bx1; gBtnRect.bottom = by1;

    float cornerR = 28.0f;
    float iconSize = (float)side * 0.68f;
    float iconOx   = (float)bx0 + ((float)side - iconSize) * 0.5f;
    float iconOy   = (float)by0 + ((float)side - iconSize) * 0.5f;

    // Render 4x4 supersampled rounded button + crisp anti-aliased flashlight icon
    for (int py = 0; py < h; py++) {
        DWORD *row = pixels + py * w;
        for (int px = 0; px < w; px++) {
            int inBtn = 0;
            int inIco = 0;

            for (int sy = 0; sy < 4; sy++) {
                float fy = (float)py + ((float)sy + 0.5f) * 0.25f;
                for (int sx = 0; sx < 4; sx++) {
                    float fx = (float)px + ((float)sx + 0.5f) * 0.25f;

                    // Inside rounded button?
                    BOOL b = FALSE;
                    if (fx >= (float)bx0 && fx <= (float)bx1 && fy >= (float)by0 && fy <= (float)by1) {
                        float dx = 0.0f, dy = 0.0f;
                        if (fx < (float)bx0 + cornerR)      dx = ((float)bx0 + cornerR) - fx;
                        else if (fx > (float)bx1 - cornerR) dx = fx - ((float)bx1 - cornerR);
                        if (fy < (float)by0 + cornerR)      dy = ((float)by0 + cornerR) - fy;
                        else if (fy > (float)by1 - cornerR) dy = fy - ((float)by1 - cornerR);
                        if (dx * dx + dy * dy <= cornerR * cornerR) {
                            b = TRUE;
                        }
                    }

                    if (b) {
                        inBtn++;
                        float nx = (fx - iconOx) / iconSize - 0.5f;
                        float ny = (fy - iconOy) / iconSize;
                        if (InsideFlashlightIcon(nx, ny)) {
                            inIco++;
                        }
                    }
                }
            }

            // Blend 16 subsamples
            int bgN  = 16 - inBtn;
            int btnN = inBtn - inIco;
            int icoN = inIco;
            int r = (bgR * bgN + btnR * btnN + icoR * icoN) / 16;
            int g = (bgG * bgN + btnG * btnN + icoG * icoN) / 16;
            int b = (bgB * bgN + btnB * btnN + icoB * icoN) / 16;
            row[px] = (DWORD)((r << 16) | (g << 8) | b);
        }
    }

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDC);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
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

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(NULL, IDC_HAND);
    wc.lpszClassName = L"Santoni4XFlashlightWnd";
    RegisterClassW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr = { 0, 0, 220, 220 };
    AdjustWindowRectEx(&wr, style, FALSE, 0);

    HWND hwnd = CreateWindowExW(
        0,
        L"Santoni4XFlashlightWnd",
        L"4X Flashlight",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        NULL, NULL, hInst, NULL
    );

    // Enable Windows 11 dark title bar
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (hDwm) {
        PFN_DwmSetWindowAttribute pDwm = (PFN_DwmSetWindowAttribute)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        if (pDwm) {
            BOOL dark = TRUE;
            pDwm(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        }
    }

    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return 0;
}

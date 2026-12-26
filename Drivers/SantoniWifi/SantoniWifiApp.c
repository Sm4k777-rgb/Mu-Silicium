//
// SantoniWifiApp.c — "4X Wi-Fi" (Classic Native Windows Light UI, 100% English)
// Connects to \\.\SantoniWifi (NDIS 6.30 WCN3620 driver) with full WPA2-PSK 4-way handshake.
//

#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include "SantoniWifi.h"

#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#define IDC_BTN_SCAN    101
#define IDC_BTN_CONN    102
#define IDC_BTN_DISC    103
#define IDC_EDIT_PASS   104
#define IDC_CHK_SHOW    105
#define IDC_LIST_APS    106
#define IDC_LBL_STAT    107
#define IDC_STATUSBAR   108
#define IDC_CHK_AUTO    109
#define IDT_REFRESH     201

#define WM_TRAYICON     (WM_APP + 1)
#define WM_RESTORE_APP  (WM_APP + 2)
#define ID_TRAY_ICON    1
#define IDM_TRAY_OPEN   301
#define IDM_TRAY_RECONN 302
#define IDM_TRAY_DISC   303
#define IDM_TRAY_EXIT   304

static HWND  gMainWnd   = NULL;
static HWND  gList      = NULL;
static HWND  gStat      = NULL;
static HWND  gStatusBar = NULL;
static HWND  gPass      = NULL;
static HWND  gChkShow   = NULL;
static HWND  gChkAuto   = NULL;
static HFONT gUiFont    = NULL;
static HFONT gBoldFont  = NULL;
static HFONT gMonoFont  = NULL;
static HICON gAppIcon   = NULL;
static BOOL  gTrayAdded = FALSE;
static BOOL  gReallyExit = FALSE;

static SANTONI_WIFI_SCAN_RESULT gScanRes;
static WCHAR gIniPath[MAX_PATH];

// Active WPA2 session keys (kept in memory for seamless Group Key / GTK Rekey + Auto-Reconnect)
static BOOL  gHasActiveWpa2 = FALSE;
static UCHAR gActiveKck[16];
static UCHAR gActiveKek[16];
static UCHAR gActiveGroupCipher = 4;
static BOOL  gWantConnected = FALSE;
static BOOL  gReconnecting  = FALSE;
static DWORD gLastReconnectTick = 0;
static SANTONI_WIFI_AP gLastAp;
static CHAR  gLastPass[68];

static const UCHAR gRsnIe[22] = {
    0x30, 0x14, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x04,
    0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04,
    0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02,
    0x00, 0x00
};

static HICON CreateWifiIcon(void)
{
    // Draw a crisp 32x32 blue Wi-Fi signal icon for the window & system tray
    const int sz = 32;
    HDC hScreen = GetDC(NULL);
    HDC hMem = CreateCompatibleDC(hScreen);
    HDC hMaskDc = CreateCompatibleDC(hScreen);

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = sz;
    bi.bmiHeader.biHeight      = -sz;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    DWORD *px = NULL;
    HBITMAP hColor = CreateDIBSection(hScreen, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    HBITMAP hMask  = CreateBitmap(sz, sz, 1, 1, NULL);

    if (px) {
        for (int y = 0; y < sz; y++) {
            for (int x = 0; x < sz; x++) {
                int dx = x - 16;
                int dy = y - 24;
                int d2 = dx * dx + dy * dy;
                BOOL hit = FALSE;
                if (d2 <= 9) {
                    hit = TRUE; // Center dot
                } else if (dy <= 0 && (dx * dx <= dy * dy * 2)) {
                    // 3 clean Wi-Fi arcs above the dot
                    if ((d2 >= 42 && d2 <= 74) ||
                        (d2 >= 125 && d2 <= 178) ||
                        (d2 >= 255 && d2 <= 330)) {
                        hit = TRUE;
                    }
                }
                px[y * sz + x] = hit ? 0xFF0078D7UL : 0x00000000UL;
            }
        }
    }

    HGDIOBJ oldM = SelectObject(hMaskDc, hMask);
    PatBlt(hMaskDc, 0, 0, sz, sz, WHITENESS);
    for (int y = 0; y < sz; y++) {
        for (int x = 0; x < sz; x++) {
            if (px && (px[y * sz + x] & 0xFF000000UL)) {
                SetPixel(hMaskDc, x, y, RGB(0, 0, 0));
            }
        }
    }
    SelectObject(hMaskDc, oldM);

    ICONINFO ii;
    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon    = TRUE;
    ii.hbmColor = hColor;
    ii.hbmMask  = hMask;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(hColor);
    DeleteObject(hMask);
    DeleteDC(hMem);
    DeleteDC(hMaskDc);
    ReleaseDC(NULL, hScreen);
    return hIcon ? hIcon : LoadIconW(NULL, IDI_APPLICATION);
}

static void TrayAddOrUpdate(HWND hwnd, const WCHAR *Tip)
{
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = hwnd;
    nid.uID              = ID_TRAY_ICON;
    nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon            = gAppIcon;
    lstrcpynW(nid.szTip, Tip ? Tip : L"4X Wi-Fi", 128);
    if (!gTrayAdded) {
        if (Shell_NotifyIconW(NIM_ADD, &nid)) gTrayAdded = TRUE;
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

static void TrayRemove(HWND hwnd)
{
    if (!gTrayAdded) return;
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd   = hwnd;
    nid.uID    = ID_TRAY_ICON;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    gTrayAdded = FALSE;
}

static void RestoreFromTray(HWND hwnd)
{
    ShowWindow(hwnd, SW_SHOW);
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
}

static void SaveLastNetwork(const SANTONI_WIFI_AP *ap)
{
    WCHAR ssidW[36] = { 0 }, bssidW[24] = { 0 }, num[16];
    if (ap->SsidLen > 0) MultiByteToWideChar(CP_UTF8, 0, ap->Ssid, -1, ssidW, 36);
    swprintf(bssidW, 24, L"%02X:%02X:%02X:%02X:%02X:%02X",
             ap->Bssid[0], ap->Bssid[1], ap->Bssid[2],
             ap->Bssid[3], ap->Bssid[4], ap->Bssid[5]);
    WritePrivateProfileStringW(L"LastNetwork", L"SSID", ssidW, gIniPath);
    WritePrivateProfileStringW(L"LastNetwork", L"BSSID", bssidW, gIniPath);
    swprintf(num, 16, L"%u", (unsigned)ap->Channel);
    WritePrivateProfileStringW(L"LastNetwork", L"Channel", num, gIniPath);
    swprintf(num, 16, L"%u", (unsigned)ap->Security);
    WritePrivateProfileStringW(L"LastNetwork", L"Security", num, gIniPath);
    swprintf(num, 16, L"%u", (unsigned)ap->GroupCipher);
    WritePrivateProfileStringW(L"LastNetwork", L"GroupCipher", num, gIniPath);
}

static BOOL LoadLastNetwork(void)
{
    WCHAR ssidW[36] = { 0 }, bssidW[24] = { 0 }, passW[68] = { 0 };
    GetPrivateProfileStringW(L"LastNetwork", L"SSID", L"", ssidW, 36, gIniPath);
    GetPrivateProfileStringW(L"LastNetwork", L"BSSID", L"", bssidW, 24, gIniPath);
    if (ssidW[0] == 0 || bssidW[0] == 0) return FALSE;

    unsigned int b[6] = { 0 };
    if (swscanf(bssidW, L"%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) return FALSE;

    ZeroMemory(&gLastAp, sizeof(gLastAp));
    for (int i = 0; i < 6; i++) gLastAp.Bssid[i] = (UCHAR)b[i];
    WideCharToMultiByte(CP_UTF8, 0, ssidW, -1, gLastAp.Ssid, 33, NULL, NULL);
    gLastAp.SsidLen     = (UCHAR)strlen(gLastAp.Ssid);
    gLastAp.Channel     = (UCHAR)GetPrivateProfileIntW(L"LastNetwork", L"Channel", 1, gIniPath);
    gLastAp.Security    = (UCHAR)GetPrivateProfileIntW(L"LastNetwork", L"Security", 1, gIniPath);
    gLastAp.GroupCipher = (UCHAR)GetPrivateProfileIntW(L"LastNetwork", L"GroupCipher", 4, gIniPath);

    if (gLastAp.Security) {
        GetPrivateProfileStringW(L"Passwords", ssidW, L"", passW, 66, gIniPath);
        if (passW[0] == 0) return FALSE;
        WideCharToMultiByte(CP_UTF8, 0, passW, -1, gLastPass, 66, NULL, NULL);
    } else {
        gLastPass[0] = '\0';
    }
    return TRUE;
}

static void SetLog(const WCHAR *Text)
{
    if (gStatusBar) {
        SendMessageW(gStatusBar, SB_SETTEXTW, 0, (LPARAM)Text);
        UpdateWindow(gStatusBar);
    }
}

// ============================================================================
// WPA2-PSK Crypto (PBKDF2-SHA1, PRF-384, HMAC-SHA1, RFC 3394 AES-128 Unwrap)
// ============================================================================

static BOOL HmacSha1(const UCHAR *Key, ULONG KeyLen, const UCHAR *Data, ULONG DataLen, UCHAR Out20[20])
{
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    BOOL ok = FALSE;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA1_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, NULL, 0, (PUCHAR)Key, KeyLen, 0) == 0) {
            if (BCryptHashData(hHash, (PUCHAR)Data, DataLen, 0) == 0 &&
                BCryptFinishHash(hHash, Out20, 20, 0) == 0) {
                ok = TRUE;
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
}

static BOOL DerivePmk(const CHAR *Pass, ULONG PassLen, const CHAR *Ssid, ULONG SsidLen, UCHAR Pmk[32])
{
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BOOL ok = FALSE;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA1_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG) == 0) {
        if (BCryptDeriveKeyPBKDF2(hAlg, (PUCHAR)Pass, PassLen, (PUCHAR)Ssid, SsidLen, 4096, Pmk, 32, 0) == 0) {
            ok = TRUE;
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
}

static BOOL DerivePtk(
    const UCHAR Pmk[32], const UCHAR Aa[6], const UCHAR Spa[6],
    const UCHAR ANonce[32], const UCHAR SNonce[32], UCHAR Ptk[48]
)
{
    static const CHAR Label[] = "Pairwise key expansion";
    UCHAR Buf[128];
    ULONG Pos = 0;

    memcpy(Buf + Pos, Label, 23); Pos += 23;
    if (memcmp(Aa, Spa, 6) < 0) {
        memcpy(Buf + Pos, Aa, 6);  Pos += 6;
        memcpy(Buf + Pos, Spa, 6); Pos += 6;
    } else {
        memcpy(Buf + Pos, Spa, 6); Pos += 6;
        memcpy(Buf + Pos, Aa, 6);  Pos += 6;
    }
    if (memcmp(ANonce, SNonce, 32) < 0) {
        memcpy(Buf + Pos, ANonce, 32); Pos += 32;
        memcpy(Buf + Pos, SNonce, 32); Pos += 32;
    } else {
        memcpy(Buf + Pos, SNonce, 32); Pos += 32;
        memcpy(Buf + Pos, ANonce, 32); Pos += 32;
    }

    UCHAR Out[60];
    for (UCHAR ctr = 0; ctr < 3; ctr++) {
        Buf[Pos] = ctr;
        if (!HmacSha1(Pmk, 32, Buf, Pos + 1, Out + ctr * 20)) return FALSE;
    }
    memcpy(Ptk, Out, 48);
    return TRUE;
}

static BOOL Aes128DecryptBlock(BCRYPT_KEY_HANDLE hKey, const UCHAR In[16], UCHAR Out[16])
{
    ULONG cb = 0;
    return (BCryptDecrypt(hKey, (PUCHAR)In, 16, NULL, NULL, 0, Out, 16, &cb, 0) == 0 && cb == 16);
}

static BOOL AesKeyUnwrap(const UCHAR Kek[16], const UCHAR *Cipher, ULONG CipherLen, UCHAR *Plain, ULONG *OutLen)
{
    if (CipherLen < 24 || (CipherLen % 8) != 0 || CipherLen > 256) return FALSE;
    ULONG n = (CipherLen / 8) - 1;

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) return FALSE;
    BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
    if (BCryptGenerateSymmetricKey(hAlg, &hKey, NULL, 0, (PUCHAR)Kek, 16, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return FALSE;
    }

    UCHAR A[8];
    memcpy(A, Cipher, 8);
    memcpy(Plain, Cipher + 8, n * 8);

    BOOL ok = TRUE;
    for (int j = 5; j >= 0 && ok; j--) {
        for (int i = (int)n; i >= 1 && ok; i--) {
            UINT64 t = (UINT64)n * (UINT64)j + (UINT64)i;
            UCHAR B[16], Dec[16];
            memcpy(B, A, 8);
            for (int k = 0; k < 8; k++) B[7 - k] ^= (UCHAR)((t >> (k * 8)) & 0xFF);
            memcpy(B + 8, Plain + (i - 1) * 8, 8);
            if (!Aes128DecryptBlock(hKey, B, Dec)) { ok = FALSE; break; }
            memcpy(A, Dec, 8);
            memcpy(Plain + (i - 1) * 8, Dec + 8, 8);
        }
    }

    BCryptDestroyKey(hKey);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    if (!ok) return FALSE;

    for (int k = 0; k < 8; k++) {
        if (A[k] != 0xA6) return FALSE;
    }
    *OutLen = n * 8;
    return TRUE;
}

static BOOL ParseGtkFromKeyData(const UCHAR *Data, ULONG Len, UCHAR Gtk[32], UCHAR *OutGtkLen, UCHAR *OutKeyId)
{
    ULONG Pos = 0;
    while (Pos + 2 <= Len) {
        UCHAR Tag = Data[Pos], TLen = Data[Pos + 1];
        if (Tag == 0xDD && TLen >= 22 && Pos + 2 + TLen <= Len) {
            if (Data[Pos + 2] == 0x00 && Data[Pos + 3] == 0x0F && Data[Pos + 4] == 0xAC && Data[Pos + 5] == 0x01) {
                UCHAR gLen = (UCHAR)(TLen - 6);
                if (gLen > 32) gLen = 32;
                *OutKeyId  = Data[Pos + 6] & 0x03;
                *OutGtkLen = gLen;
                memcpy(Gtk, Data + Pos + 8, gLen);
                return TRUE;
            }
        }
        if (Tag == 0xDD && TLen == 0) break;
        Pos += 2 + TLen;
    }
    return FALSE;
}

static BOOL WaitEapol(HANDLE h, SANTONI_WIFI_EAPOL_FRAME *Out, DWORD TimeoutMs)
{
    DWORD start = GetTickCount();
    while (GetTickCount() - start < TimeoutMs) {
        DWORD ret = 0;
        ZeroMemory(Out, sizeof(*Out));
        if (DeviceIoControl(h, IOCTL_SANTONI_WIFI_RECV_EAPOL, NULL, 0, Out, sizeof(*Out), &ret, NULL) &&
            Out->Length >= 99) {
            return TRUE;
        }
        Sleep(10);
    }
    return FALSE;
}

static BOOL RunWpa2Handshake(HANDLE h, const SANTONI_WIFI_STATUS *St, const CHAR *Pass)
{
    UCHAR Pmk[32], Ptk[48], SNonce[32];
    SetLog(L"WPA2: Deriving PMK (PBKDF2-SHA1)...");
    if (!DerivePmk(Pass, (ULONG)strlen(Pass), St->CurSsid, St->CurSsidLen, Pmk)) {
        SetLog(L"WPA2: PBKDF2 key derivation failed.");
        return FALSE;
    }

    BCryptGenRandom(NULL, SNonce, 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG);

    SetLog(L"WPA2: Waiting for EAPOL M1 from router...");
    SANTONI_WIFI_EAPOL_FRAME M1;
    BOOL gotM1 = FALSE;
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < 6000) {
        if (WaitEapol(h, &M1, 500)) {
            if (M1.Data[1] == 3 && M1.Data[4] == 2) {
                USHORT ki = ((USHORT)M1.Data[5] << 8) | M1.Data[6];
                if ((ki & 0x0088) == 0x0088 && (ki & 0x0100) == 0) {
                    gotM1 = TRUE;
                    break;
                }
            }
        }
    }
    if (!gotM1) {
        SetLog(L"WPA2: Timed out waiting for M1.");
        return FALSE;
    }

    UCHAR ANonce[32], ReplayM1[8];
    memcpy(ReplayM1, M1.Data + 9, 8);
    memcpy(ANonce,   M1.Data + 17, 32);

    if (!DerivePtk(Pmk, St->CurBssid, St->SelfMac, ANonce, SNonce, Ptk)) {
        SetLog(L"WPA2: PTK derivation failed.");
        return FALSE;
    }
    const UCHAR *Kck = Ptk;
    const UCHAR *Kek = Ptk + 16;
    const UCHAR *Tk  = Ptk + 32;

    UCHAR RsnIe[22];
    memcpy(RsnIe, gRsnIe, sizeof(RsnIe));
    RsnIe[7] = (St->CurGroupCipher == 2) ? 2 : 4;

    SetLog(L"WPA2: Sending EAPOL M2...");
    SANTONI_WIFI_EAPOL_FRAME M2;
    ZeroMemory(&M2, sizeof(M2));
    M2.Length   = 99 + sizeof(RsnIe);
    M2.Data[0]  = M1.Data[0];
    M2.Data[1]  = 3;
    USHORT BodyLen = (USHORT)(95 + sizeof(RsnIe));
    M2.Data[2]  = (UCHAR)(BodyLen >> 8);
    M2.Data[3]  = (UCHAR)(BodyLen & 0xFF);
    M2.Data[4]  = 2;
    M2.Data[5]  = 0x01;
    M2.Data[6]  = 0x0A;
    memcpy(M2.Data + 9,  ReplayM1, 8);
    memcpy(M2.Data + 17, SNonce, 32);
    M2.Data[97] = 0;
    M2.Data[98] = sizeof(RsnIe);
    memcpy(M2.Data + 99, RsnIe, sizeof(RsnIe));

    UCHAR Mic[20];
    HmacSha1(Kck, 16, M2.Data, M2.Length, Mic);
    memcpy(M2.Data + 81, Mic, 16);

    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_SEND_EAPOL, &M2, sizeof(M2), NULL, 0, &ret, NULL)) {
        SetLog(L"WPA2: Failed to transmit M2.");
        return FALSE;
    }

    SetLog(L"WPA2: Waiting for EAPOL M3 (verifying password)...");
    SANTONI_WIFI_EAPOL_FRAME M3;
    BOOL gotM3 = FALSE;
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 6000) {
        if (WaitEapol(h, &M3, 500)) {
            if (M3.Data[1] == 3 && M3.Data[4] == 2) {
                USHORT ki = ((USHORT)M3.Data[5] << 8) | M3.Data[6];
                if ((ki & 0x0188) == 0x0188) {
                    gotM3 = TRUE;
                    break;
                }
            }
        }
    }
    if (!gotM3) {
        SetLog(L"WPA2: Timed out waiting for M3 (check password).");
        return FALSE;
    }

    SANTONI_WIFI_KEYS Keys;
    ZeroMemory(&Keys, sizeof(Keys));
    memcpy(Keys.PtkTk, Tk, 16);
    Keys.GroupCipher = (St->CurGroupCipher == 2) ? 2 : 4;

    USHORT KdLen = ((USHORT)M3.Data[97] << 8) | M3.Data[98];
    if (KdLen >= 24 && (99UL + KdLen) <= M3.Length) {
        UCHAR Plain[256];
        ULONG PlainLen = 0;
        if (AesKeyUnwrap(Kek, M3.Data + 99, KdLen, Plain, &PlainLen)) {
            if (ParseGtkFromKeyData(Plain, PlainLen, Keys.Gtk, &Keys.GtkLen, &Keys.GtkKeyId)) {
                Keys.HasGtk = 1;
            }
        }
    }

    SetLog(L"WPA2: Sending M4 and installing hardware AES-CCMP keys...");
    SANTONI_WIFI_EAPOL_FRAME M4;
    ZeroMemory(&M4, sizeof(M4));
    M4.Length   = 99;
    M4.Data[0]  = M3.Data[0];
    M4.Data[1]  = 3;
    M4.Data[2]  = 0;
    M4.Data[3]  = 95;
    M4.Data[4]  = 2;
    M4.Data[5]  = 0x03;
    M4.Data[6]  = 0x0A;
    memcpy(M4.Data + 9, M3.Data + 9, 8);

    HmacSha1(Kck, 16, M4.Data, M4.Length, Mic);
    memcpy(M4.Data + 81, Mic, 16);

    DeviceIoControl(h, IOCTL_SANTONI_WIFI_SEND_EAPOL, &M4, sizeof(M4), NULL, 0, &ret, NULL);
    Sleep(30);

    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_SET_KEYS, &Keys, sizeof(Keys), NULL, 0, &ret, NULL)) {
        SetLog(L"WPA2: Failed to program keys into WCN3620.");
        return FALSE;
    }

    // Save KCK/KEK so background timer can handle WPA2 Group Key (GTK) rotation seamlessly!
    memcpy(gActiveKck, Kck, 16);
    memcpy(gActiveKek, Kek, 16);
    gActiveGroupCipher = Keys.GroupCipher;
    gHasActiveWpa2     = TRUE;

    SetLog(L"Connected (WPA2-CCMP). Waiting for Windows DHCP IP address...");
    return TRUE;
}

static void PollGroupKeyRekey(HANDLE h)
{
    if (!gHasActiveWpa2) return;
    SANTONI_WIFI_EAPOL_FRAME Frm;
    DWORD ret = 0;
    ZeroMemory(&Frm, sizeof(Frm));
    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_RECV_EAPOL, NULL, 0, &Frm, sizeof(Frm), &ret, NULL) || Frm.Length < 99) {
        return;
    }
    if (Frm.Data[1] != 3 || Frm.Data[4] != 2) return;
    USHORT ki = ((USHORT)Frm.Data[5] << 8) | Frm.Data[6];
    // Group Key M1: Pairwise(0x0008)==0, Ack(0x0080)==1, MIC(0x0100)==1, Secure(0x0200)==1
    if ((ki & 0x0008) == 0 && (ki & 0x0380) == 0x0380) {
        USHORT KdLen = ((USHORT)Frm.Data[97] << 8) | Frm.Data[98];
        if (KdLen >= 24 && (99UL + KdLen) <= Frm.Length) {
            UCHAR Plain[256];
            ULONG PlainLen = 0;
            if (AesKeyUnwrap(gActiveKek, Frm.Data + 99, KdLen, Plain, &PlainLen)) {
                SANTONI_WIFI_KEYS Keys;
                ZeroMemory(&Keys, sizeof(Keys));
                Keys.GroupCipher = gActiveGroupCipher;
                if (ParseGtkFromKeyData(Plain, PlainLen, Keys.Gtk, &Keys.GtkLen, &Keys.GtkKeyId)) {
                    Keys.HasGtk = 1;
                    // Send Group Key M2 reply
                    SANTONI_WIFI_EAPOL_FRAME M2;
                    ZeroMemory(&M2, sizeof(M2));
                    M2.Length  = 99;
                    M2.Data[0] = Frm.Data[0];
                    M2.Data[1] = 3;
                    M2.Data[2] = 0;
                    M2.Data[3] = 95;
                    M2.Data[4] = 2;
                    M2.Data[5] = 0x03; // Secure=1, MIC=1
                    M2.Data[6] = 0x02; // Pairwise=0 (Group), Ver=2
                    memcpy(M2.Data + 9, Frm.Data + 9, 8);
                    UCHAR Mic[20];
                    HmacSha1(gActiveKck, 16, M2.Data, M2.Length, Mic);
                    memcpy(M2.Data + 81, Mic, 16);
                    DeviceIoControl(h, IOCTL_SANTONI_WIFI_SEND_EAPOL, &M2, sizeof(M2), NULL, 0, &ret, NULL);
                    // Install rotated GTK into WCN3620 hardware
                    DeviceIoControl(h, IOCTL_SANTONI_WIFI_SET_KEYS, &Keys, sizeof(Keys), NULL, 0, &ret, NULL);
                    SetLog(L"WPA2 Group Key (GTK) rotated seamlessly.");
                }
            }
        }
    }
}

// ============================================================================
// UI Logic (Native Windows Light Style)
// ============================================================================

static HANDLE OpenWifiDriver(DWORD *OutErr)
{
    HANDLE h = CreateFileW(SANTONI_WIFI_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (OutErr) *OutErr = (h == INVALID_HANDLE_VALUE) ? GetLastError() : 0;
    return h;
}

static void ConnectToAp(const SANTONI_WIFI_AP *ap, const CHAR *passA, const WCHAR *passW);

static void RefreshStatus(void)
{
    DWORD err = 0;
    HANDLE h = OpenWifiDriver(&err);
    if (h == INVALID_HANDLE_VALUE) {
        WCHAR buf[160];
        swprintf(buf, 160, L"Status: Driver not available (Win32 Error %lu) — Run install_wifi.bat as Administrator", err);
        SetWindowTextW(gStat, buf);
        return;
    }

    SANTONI_WIFI_STATUS st;
    ZeroMemory(&st, sizeof(st));
    DWORD ret = 0;
    DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);

    // Handle WPA2 Group Key Rekey while connected!
    if (st.LinkState == SANTONI_LINK_CONNECTED) {
        PollGroupKeyRekey(h);
    }
    CloseHandle(h);

    const WCHAR *stateStr = L"Disconnected";
    if (st.LinkState == SANTONI_LINK_AUTH)           stateStr = L"Authenticating...";
    else if (st.LinkState == SANTONI_LINK_ASSOC)     stateStr = L"Associating...";
    else if (st.LinkState == SANTONI_LINK_HANDSHAKE) stateStr = L"WPA2 Handshake...";
    else if (st.LinkState == SANTONI_LINK_CONNECTED) stateStr = L"Connected";

    WCHAR ssidW[36] = L"None";
    if (st.CurSsidLen > 0) MultiByteToWideChar(CP_UTF8, 0, st.CurSsid, -1, ssidW, 36);

    WCHAR buf[256];
    swprintf(buf, 256, L"Status: %ls (%ls)   |   TX: %lu   RX: %lu   |   Stage: %lu/4   FW: %u.%u.%u.%u",
             stateStr, ssidW, st.TxDataFrames, st.RxDataFrames,
             st.Stage, st.FwMajor, st.FwMinor, st.FwVersion, st.FwRevision);
    SetWindowTextW(gStat, buf);

    if (gMainWnd) {
        WCHAR tip[128];
        if (st.LinkState == SANTONI_LINK_CONNECTED) {
            swprintf(tip, 128, L"4X Wi-Fi: Connected (%ls)", ssidW);
        } else {
            swprintf(tip, 128, L"4X Wi-Fi: %ls", stateStr);
        }
        TrayAddOrUpdate(gMainWnd, tip);
    }

    // Auto-reconnect with 5-second cooldown if router dropped us (e.g. after screen-off/idle)
    DWORD now = GetTickCount();
    if (gWantConnected && !gReconnecting && st.Stage >= 4 && st.LinkState == SANTONI_LINK_DISCONNECTED &&
        (now - gLastReconnectTick >= 5000) &&
        gChkAuto && SendMessageW(gChkAuto, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        gLastReconnectTick = now;
        gReconnecting = TRUE;
        SetLog(L"Connection lost — auto-reconnecting...");
        WCHAR passW[68] = { 0 };
        MultiByteToWideChar(CP_UTF8, 0, gLastPass, -1, passW, 66);
        ConnectToAp(&gLastAp, gLastPass, passW);
        gReconnecting = FALSE;
    }
}

static void LoadSavedPasswordForSelection(void)
{
    int sel = ListView_GetNextItem(gList, -1, LVNI_SELECTED);
    if (sel < 0 || (ULONG)sel >= gScanRes.Count) return;
    SANTONI_WIFI_AP *ap = &gScanRes.Aps[sel];
    if (ap->SsidLen == 0) return;

    WCHAR ssidW[36], savedPass[68];
    MultiByteToWideChar(CP_UTF8, 0, ap->Ssid, -1, ssidW, 36);
    GetPrivateProfileStringW(L"Passwords", ssidW, L"", savedPass, 66, gIniPath);
    if (savedPass[0] != 0) {
        SetWindowTextW(gPass, savedPass);
    }
}

static void DoScan(void)
{
    DWORD err = 0;
    HANDLE h = OpenWifiDriver(&err);
    if (h == INVALID_HANDLE_VALUE) {
        WCHAR msg[128];
        swprintf(msg, 128, L"Cannot open SantoniWifi driver (Error %lu).", err);
        SetLog(msg);
        return;
    }

    ListView_DeleteAllItems(gList);
    SetLog(L"Scanning 2.4 GHz channels (1-11)...");

    DWORD ret = 0;
    ZeroMemory(&gScanRes, sizeof(gScanRes));
    if (DeviceIoControl(h, IOCTL_SANTONI_WIFI_SCAN, NULL, 0, &gScanRes, sizeof(gScanRes), &ret, NULL)) {
        for (ULONG i = 0; i < gScanRes.Count; i++) {
            SANTONI_WIFI_AP *ap = &gScanRes.Aps[i];
            WCHAR ssidW[36], rssiW[16], chW[8], bssidW[24];
            if (ap->SsidLen == 0) lstrcpyW(ssidW, L"<Hidden Network>");
            else MultiByteToWideChar(CP_UTF8, 0, ap->Ssid, -1, ssidW, 36);

            swprintf(rssiW, 16, L"%d dBm", (int)ap->Rssi);
            swprintf(chW, 8, L"%u", (unsigned)ap->Channel);
            swprintf(bssidW, 24, L"%02X:%02X:%02X:%02X:%02X:%02X",
                     ap->Bssid[0], ap->Bssid[1], ap->Bssid[2],
                     ap->Bssid[3], ap->Bssid[4], ap->Bssid[5]);

            LVITEMW item;
            ZeroMemory(&item, sizeof(item));
            item.mask    = LVIF_TEXT;
            item.iItem   = (int)i;
            item.pszText = ssidW;
            ListView_InsertItem(gList, &item);
            ListView_SetItemText(gList, (int)i, 1, rssiW);
            ListView_SetItemText(gList, (int)i, 2, chW);
            ListView_SetItemText(gList, (int)i, 3, ap->Security ? L"WPA2" : L"Open");
            ListView_SetItemText(gList, (int)i, 4, bssidW);
        }
        WCHAR msg[128];
        swprintf(msg, 128, L"Scan complete: %lu network(s) found.", gScanRes.Count);
        SetLog(msg);
    } else {
        WCHAR msg[128];
        swprintf(msg, 128, L"Scan failed (Error %lu).", GetLastError());
        SetLog(msg);
    }
    CloseHandle(h);
    RefreshStatus();
}

static void ConnectToAp(const SANTONI_WIFI_AP *ap, const CHAR *passA, const WCHAR *passW)
{
    DWORD err = 0;
    HANDLE h = OpenWifiDriver(&err);
    if (h == INVALID_HANDLE_VALUE) {
        WCHAR msg[128];
        swprintf(msg, 128, L"Cannot open SantoniWifi driver (Error %lu).", err);
        SetLog(msg);
        return;
    }

    gHasActiveWpa2 = FALSE;
    SetLog(L"Connecting (802.11 Authentication & Association)...");

    SANTONI_WIFI_CONNECT_REQ req;
    ZeroMemory(&req, sizeof(req));
    memcpy(req.Bssid, ap->Bssid, 6);
    req.Channel     = ap->Channel;
    req.Security    = ap->Security;
    req.SsidLen     = ap->SsidLen;
    memcpy(req.Ssid, ap->Ssid, 33);
    req.GroupCipher = ap->GroupCipher;

    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_CONNECT, &req, sizeof(req), NULL, 0, &ret, NULL)) {
        SANTONI_WIFI_STATUS st; ZeroMemory(&st, sizeof(st));
        DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);
        WCHAR msg[240];
        swprintf(msg, 240, L"Err=%lu AssocSt=0x%lX Grp=%u Hal=0x%lX Self=%u/%u RxD=%lu",
                 st.LastError, st.DbgAssocStatus, (unsigned)st.CurGroupCipher,
                 st.DbgHalMask, (unsigned)st.SelfStaIndex, (unsigned)st.SelfDpuDescIdx, st.DbgAuthRxDelta);
        SetLog(msg);
        CloseHandle(h);
        return;
    }

    BOOL connected = TRUE;
    if (ap->Security) {
        SANTONI_WIFI_STATUS st; ZeroMemory(&st, sizeof(st));
        DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);
        connected = RunWpa2Handshake(h, &st, passA);
        if (!connected) {
            DeviceIoControl(h, IOCTL_SANTONI_WIFI_DISCONNECT, NULL, 0, NULL, 0, &ret, NULL);
        }
    } else {
        SetLog(L"Connected (Open network). Waiting for Windows DHCP IP address...");
    }

    if (connected) {
        gLastAp = *ap;
        lstrcpynA(gLastPass, passA, 67);
        gWantConnected = TRUE;
        SaveLastNetwork(ap);
        if (ap->Security && ap->SsidLen > 0) {
            WCHAR ssidW[36];
            MultiByteToWideChar(CP_UTF8, 0, ap->Ssid, -1, ssidW, 36);
            WritePrivateProfileStringW(L"Passwords", ssidW, passW, gIniPath);
        }
    }

    CloseHandle(h);
}

static void DoConnect(void)
{
    int sel = ListView_GetNextItem(gList, -1, LVNI_SELECTED);
    if (sel < 0 || (ULONG)sel >= gScanRes.Count) {
        SetLog(L"Please select a Wi-Fi network from the list first.");
        return;
    }
    SANTONI_WIFI_AP *ap = &gScanRes.Aps[sel];

    WCHAR passW[68];
    CHAR  passA[68];
    GetWindowTextW(gPass, passW, 66);
    WideCharToMultiByte(CP_UTF8, 0, passW, -1, passA, 66, NULL, NULL);

    if (ap->Security && strlen(passA) < 8) {
        SetLog(L"WPA2 requires a password of at least 8 characters.");
        return;
    }

    ConnectToAp(ap, passA, passW);
    RefreshStatus();
}

static void DoDisconnect(void)
{
    gWantConnected = FALSE;
    gHasActiveWpa2 = FALSE;
    HANDLE h = OpenWifiDriver(NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD ret = 0;
        DeviceIoControl(h, IOCTL_SANTONI_WIFI_DISCONNECT, NULL, 0, NULL, 0, &ret, NULL);
        CloseHandle(h);
    }
    SetLog(L"Disconnected.");
    RefreshStatus();
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_CREATE: {
            // Top toolbar buttons (native Windows style)
            HWND bScan = CreateWindowW(L"BUTTON", L"Scan", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                12, 10, 96, 28, hwnd, (HMENU)IDC_BTN_SCAN, NULL, NULL);
            HWND bConn = CreateWindowW(L"BUTTON", L"Connect", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                116, 10, 104, 28, hwnd, (HMENU)IDC_BTN_CONN, NULL, NULL);
            HWND bDisc = CreateWindowW(L"BUTTON", L"Disconnect", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                228, 10, 104, 28, hwnd, (HMENU)IDC_BTN_DISC, NULL, NULL);
            gChkAuto = CreateWindowW(L"BUTTON", L"Auto-reconnect", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                348, 14, 130, 20, hwnd, (HMENU)IDC_CHK_AUTO, NULL, NULL);
            SendMessageW(gChkAuto, BM_SETCHECK, BST_CHECKED, 0);

            // Password row
            HWND lblP = CreateWindowW(L"STATIC", L"Password:", WS_CHILD | WS_VISIBLE,
                12, 49, 68, 20, hwnd, NULL, NULL, NULL);
            gPass = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_PASSWORD,
                84, 46, 280, 23, hwnd, (HMENU)IDC_EDIT_PASS, NULL, NULL);
            gChkShow = CreateWindowW(L"BUTTON", L"Show password", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                374, 48, 130, 20, hwnd, (HMENU)IDC_CHK_SHOW, NULL, NULL);

            // Adapter status summary line
            gStat = CreateWindowW(L"STATIC", L"Status: Initializing...", WS_CHILD | WS_VISIBLE,
                12, 78, 576, 20, hwnd, (HMENU)IDC_LBL_STAT, NULL, NULL);

            // Native Windows ListView (Device Manager / Network Connections white table look)
            gList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                12, 104, 576, 266, hwnd, (HMENU)IDC_LIST_APS, NULL, NULL);
            ListView_SetExtendedListViewStyle(gList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

            LVCOLUMNW col;
            ZeroMemory(&col, sizeof(col));
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.pszText = L"Network (SSID)"; col.cx = 200; ListView_InsertColumn(gList, 0, &col);
            col.pszText = L"Signal";         col.cx = 76;  ListView_InsertColumn(gList, 1, &col);
            col.pszText = L"Ch";             col.cx = 44;  ListView_InsertColumn(gList, 2, &col);
            col.pszText = L"Security";       col.cx = 72;  ListView_InsertColumn(gList, 3, &col);
            col.pszText = L"BSSID";          col.cx = 158; ListView_InsertColumn(gList, 4, &col);

            // Native bottom status bar
            gStatusBar = CreateWindowExW(0, STATUSCLASSNAMEW, L"Ready. Click Scan to search for 2.4 GHz Wi-Fi networks.",
                WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                0, 0, 0, 0, hwnd, (HMENU)IDC_STATUSBAR, NULL, NULL);

            SendMessageW(bScan,    WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(bConn,    WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(bDisc,    WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(gChkAuto, WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(lblP,     WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(gPass,    WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(gChkShow, WM_SETFONT, (WPARAM)gUiFont, TRUE);
            SendMessageW(gStat,    WM_SETFONT, (WPARAM)gBoldFont, TRUE);
            SendMessageW(gList,    WM_SETFONT, (WPARAM)gUiFont, TRUE);

            gMainWnd = hwnd;
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)gAppIcon);
            SendMessageW(hwnd, WM_SETICON, ICON_BIG,   (LPARAM)gAppIcon);
            TrayAddOrUpdate(hwnd, L"4X Wi-Fi: Initializing...");

            if (LoadLastNetwork()) {
                gWantConnected = TRUE;
                gLastReconnectTick = GetTickCount() - 5000;
            }

            SetTimer(hwnd, IDT_REFRESH, 600, NULL);
            RefreshStatus();
            return 0;
        }
        case WM_SIZE: {
            if (wp == SIZE_MINIMIZED) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            int w = LOWORD(lp), h = HIWORD(lp);
            int sbH = 22;
            if (gStatusBar) {
                SendMessageW(gStatusBar, WM_SIZE, 0, 0);
                RECT rSb; GetWindowRect(gStatusBar, &rSb);
                sbH = rSb.bottom - rSb.top;
            }
            if (gStat) MoveWindow(gStat, 12, 78, (w > 24) ? (w - 24) : 100, 20, TRUE);
            if (gList) MoveWindow(gList, 12, 104, (w > 24) ? (w - 24) : 100, (h > 114 + sbH) ? (h - 114 - sbH) : 100, TRUE);
            return 0;
        }
        case WM_CLOSE: {
            if (!gReallyExit && (gWantConnected || (gChkAuto && SendMessageW(gChkAuto, BM_GETCHECK, 0, 0) == BST_CHECKED))) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_POWERBROADCAST: {
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                gLastReconnectTick = 0;
                RefreshStatus();
            }
            return TRUE;
        }
        case WM_RESTORE_APP:
            RestoreFromTray(hwnd);
            return 0;
        case WM_TRAYICON: {
            if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
                RestoreFromTray(hwnd);
            } else if (lp == WM_RBUTTONUP) {
                POINT pt;
                GetCursorPos(&pt);
                HMENU hMenu = CreatePopupMenu();
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_OPEN,   L"Open 4X Wi-Fi");
                SetMenuDefaultItem(hMenu, IDM_TRAY_OPEN, FALSE);
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_RECONN, L"Reconnect");
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_DISC,   L"Disconnect");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_EXIT,   L"Exit");
                SetForegroundWindow(hwnd);
                TrackPopupMenu(hMenu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, NULL);
                DestroyMenu(hMenu);
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == IDT_REFRESH) RefreshStatus();
            return 0;
        case WM_NOTIFY: {
            NMHDR *nm = (NMHDR *)lp;
            if (nm->idFrom == IDC_LIST_APS && nm->code == LVN_ITEMCHANGED) {
                NMLISTVIEW *lv = (NMLISTVIEW *)lp;
                if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) {
                    LoadSavedPasswordForSelection();
                }
            }
            break;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_BTN_SCAN)         { DoScan(); return 0; }
            else if (LOWORD(wp) == IDC_BTN_CONN)    { DoConnect(); return 0; }
            else if (LOWORD(wp) == IDC_BTN_DISC)    { DoDisconnect(); return 0; }
            else if (LOWORD(wp) == IDM_TRAY_OPEN)   { RestoreFromTray(hwnd); return 0; }
            else if (LOWORD(wp) == IDM_TRAY_RECONN) {
                if (gLastAp.SsidLen > 0) {
                    gWantConnected = TRUE;
                    gLastReconnectTick = 0;
                    WCHAR passW[68] = { 0 };
                    MultiByteToWideChar(CP_UTF8, 0, gLastPass, -1, passW, 66);
                    ConnectToAp(&gLastAp, gLastPass, passW);
                    RefreshStatus();
                }
                return 0;
            }
            else if (LOWORD(wp) == IDM_TRAY_DISC)   { DoDisconnect(); return 0; }
            else if (LOWORD(wp) == IDM_TRAY_EXIT)   { gReallyExit = TRUE; DestroyWindow(hwnd); return 0; }
            else if (LOWORD(wp) == IDC_CHK_SHOW) {
                BOOL show = (SendMessageW(gChkShow, BM_GETCHECK, 0, 0) == BST_CHECKED);
                SendMessageW(gPass, EM_SETPASSWORDCHAR, show ? 0 : L'*', 0);
                InvalidateRect(gPass, NULL, TRUE);
                return 0;
            }
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = (HDC)wp;
            SetBkColor(hdc, RGB(255, 255, 255));
            return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        case WM_DESTROY:
            KillTimer(hwnd, IDT_REFRESH);
            TrayRemove(hwnd);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int showCmd)
{
    (void)hPrev; (void)cmdLine;

    // Single-instance guard: if already running in tray, restore existing window!
    HANDLE hMutex = CreateMutexW(NULL, FALSE, L"Local\\Santoni4XWifiSingleInstance");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"Santoni4XWifiWnd", NULL);
        if (existing) PostMessageW(existing, WM_RESTORE_APP, 0, 0);
        CloseHandle(hMutex);
        return 0;
    }

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC  = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    GetEnvironmentVariableW(L"LOCALAPPDATA", gIniPath, MAX_PATH - 20);
    lstrcatW(gIniPath, L"\\4XWiFi.ini");

    gUiFont   = CreateFontW(-14, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    gBoldFont = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    gMonoFont = CreateFontW(-13, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH,   L"Consolas");
    gAppIcon  = CreateWifiIcon();

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hIcon         = gAppIcon;
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"Santoni4XWifiWnd";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, L"Santoni4XWifiWnd", L"4X Wi-Fi",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 640, 460,
        NULL, NULL, hInst, NULL
    );

    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (gAppIcon) DestroyIcon(gAppIcon);
    DeleteObject(gUiFont);
    DeleteObject(gBoldFont);
    DeleteObject(gMonoFont);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}

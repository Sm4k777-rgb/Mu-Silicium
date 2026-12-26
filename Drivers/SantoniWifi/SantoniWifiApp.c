//
// SantoniWifiApp.c — "4X Wi-Fi" Manager (Scan, Connect, WPA2-PSK 4-Way Handshake, Live Status)
// Native ARM64 dark-mode Win32 app using bcrypt.dll for PBKDF2/HMAC-SHA1/AES-KW.
//

#define UNICODE
#define _UNICODE
#include <windows.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include "SantoniWifi.h"

typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);

#define IDC_BTN_SCAN    101
#define IDC_BTN_CONN    102
#define IDC_BTN_DISC    103
#define IDC_EDIT_PASS   104
#define IDC_LIST_APS    105
#define IDC_LBL_STAT    106
#define IDC_LBL_LOG     107
#define IDT_REFRESH     201

static HWND   gList = NULL;
static HWND   gStat = NULL;
static HWND   gLog  = NULL;
static HWND   gPass = NULL;
static HFONT  gFont = NULL;
static HBRUSH gBgBrush   = NULL;
static HBRUSH gListBrush = NULL;

static SANTONI_WIFI_SCAN_RESULT gScanRes;

static const UCHAR gRsnIe[22] = {
    0x30, 0x14, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x04, // Group: CCMP
    0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, // Pairwise: CCMP
    0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, // AKM: PSK
    0x00, 0x00
};

// ============================================================================
// WPA2-PSK Crypto (PBKDF2-SHA1, PRF-384, HMAC-SHA1, RFC 3394 AES-128 Key Unwrap)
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
    const UCHAR Pmk[32],
    const UCHAR Aa[6],
    const UCHAR Spa[6],
    const UCHAR ANonce[32],
    const UCHAR SNonce[32],
    UCHAR Ptk[48]
)
{
    static const CHAR Label[] = "Pairwise key expansion";
    UCHAR Buf[128];
    ULONG Pos = 0;

    memcpy(Buf + Pos, Label, 23); Pos += 23; // includes trailing 0x00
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

// RFC 3394 AES-128 Key Unwrap (inLen must be >= 24 and multiple of 8; outLen = inLen - 8)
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

    // Verify default IV 0xA6A6A6A6A6A6A6A6
    for (int k = 0; k < 8; k++) {
        if (A[k] != 0xA6) return FALSE;
    }
    *OutLen = n * 8;
    return TRUE;
}

static BOOL ParseGtkFromKeyData(const UCHAR *Data, ULONG Len, UCHAR Gtk[16], UCHAR *OutKeyId)
{
    ULONG Pos = 0;
    while (Pos + 2 <= Len) {
        UCHAR Tag = Data[Pos];
        UCHAR TLen = Data[Pos + 1];
        if (Tag == 0xDD && TLen >= 22 && Pos + 2 + TLen <= Len) {
            // OUI 00-0F-AC, DataType 01 (GTK KDE)
            if (Data[Pos + 2] == 0x00 && Data[Pos + 3] == 0x0F && Data[Pos + 4] == 0xAC && Data[Pos + 5] == 0x01) {
                *OutKeyId = Data[Pos + 6] & 0x03;
                memcpy(Gtk, Data + Pos + 8, 16);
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
    SetWindowTextW(gLog, L"WPA2: вычисление ключа PMK (PBKDF2)...");
    UpdateWindow(gLog);
    if (!DerivePmk(Pass, (ULONG)strlen(Pass), St->CurSsid, St->CurSsidLen, Pmk)) {
        SetWindowTextW(gLog, L"WPA2: ошибка PBKDF2");
        return FALSE;
    }

    BCryptGenRandom(NULL, SNonce, 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG);

    // 1. Wait for M1
    SetWindowTextW(gLog, L"WPA2: ожидание M1 от роутера...");
    UpdateWindow(gLog);
    SANTONI_WIFI_EAPOL_FRAME M1;
    BOOL gotM1 = FALSE;
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < 6000) {
        if (WaitEapol(h, &M1, 500)) {
            if (M1.Data[1] == 3 && M1.Data[4] == 2) {
                USHORT ki = ((USHORT)M1.Data[5] << 8) | M1.Data[6];
                if ((ki & 0x0088) == 0x0088 && (ki & 0x0100) == 0) { // Pairwise + Ack, no MIC
                    gotM1 = TRUE;
                    break;
                }
            }
        }
    }
    if (!gotM1) {
        SetWindowTextW(gLog, L"WPA2: таймаут ожидания M1");
        return FALSE;
    }

    UCHAR ANonce[32], ReplayM1[8];
    memcpy(ReplayM1, M1.Data + 9, 8);
    memcpy(ANonce,   M1.Data + 17, 32);

    if (!DerivePtk(Pmk, St->CurBssid, St->SelfMac, ANonce, SNonce, Ptk)) {
        SetWindowTextW(gLog, L"WPA2: ошибка генерации PTK");
        return FALSE;
    }
    const UCHAR *Kck = Ptk;
    const UCHAR *Kek = Ptk + 16;
    const UCHAR *Tk  = Ptk + 32;

    // 2. Build & send M2
    SetWindowTextW(gLog, L"WPA2: отправка M2...");
    UpdateWindow(gLog);
    SANTONI_WIFI_EAPOL_FRAME M2;
    ZeroMemory(&M2, sizeof(M2));
    M2.Length   = 99 + sizeof(gRsnIe);
    M2.Data[0]  = M1.Data[0]; // EAPOL version
    M2.Data[1]  = 3;          // EAPOL-Key
    USHORT BodyLen = (USHORT)(95 + sizeof(gRsnIe));
    M2.Data[2]  = (UCHAR)(BodyLen >> 8);
    M2.Data[3]  = (UCHAR)(BodyLen & 0xFF);
    M2.Data[4]  = 2;          // RSN Key Descriptor
    M2.Data[5]  = 0x01;       // MIC=1
    M2.Data[6]  = 0x0A;       // Pairwise=1, Ver=2 (HMAC-SHA1 + AES-KW)
    memcpy(M2.Data + 9,  ReplayM1, 8);
    memcpy(M2.Data + 17, SNonce, 32);
    M2.Data[97] = 0;
    M2.Data[98] = sizeof(gRsnIe);
    memcpy(M2.Data + 99, gRsnIe, sizeof(gRsnIe));

    UCHAR Mic[20];
    HmacSha1(Kck, 16, M2.Data, M2.Length, Mic);
    memcpy(M2.Data + 81, Mic, 16);

    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_SEND_EAPOL, &M2, sizeof(M2), NULL, 0, &ret, NULL)) {
        SetWindowTextW(gLog, L"WPA2: ошибка отправки M2");
        return FALSE;
    }

    // 3. Wait for M3
    SetWindowTextW(gLog, L"WPA2: ожидание M3 (проверка пароля)...");
    UpdateWindow(gLog);
    SANTONI_WIFI_EAPOL_FRAME M3;
    BOOL gotM3 = FALSE;
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 6000) {
        if (WaitEapol(h, &M3, 500)) {
            if (M3.Data[1] == 3 && M3.Data[4] == 2) {
                USHORT ki = ((USHORT)M3.Data[5] << 8) | M3.Data[6];
                if ((ki & 0x0188) == 0x0188) { // Pairwise + Ack + MIC
                    gotM3 = TRUE;
                    break;
                }
            }
        }
    }
    if (!gotM3) {
        SetWindowTextW(gLog, L"WPA2: таймаут M3 (возможно неверный пароль!)");
        return FALSE;
    }

    // Unwrap GTK from M3 Key Data
    SANTONI_WIFI_KEYS Keys;
    ZeroMemory(&Keys, sizeof(Keys));
    memcpy(Keys.PtkTk, Tk, 16);

    USHORT KdLen = ((USHORT)M3.Data[97] << 8) | M3.Data[98];
    if (KdLen >= 24 && (99UL + KdLen) <= M3.Length) {
        UCHAR Plain[256];
        ULONG PlainLen = 0;
        if (AesKeyUnwrap(Kek, M3.Data + 99, KdLen, Plain, &PlainLen)) {
            if (ParseGtkFromKeyData(Plain, PlainLen, Keys.Gtk, &Keys.GtkKeyId)) {
                Keys.HasGtk = 1;
            }
        }
    }

    // 4. Build & send M4
    SetWindowTextW(gLog, L"WPA2: отправка M4 и установка ключей...");
    UpdateWindow(gLog);
    SANTONI_WIFI_EAPOL_FRAME M4;
    ZeroMemory(&M4, sizeof(M4));
    M4.Length   = 99;
    M4.Data[0]  = M3.Data[0];
    M4.Data[1]  = 3;
    M4.Data[2]  = 0;
    M4.Data[3]  = 95;
    M4.Data[4]  = 2;
    M4.Data[5]  = 0x03; // Secure=1, MIC=1
    M4.Data[6]  = 0x0A; // Pairwise=1, Ver=2
    memcpy(M4.Data + 9, M3.Data + 9, 8); // M3 Replay Counter

    HmacSha1(Kck, 16, M4.Data, M4.Length, Mic);
    memcpy(M4.Data + 81, Mic, 16);

    DeviceIoControl(h, IOCTL_SANTONI_WIFI_SEND_EAPOL, &M4, sizeof(M4), NULL, 0, &ret, NULL);
    Sleep(30); // Let M4 transmit unencrypted before enabling hardware CCMP

    // 5. Program hardware AES-CCMP keys & mark NDIS link Connected!
    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_SET_KEYS, &Keys, sizeof(Keys), NULL, 0, &ret, NULL)) {
        SetWindowTextW(gLog, L"WPA2: ошибка установки ключей в WCN3620");
        return FALSE;
    }

    SetWindowTextW(gLog, L"Подключено по WPA2-CCMP! Windows получает IP по DHCP...");
    return TRUE;
}

// ============================================================================
// UI Logic
// ============================================================================

static void RefreshStatus(void)
{
    HANDLE h = CreateFileW(SANTONI_WIFI_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        SetWindowTextW(gStat, L"Драйвер SantoniWifi v2 не найден (запустите install_wifi.bat)");
        return;
    }

    SANTONI_WIFI_STATUS st;
    ZeroMemory(&st, sizeof(st));
    DWORD ret = 0;
    DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);
    CloseHandle(h);

    const WCHAR *stateStr = L"Отключено";
    if (st.LinkState == SANTONI_LINK_AUTH)      stateStr = L"Авторизация...";
    else if (st.LinkState == SANTONI_LINK_ASSOC)     stateStr = L"Ассоциация...";
    else if (st.LinkState == SANTONI_LINK_HANDSHAKE) stateStr = L"WPA2 Handshake...";
    else if (st.LinkState == SANTONI_LINK_CONNECTED) stateStr = L"ПОДКЛЮЧЕНО";

    WCHAR ssidW[36] = L"-";
    if (st.CurSsidLen > 0) MultiByteToWideChar(CP_UTF8, 0, st.CurSsid, -1, ssidW, 36);

    WCHAR buf[256];
    swprintf(buf, 256, L"%ls (%ls) | TX=%lu  RX=%lu | FW=%u.%u.%u.%u | Err=%lu",
             stateStr, ssidW, st.TxDataFrames, st.RxDataFrames,
             st.FwMajor, st.FwMinor, st.FwVersion, st.FwRevision, st.LastError);
    SetWindowTextW(gStat, buf);
}

static void DoScan(void)
{
    HANDLE h = CreateFileW(SANTONI_WIFI_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        SetWindowTextW(gLog, L"Драйвер не открыт");
        return;
    }

    SendMessageW(gList, LB_RESETCONTENT, 0, 0);
    SetWindowTextW(gLog, L"Сканирую 2.4 ГГц (каналы 1..11)...");
    UpdateWindow(gLog);

    DWORD ret = 0;
    ZeroMemory(&gScanRes, sizeof(gScanRes));
    if (DeviceIoControl(h, IOCTL_SANTONI_WIFI_SCAN, NULL, 0, &gScanRes, sizeof(gScanRes), &ret, NULL)) {
        for (ULONG i = 0; i < gScanRes.Count; i++) {
            SANTONI_WIFI_AP *ap = &gScanRes.Aps[i];
            WCHAR ssidW[36];
            if (ap->SsidLen == 0) lstrcpyW(ssidW, L"<Скрытая сеть>");
            else MultiByteToWideChar(CP_UTF8, 0, ap->Ssid, -1, ssidW, 36);

            WCHAR line[160];
            swprintf(line, 160, L"%-24ls | %d dBm | Ch %2u | %ls",
                     ssidW, (int)ap->Rssi, (unsigned)ap->Channel,
                     ap->Security ? L"WPA2" : L"OPEN");
            SendMessageW(gList, LB_ADDSTRING, 0, (LPARAM)line);
        }
        WCHAR msg[128];
        swprintf(msg, 128, L"Найдено сетей: %lu. Выберите сеть, введите пароль и нажмите Подключиться.", gScanRes.Count);
        SetWindowTextW(gLog, msg);
    } else {
        SetWindowTextW(gLog, L"Ошибка сканирования");
    }
    CloseHandle(h);
    RefreshStatus();
}

static void DoConnect(void)
{
    LRESULT sel = SendMessageW(gList, LB_GETCURSEL, 0, 0);
    if (sel < 0 || (ULONG)sel >= gScanRes.Count) {
        SetWindowTextW(gLog, L"Сначала выберите Wi-Fi сеть в списке!");
        return;
    }
    SANTONI_WIFI_AP *ap = &gScanRes.Aps[sel];

    WCHAR passW[68];
    CHAR  passA[68];
    GetWindowTextW(gPass, passW, 66);
    WideCharToMultiByte(CP_UTF8, 0, passW, -1, passA, 66, NULL, NULL);

    if (ap->Security && strlen(passA) < 8) {
        SetWindowTextW(gLog, L"Для WPA2 введите пароль (минимум 8 символов)!");
        return;
    }

    HANDLE h = CreateFileW(SANTONI_WIFI_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        SetWindowTextW(gLog, L"Драйвер не открыт");
        return;
    }

    SetWindowTextW(gLog, L"Подключение (802.11 Auth + Assoc)...");
    UpdateWindow(gLog);

    SANTONI_WIFI_CONNECT_REQ req;
    ZeroMemory(&req, sizeof(req));
    memcpy(req.Bssid, ap->Bssid, 6);
    req.Channel  = ap->Channel;
    req.Security = ap->Security;
    req.SsidLen  = ap->SsidLen;
    memcpy(req.Ssid, ap->Ssid, 33);

    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_SANTONI_WIFI_CONNECT, &req, sizeof(req), NULL, 0, &ret, NULL)) {
        SANTONI_WIFI_STATUS st; ZeroMemory(&st, sizeof(st));
        DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);
        WCHAR err[128];
        swprintf(err, 128, L"Не удалось подключиться (код ошибки: %lu)", st.LastError);
        SetWindowTextW(gLog, err);
        CloseHandle(h);
        RefreshStatus();
        return;
    }

    if (ap->Security) {
        SANTONI_WIFI_STATUS st; ZeroMemory(&st, sizeof(st));
        DeviceIoControl(h, IOCTL_SANTONI_WIFI_STATUS, NULL, 0, &st, sizeof(st), &ret, NULL);
        if (!RunWpa2Handshake(h, &st, passA)) {
            DeviceIoControl(h, IOCTL_SANTONI_WIFI_DISCONNECT, NULL, 0, NULL, 0, &ret, NULL);
        }
    } else {
        SetWindowTextW(gLog, L"Подключено к открытой сети! Windows получает IP...");
    }

    CloseHandle(h);
    RefreshStatus();
}

static void DoDisconnect(void)
{
    HANDLE h = CreateFileW(SANTONI_WIFI_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD ret = 0;
        DeviceIoControl(h, IOCTL_SANTONI_WIFI_DISCONNECT, NULL, 0, NULL, 0, &ret, NULL);
        CloseHandle(h);
    }
    SetWindowTextW(gLog, L"Отключено.");
    RefreshStatus();
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_CREATE: {
            HWND bScan = CreateWindowW(L"BUTTON", L"Сканировать", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                14, 12, 130, 34, hwnd, (HMENU)IDC_BTN_SCAN, NULL, NULL);
            HWND bConn = CreateWindowW(L"BUTTON", L"Подключиться", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                154, 12, 140, 34, hwnd, (HMENU)IDC_BTN_CONN, NULL, NULL);
            HWND bDisc = CreateWindowW(L"BUTTON", L"Отключить", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                304, 12, 115, 34, hwnd, (HMENU)IDC_BTN_DISC, NULL, NULL);

            HWND lblP = CreateWindowW(L"STATIC", L"Пароль:", WS_CHILD | WS_VISIBLE,
                14, 56, 70, 22, hwnd, NULL, NULL, NULL);
            gPass = CreateWindowW(L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                88, 53, 330, 26, hwnd, (HMENU)IDC_EDIT_PASS, NULL, NULL);

            gStat = CreateWindowW(L"STATIC", L"Инициализация...", WS_CHILD | WS_VISIBLE,
                14, 88, 560, 22, hwnd, (HMENU)IDC_LBL_STAT, NULL, NULL);
            gLog  = CreateWindowW(L"STATIC", L"Нажмите «Сканировать» чтобы найти сети Wi-Fi.", WS_CHILD | WS_VISIBLE,
                14, 112, 560, 22, hwnd, (HMENU)IDC_LBL_LOG, NULL, NULL);

            gList = CreateWindowW(L"LISTBOX", NULL,
                WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                14, 140, 560, 250, hwnd, (HMENU)IDC_LIST_APS, NULL, NULL);

            SendMessageW(bScan, WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(bConn, WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(bDisc, WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(lblP,  WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(gPass, WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(gStat, WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(gLog,  WM_SETFONT, (WPARAM)gFont, TRUE);
            SendMessageW(gList, WM_SETFONT, (WPARAM)gFont, TRUE);

            SetTimer(hwnd, IDT_REFRESH, 1500, NULL);
            RefreshStatus();
            return 0;
        }
        case WM_TIMER:
            if (wp == IDT_REFRESH) RefreshStatus();
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(215, 220, 230));
            SetBkColor(hdc, RGB(24, 24, 28));
            return (LRESULT)gBgBrush;
        }
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT: {
            HDC hdc = (HDC)wp;
            SetTextColor(hdc, RGB(240, 242, 248));
            SetBkColor(hdc, RGB(34, 36, 42));
            return (LRESULT)gListBrush;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_BTN_SCAN)      { DoScan(); return 0; }
            else if (LOWORD(wp) == IDC_BTN_CONN) { DoConnect(); return 0; }
            else if (LOWORD(wp) == IDC_BTN_DISC) { DoDisconnect(); return 0; }
            break;
        case WM_DESTROY:
            KillTimer(hwnd, IDT_REFRESH);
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
        0, L"Santoni4XWifiWnd", L"4X Wi-Fi",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 606, 444,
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

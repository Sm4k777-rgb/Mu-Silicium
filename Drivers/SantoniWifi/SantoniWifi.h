//
// SantoniWifi.h
// Shared IOCTL definitions between SantoniWifi.sys and 4X Wi-Fi.exe
//

#pragma once

#define SANTONI_WIFI_DOS_NAME       L"\\DosDevices\\SantoniWifi"
#define SANTONI_WIFI_WIN32_NAME     L"\\\\.\\SantoniWifi"

#define IOCTL_SANTONI_WIFI_STATUS   CTL_CODE(FILE_DEVICE_NETWORK, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_SCAN     CTL_CODE(FILE_DEVICE_NETWORK, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define SANTONI_WIFI_MAX_APS        32

#pragma pack(push, 1)
typedef struct _SANTONI_WIFI_STATUS {
    ULONG Stage;            // 0=init, 1=smd_ok, 2=nv_ok, 3=hal_start_ok, 4=dxe_ok (READY!)
    ULONG DxeCsrRaw;        // Initial read of DXE + 0x00 (check != 0xBAADBAAD)
    ULONG CcuIntRaw;        // Initial read of CCU + 0x10DC
    ULONG HalStartStatus;
    ULONG NvChunks;
    ULONG RxPacketsTotal;
    ULONG RxBeaconsTotal;
    ULONG LastError;
    UCHAR FwMajor;
    UCHAR FwMinor;
    UCHAR FwVersion;
    UCHAR FwRevision;
    CHAR  WlanVersion[65];
    CHAR  CrmVersion[65];
} SANTONI_WIFI_STATUS;

typedef struct _SANTONI_WIFI_AP {
    UCHAR Bssid[6];
    UCHAR Channel;
    UCHAR Security;         // 0 = Open, 1 = WPA/WPA2
    CHAR  Rssi;             // dBm (negative, e.g. -52)
    UCHAR SsidLen;
    CHAR  Ssid[33];
    UCHAR Reserved;
} SANTONI_WIFI_AP;

typedef struct _SANTONI_WIFI_SCAN_RESULT {
    ULONG           Count;
    ULONG           RxDuringScan;
    SANTONI_WIFI_AP Aps[SANTONI_WIFI_MAX_APS];
} SANTONI_WIFI_SCAN_RESULT;
#pragma pack(pop)

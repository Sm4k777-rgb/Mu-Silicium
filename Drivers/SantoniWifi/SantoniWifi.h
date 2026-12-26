//
// SantoniWifi.h
// Shared IOCTL definitions between SantoniWifi.sys (NDIS 6.20 Miniport) and 4X Wi-Fi.exe
//

#pragma once

#define SANTONI_WIFI_DOS_NAME           L"\\DosDevices\\SantoniWifi"
#define SANTONI_WIFI_WIN32_NAME         L"\\\\.\\SantoniWifi"

#define IOCTL_SANTONI_WIFI_STATUS       CTL_CODE(FILE_DEVICE_NETWORK, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_SCAN         CTL_CODE(FILE_DEVICE_NETWORK, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_CONNECT      CTL_CODE(FILE_DEVICE_NETWORK, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_DISCONNECT   CTL_CODE(FILE_DEVICE_NETWORK, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_RECV_EAPOL   CTL_CODE(FILE_DEVICE_NETWORK, 0x805, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_SEND_EAPOL   CTL_CODE(FILE_DEVICE_NETWORK, 0x806, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_SANTONI_WIFI_SET_KEYS     CTL_CODE(FILE_DEVICE_NETWORK, 0x807, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define SANTONI_WIFI_MAX_APS            32
#define SANTONI_WIFI_MAX_EAPOL          512

// LinkState values
#define SANTONI_LINK_DISCONNECTED       0
#define SANTONI_LINK_AUTH               1
#define SANTONI_LINK_ASSOC              2
#define SANTONI_LINK_HANDSHAKE          3
#define SANTONI_LINK_CONNECTED          4

#pragma pack(push, 1)
typedef struct _SANTONI_WIFI_STATUS {
    ULONG Stage;            // 0=init, 1=smd, 2=nv, 3=hal_start, 4=dxe_ready
    ULONG LinkState;        // SANTONI_LINK_*
    ULONG DxeCsrRaw;
    ULONG CcuIntRaw;
    ULONG HalStartStatus;
    ULONG NvChunks;
    ULONG RxPacketsTotal;
    ULONG RxBeaconsTotal;
    ULONG RxDataFrames;
    ULONG TxDataFrames;
    ULONG EapolRxCount;
    ULONG EapolTxCount;
    ULONG LastError;
    UCHAR FwMajor;
    UCHAR FwMinor;
    UCHAR FwVersion;
    UCHAR FwRevision;
    UCHAR SelfMac[6];
    UCHAR CurBssid[6];
    UCHAR CurChannel;
    UCHAR CurSecurity;      // 0=Open, 1=WPA2
    CHAR  CurRssi;
    UCHAR CurSsidLen;
    CHAR  CurSsid[33];
    USHORT AssocId;
    UCHAR BssIndex;
    UCHAR BssStaIndex;
    UCHAR SelfStaIndex;
    UCHAR SelfDpuDescIdx;
    ULONG DbgTxWq;
    ULONG DbgTxHCtrl;
    ULONG DbgTxHStat;
    ULONG DbgRxMgmtCnt;
    ULONG DbgHalMask;       // b0=Feat b1=UpdCh b2=AddSelf b3=SwCh b4=LinkSt b5=Join b6=CfgBss
    ULONG DbgOtaInd;        // 0=none, 1=TX_NO_ACK, 2=TX_ACKED, else 0x100|status
    ULONG DbgAuthRxDelta;   // RX packets during auth wait
    ULONG DbgLastMgmtSub;   // Last non-beacon mgmt subtype seen during auth
    ULONG DbgSelfSt;        // (RspLen << 16) | RspStatus from ADD_STA_SELF (0xDEAD = timeout)
    ULONG DbgTxSkbCtrl;     // DescSkb->Ctrl after TX
    ULONG DbgAssocStatus;   // IEEE 802.11 Assoc Response status code (0xFFFF = timeout)
    UCHAR CurGroupCipher;   // 4=CCMP, 2=TKIP (from AP Beacon RSN IE)
    UCHAR Reserved2[3];
} SANTONI_WIFI_STATUS;

typedef struct _SANTONI_WIFI_AP {
    UCHAR Bssid[6];
    UCHAR Channel;
    UCHAR Security;         // 0=Open, 1=WPA2
    CHAR  Rssi;
    UCHAR SsidLen;
    CHAR  Ssid[33];
    UCHAR GroupCipher;      // 4=CCMP, 2=TKIP
} SANTONI_WIFI_AP;

typedef struct _SANTONI_WIFI_SCAN_RESULT {
    ULONG           Count;
    ULONG           RxDuringScan;
    SANTONI_WIFI_AP Aps[SANTONI_WIFI_MAX_APS];
} SANTONI_WIFI_SCAN_RESULT;

typedef struct _SANTONI_WIFI_CONNECT_REQ {
    UCHAR Bssid[6];
    UCHAR Channel;
    UCHAR Security;         // 0=Open, 1=WPA2-PSK (AES-CCMP pairwise)
    UCHAR SsidLen;
    CHAR  Ssid[33];
    UCHAR GroupCipher;      // 4=CCMP, 2=TKIP
} SANTONI_WIFI_CONNECT_REQ;

typedef struct _SANTONI_WIFI_EAPOL_FRAME {
    ULONG Length;
    UCHAR Data[SANTONI_WIFI_MAX_EAPOL];
} SANTONI_WIFI_EAPOL_FRAME;

typedef struct _SANTONI_WIFI_KEYS {
    UCHAR PtkTk[16];        // 16-byte CCMP Temporal Key
    UCHAR Gtk[32];          // 16-byte CCMP or 32-byte TKIP Group Temporal Key
    UCHAR GtkLen;           // 16 (CCMP) or 32 (TKIP)
    UCHAR GtkKeyId;         // Usually 1 or 2
    UCHAR HasGtk;           // 1 if GTK is present
    UCHAR GroupCipher;      // 4=CCMP, 2=TKIP
} SANTONI_WIFI_KEYS;
#pragma pack(pop)

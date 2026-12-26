//
// SantoniWifi.c — v2.0.0: Full NDIS 6.20 Ethernet Miniport + WCN3620 (Pronto v3) 802.11 STA
// Supports Scan, Open/WPA2-PSK (hardware AES-CCMP), TX/RX Ethernet over 802.11 LLC/SNAP
// for Xiaomi Redmi 4X (santoni / MSM8940) — Windows 11 ARM64
//

#define NDIS_MINIPORT_DRIVER 1
#define NDIS630_MINIPORT     1

#include <ndis.h>
#include "SantoniWifi.h"

#define SANTONI_WIFI_TAG            'fWnS'
#define SANTONI_MAX_ETH_FRAME       1514UL
#define SANTONI_MTU                 1500UL
#define SANTONI_LINK_SPEED          72000000ULL // 72 Mbps (802.11n 20MHz)

// Physical MMIO addresses (MSM8940 / santoni)
#define SMEM_PHYS_BASE              0x86300000ULL
#define SMEM_PHYS_SIZE              0x00100000UL
#define APCS_IPC_PHYS_BASE          0x0B011000ULL
#define APCS_IPC_PHYS_SIZE          0x00001000UL
#define APCS_IPC_OFFSET             0x08UL
#define APCS_IPC_WCNSS_SMD_BIT      (1UL << 17)
#define DXE_PHYS_BASE               0x0A202000ULL
#define DXE_PHYS_SIZE               0x00001000UL
#define CCU_PHYS_BASE               0x0A204000ULL
#define CCU_PHYS_SIZE               0x00002000UL

// SMD constants
#define SMD_STATE_CLOSED            0U
#define SMD_STATE_OPENING           1U
#define SMD_STATE_OPENED            2U
#define SMD_B_FDSR                  0x04U
#define SMD_B_FCTS                  0x05U
#define SMD_B_FCD                   0x06U
#define SMD_B_FRI                   0x07U
#define SMD_B_FHEAD                 0x08U
#define SMD_B_FTAIL                 0x09U
#define SMD_B_FSTATE                0x0AU
#define SMD_B_FBLOCKREADINTR        0x0BU
#define SMD_B_TAIL                  0x0CU
#define SMD_B_HEAD                  0x10U
#define SMD_B_HALF_SIZE             20U
#define SMD_W_FDSR                  0x04U
#define SMD_W_FCTS                  0x08U
#define SMD_W_FCD                   0x0CU
#define SMD_W_FRI                   0x10U
#define SMD_W_FHEAD                 0x14U
#define SMD_W_FTAIL                 0x18U
#define SMD_W_FSTATE                0x1CU
#define SMD_W_FBLOCKREADINTR        0x20U
#define SMD_W_TAIL                  0x24U
#define SMD_W_HEAD                  0x28U
#define SMD_W_HALF_SIZE             44U
#define SMD_PKT_HDR_SIZE            20U

// WCN36XX HAL Message IDs
#define WCN36XX_HAL_START_REQ           0U
#define WCN36XX_HAL_STOP_REQ            2U
#define WCN36XX_HAL_INIT_SCAN_REQ       4U
#define WCN36XX_HAL_START_SCAN_REQ      6U
#define WCN36XX_HAL_END_SCAN_REQ        8U
#define WCN36XX_HAL_FINISH_SCAN_REQ     10U
#define WCN36XX_HAL_CONFIG_STA_REQ      12U
#define WCN36XX_HAL_DELETE_STA_REQ      14U
#define WCN36XX_HAL_CONFIG_BSS_REQ      16U
#define WCN36XX_HAL_DELETE_BSS_REQ      18U
#define WCN36XX_HAL_JOIN_REQ            20U
#define WCN36XX_HAL_SET_BSSKEY_REQ      24U
#define WCN36XX_HAL_SET_STAKEY_REQ      26U
#define WCN36XX_HAL_CH_SWITCH_REQ       42U
#define WCN36XX_HAL_SET_LINK_ST_REQ     44U
#define WCN36XX_HAL_MISSED_BEACON_IND   50U
#define WCN36XX_HAL_DOWNLOAD_NV_REQ     55U
#define WCN36XX_HAL_DEL_STA_CTX_IND     67U
#define WCN36XX_HAL_ADD_STA_SELF_REQ    125U
#define WCN36XX_HAL_DEL_STA_SELF_REQ    127U
#define WCN36XX_HAL_COEX_IND            129U
#define WCN36XX_HAL_OTA_TX_COMPL_IND    130U
#define WCN36XX_HAL_FEATURE_CAPS_EXCHANGE_REQ 175U
#define WCN36XX_HAL_UPDATE_CHANNEL_LIST_REQ   208U

#define HAL_SYS_MODE_SCAN               2UL
#define WCN36XX_HAL_LINK_IDLE_STATE     0UL
#define WCN36XX_HAL_LINK_PREASSOC_STATE 1UL
#define WCN36XX_HAL_LINK_POSTASSOC_STATE 2UL
#define WCN36XX_HAL_ED_NONE             0UL
#define WCN36XX_HAL_ED_TKIP             3UL
#define WCN36XX_HAL_ED_CCMP             4UL
#define WCN36XX_HAL_RX_ONLY             1UL
#define WCN36XX_HAL_TX_RX               2UL
#define WCN36XX_HAL_STA_INVALID_IDX     0xFFU
#define WCN36XX_HAL_BSS_INVALID_IDX     0xFFU
#define WCN36XX_DIFF_STA_PARAMS_V1_NOVHT 10UL
#define WCN36XX_DIFF_BSS_PARAMS_V1_NOVHT 12UL

#define WCN36XX_NV_FRAGMENT_SIZE        3072UL
#define WCN36XX_HAL_BUF_SIZE            4096UL

// TX BD constants
#define WCN36XX_BMU_WQ_TX               25UL
#define WCN36XX_TX_B_WQ_ID              0xAUL
#define WCN36XX_TX_U_WQ_ID              0x9UL
#define WCN36XX_BD_RATE_DATA            0UL
#define WCN36XX_BD_RATE_MGMT            2UL
#define WCN36XX_BD_RATE_CTRL            3UL
#define WCN36XX_TXBD_SSN_FILL_DPU_NON_QOS 1UL

// Pronto v3 DXE register offsets & flags
#define WCN36XX_CCU_DXE_INT_SELECT_PRONTO   0x10DCUL
#define WCN36XX_DXE_REG_CSR_RESET           0x0000UL
#define WCN36XX_DXE_ENCH_ADDR               0x0004UL
#define WCN36XX_DXE_REG_CH_EN               0x0008UL
#define WCN36XX_DXE_INT_MASK_REG            0x0018UL
#define WCN36XX_DXE_INT_SRC_RAW_REG         0x0020UL
#define WCN36XX_DXE_0_INT_CLR               0x0030UL
#define WCN36XX_DXE_0_INT_ED_CLR            0x0034UL
#define WCN36XX_DXE_0_INT_DONE_CLR          0x0038UL
#define WCN36XX_DXE_0_INT_ERR_CLR           0x003CUL
#define WCN36XX_DXE_REG_RESET               0x5C89UL

#define WCN36XX_DXE_TX_LOW_OFFSET           0x0400UL
#define WCN36XX_DXE_RX_LOW_OFFSET           0x0440UL
#define WCN36XX_DXE_RX_HIGH_OFFSET          0x04C0UL
#define WCN36XX_DXE_TX_HIGH_OFFSET          0x0500UL

#define WCN36XX_DXE_CH_STATUS_OFF           0x0004UL
#define WCN36XX_DXE_CH_SRC_ADDR_OFF         0x000CUL
#define WCN36XX_DXE_CH_DEST_ADDR_OFF        0x0014UL
#define WCN36XX_DXE_CH_NEXT_DESC_OFF        0x001CUL

#define WCN36XX_INT_MASK_CHAN_TX_L          0x00000001UL
#define WCN36XX_INT_MASK_CHAN_RX_L          0x00000002UL
#define WCN36XX_INT_MASK_CHAN_RX_H          0x00000008UL
#define WCN36XX_INT_MASK_CHAN_TX_H          0x00000010UL

#define WCN36XX_CH_STAT_INT_DONE_MASK       0x00008000UL
#define WCN36XX_CH_STAT_INT_ERR_MASK        0x00004000UL
#define WCN36XX_CH_STAT_INT_ED_MASK         0x00002000UL

#define WCN36XX_DXE_WQ_TX_PRONTO_V2         0x17UL
#define WCN36XX_DXE_WQ_TX_PRONTO_V3         0x6UL
#define WCN36XX_DXE_WQ_RX_L                 0xBUL
#define WCN36XX_DXE_WQ_RX_H                 0x4UL

#define WCN36xx_DXE_CTRL_VLD                (1UL << 0)
#define WCN36xx_DXE_CTRL_XTYPE(x)           ((ULONG)(x) << 1)
#define WCN36xx_DXE_CTRL_EOP                (1UL << 3)
#define WCN36xx_DXE_CTRL_SIQ                (1UL << 5)
#define WCN36xx_DXE_CTRL_DIQ                (1UL << 6)
#define WCN36xx_DXE_CTRL_PDU_REL            (1UL << 8)
#define WCN36xx_DXE_CTRL_BTHLD_SEL(x)       ((ULONG)(x) << 9)
#define WCN36xx_DXE_CTRL_PRIO(x)            ((ULONG)(x) << 13)
#define WCN36xx_DXE_CTRL_INT                (1UL << 17)
#define WCN36xx_DXE_CTRL_SWAP               (1UL << 20)
#define WCN36xx_DXE_CTRL_ENDIANNESS         (1UL << 21)

#define WCN36XX_DXE_CTRL_TX_L (WCN36xx_DXE_CTRL_XTYPE(2) | WCN36xx_DXE_CTRL_DIQ | \
    WCN36xx_DXE_CTRL_BTHLD_SEL(5) | WCN36xx_DXE_CTRL_PRIO(4) | WCN36xx_DXE_CTRL_INT | \
    WCN36xx_DXE_CTRL_SWAP | WCN36xx_DXE_CTRL_ENDIANNESS)

#define WCN36XX_DXE_CTRL_TX_H (WCN36xx_DXE_CTRL_XTYPE(2) | WCN36xx_DXE_CTRL_DIQ | \
    WCN36xx_DXE_CTRL_BTHLD_SEL(7) | WCN36xx_DXE_CTRL_PRIO(6) | WCN36xx_DXE_CTRL_INT | \
    WCN36xx_DXE_CTRL_SWAP | WCN36xx_DXE_CTRL_ENDIANNESS)

#define WCN36XX_DXE_CTRL_TX_H_BD  (WCN36xx_DXE_CTRL_VLD | WCN36xx_DXE_CTRL_XTYPE(2) | \
    WCN36xx_DXE_CTRL_DIQ | WCN36xx_DXE_CTRL_BTHLD_SEL(7) | WCN36xx_DXE_CTRL_PRIO(6) | \
    WCN36xx_DXE_CTRL_SWAP | WCN36xx_DXE_CTRL_ENDIANNESS)

#define WCN36XX_DXE_CTRL_TX_H_SKB (WCN36xx_DXE_CTRL_VLD | WCN36xx_DXE_CTRL_XTYPE(2) | \
    WCN36xx_DXE_CTRL_EOP | WCN36xx_DXE_CTRL_DIQ | WCN36xx_DXE_CTRL_BTHLD_SEL(7) | \
    WCN36xx_DXE_CTRL_PRIO(6) | WCN36xx_DXE_CTRL_INT | WCN36xx_DXE_CTRL_SWAP | \
    WCN36xx_DXE_CTRL_ENDIANNESS)

#define WCN36XX_DXE_CTRL_TX_L_BD  (WCN36xx_DXE_CTRL_VLD | WCN36xx_DXE_CTRL_XTYPE(2) | \
    WCN36xx_DXE_CTRL_DIQ | WCN36xx_DXE_CTRL_BTHLD_SEL(5) | WCN36xx_DXE_CTRL_PRIO(4) | \
    WCN36xx_DXE_CTRL_SWAP | WCN36xx_DXE_CTRL_ENDIANNESS)

#define WCN36XX_DXE_CTRL_TX_L_SKB (WCN36xx_DXE_CTRL_VLD | WCN36xx_DXE_CTRL_XTYPE(2) | \
    WCN36xx_DXE_CTRL_EOP | WCN36xx_DXE_CTRL_DIQ | WCN36xx_DXE_CTRL_BTHLD_SEL(5) | \
    WCN36xx_DXE_CTRL_PRIO(4) | WCN36xx_DXE_CTRL_INT | WCN36xx_DXE_CTRL_SWAP | \
    WCN36xx_DXE_CTRL_ENDIANNESS)

#define WCN36XX_DXE_CTRL_RX_L (WCN36xx_DXE_CTRL_VLD | WCN36xx_DXE_CTRL_XTYPE(3) | \
    WCN36xx_DXE_CTRL_EOP | WCN36xx_DXE_CTRL_SIQ | WCN36xx_DXE_CTRL_PDU_REL | \
    WCN36xx_DXE_CTRL_BTHLD_SEL(6) | WCN36xx_DXE_CTRL_PRIO(5) | WCN36xx_DXE_CTRL_INT | \
    WCN36xx_DXE_CTRL_SWAP)

#define WCN36XX_DXE_CTRL_RX_H (WCN36xx_DXE_CTRL_VLD | WCN36xx_DXE_CTRL_XTYPE(3) | \
    WCN36xx_DXE_CTRL_EOP | WCN36xx_DXE_CTRL_SIQ | WCN36xx_DXE_CTRL_PDU_REL | \
    WCN36xx_DXE_CTRL_BTHLD_SEL(8) | WCN36xx_DXE_CTRL_PRIO(6) | WCN36xx_DXE_CTRL_INT | \
    WCN36xx_DXE_CTRL_SWAP)

#define WCN36XX_DXE_CH_DEFAULT_CTL_RX_L ( \
    (1UL << 0) | (3UL << 1) | (1UL << 3) | (1UL << 5) | (1UL << 8) | \
    (6UL << 9) | (5UL << 13) | (1UL << 17) | (1UL << 18) | (1UL << 19) | \
    (1UL << 20) | (1UL << 21) | (1UL << 22) | (1UL << 26) | (1UL << 31))

#define WCN36XX_DXE_CH_DEFAULT_CTL_RX_H ( \
    (1UL << 0) | (3UL << 1) | (1UL << 3) | (1UL << 5) | (1UL << 8) | \
    (8UL << 9) | (6UL << 13) | (1UL << 17) | (1UL << 18) | (1UL << 19) | \
    (1UL << 20) | (1UL << 21) | (3UL << 22) | (1UL << 26) | (1UL << 31))

#define WCN36XX_DXE_CH_DEFAULT_CTL_TX_L ( \
    (1UL << 0) | (2UL << 1) | (1UL << 3) | (1UL << 6) | (1UL << 8) | \
    (5UL << 9) | (4UL << 13) | (1UL << 17) | (1UL << 18) | (1UL << 19) | \
    (1UL << 20) | (1UL << 21) | (0UL << 22) | (1UL << 26) | (1UL << 31))

#define WCN36XX_DXE_CH_DEFAULT_CTL_TX_H ( \
    (1UL << 0) | (2UL << 1) | (1UL << 3) | (1UL << 6) | (1UL << 8) | \
    (7UL << 9) | (6UL << 13) | (1UL << 17) | (1UL << 18) | (1UL << 19) | \
    (1UL << 20) | (1UL << 21) | (4UL << 22) | (1UL << 26) | (1UL << 31))

#define RX_LOW_DESC_NUM             128UL
#define RX_HIGH_DESC_NUM            40UL
#define TX_LOW_DESC_NUM             128UL  // 64 TX pairs
#define TX_HIGH_DESC_NUM            16UL   // 8 TX pairs
#define RX_BUF_STRIDE               4096UL
#define TX_BD_STRIDE                128UL
#define TX_BUF_STRIDE               2048UL
#define EAPOL_QUEUE_SIZE            16UL

#pragma pack(push, 1)
typedef struct _SMEM_PTABLE_ENTRY {
    ULONG Offset, Size, Flags; USHORT Host0, Host1; ULONG Cacheline, Reserved[7];
} SMEM_PTABLE_ENTRY;

typedef struct _SMEM_PTABLE {
    ULONG Magic, Version, NumEntries, Reserved[5];
    SMEM_PTABLE_ENTRY Entries[16];
} SMEM_PTABLE;

typedef struct _SMEM_PARTITION_HEADER {
    ULONG Magic; USHORT Host0, Host1; ULONG Size, OffsetFreeUncached, OffsetFreeCached, Reserved[3];
} SMEM_PARTITION_HEADER;

typedef struct _SMEM_PRIVATE_ENTRY {
    USHORT Canary, Item; ULONG Size; USHORT PaddingData, PaddingHdr; ULONG Reserved;
} SMEM_PRIVATE_ENTRY;

typedef struct _SMD_ALLOC_ENTRY {
    CHAR Name[20]; ULONG Cid, Flags, RefCount;
} SMD_ALLOC_ENTRY;

typedef struct _WCN36XX_DXE_DESC {
    ULONG Ctrl, FrLen, SrcAddrL, DstAddrL, PhyNextL, SrcAddrH, DstAddrH, PhyNextH;
} WCN36XX_DXE_DESC;

typedef struct _HAL_MSG_HDR {
    USHORT MsgType, MsgVersion;
    ULONG  Len;
} HAL_MSG_HDR;

typedef struct _HAL_CFG_TLV {
    USHORT Id, Len, PadBytes, Reserve;
    ULONG  Value;
} HAL_CFG_TLV;

typedef struct _HAL_START_REQ {
    HAL_MSG_HDR Hdr;
    ULONG       DriverType, CfgLen;
} HAL_START_REQ;

typedef struct _HAL_START_RSP {
    HAL_MSG_HDR Hdr;
    USHORT Status;
    UCHAR  Stations, Bssids, Revision, Version, Minor, Major;
    CHAR   CrmVersion[64], WlanVersion[64];
} HAL_START_RSP;

typedef struct _HAL_DOWNLOAD_NV_REQ {
    HAL_MSG_HDR Hdr;
    USHORT FragNumber, LastFragment;
    ULONG  NvImgBufferSize;
} HAL_DOWNLOAD_NV_REQ;

typedef struct _HAL_ADD_STA_SELF_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR SelfAddr[6];
    ULONG Status;
} HAL_ADD_STA_SELF_REQ;

typedef struct _HAL_ADD_STA_SELF_RSP {
    HAL_MSG_HDR Hdr;
    ULONG Status;
    UCHAR SelfStaIndex, DpuIndex, DpuSignature;
} HAL_ADD_STA_SELF_RSP;

typedef struct _HAL_DEL_STA_SELF_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR SelfAddr[6];
} HAL_DEL_STA_SELF_REQ;

typedef struct _HAL_STOP_REQ {
    HAL_MSG_HDR Hdr;
    ULONG Reason;
} HAL_STOP_REQ;

typedef struct _HAL_FEAT_CAPS_MSG {
    HAL_MSG_HDR Hdr;
    ULONG FeatCaps[4];
} HAL_FEAT_CAPS_MSG;

typedef struct _HAL_CHANNEL_PARAM {
    ULONG Mhz;
    ULONG BandCenterFreq1;
    ULONG BandCenterFreq2;
    ULONG ChannelInfo;
    ULONG RegInfo1;
    ULONG RegInfo2;
} HAL_CHANNEL_PARAM;

typedef struct _HAL_UPDATE_CHANNEL_LIST_REQ {
    HAL_MSG_HDR       Hdr;
    UCHAR             NumChannel;
    HAL_CHANNEL_PARAM Channels[80];
} HAL_UPDATE_CHANNEL_LIST_REQ;

typedef struct _HAL_INIT_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    ULONG Mode;
    UCHAR Bssid[6], Notify, FrameType, FrameLen, MacMgmtHdr[24], BssIndex[2], ActiveBssCount;
} HAL_INIT_SCAN_REQ;

typedef struct _HAL_START_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR ScanChannel;
} HAL_START_SCAN_REQ;

typedef struct _HAL_END_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR ScanChannel;
} HAL_END_SCAN_REQ;

typedef struct _HAL_FINISH_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    ULONG Mode;
    UCHAR OperChannel;
    ULONG CbState;
    UCHAR Bssid[6], Notify, FrameType, FrameLen, MacMgmtHdr[24], BssIndex[2], ActiveBssCount;
} HAL_FINISH_SCAN_REQ;

typedef struct _HAL_SWITCH_CHANNEL_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR ChannelNumber;
    UCHAR LocalPowerConstraint;
    ULONG SecondaryChannelOffset;
    UCHAR TxMgmtPower;
    UCHAR MaxTxPower;
    UCHAR SelfStaMac[6];
    UCHAR Bssid[6];
} HAL_SWITCH_CHANNEL_REQ;

typedef struct _HAL_SET_LINK_ST_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR Bssid[6];
    ULONG State;
    UCHAR SelfMac[6];
} HAL_SET_LINK_ST_REQ;

typedef struct _HAL_JOIN_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR Bssid[6];
    UCHAR Channel;
    UCHAR SelfStaMac[6];
    UCHAR LocalPowerConstraint;
    ULONG SecondaryChannelOffset;
    ULONG LinkState;
    CHAR  MaxTxPower;
} HAL_JOIN_REQ;

typedef struct _HAL_DELETE_BSS_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR BssIndex;
} HAL_DELETE_BSS_REQ;

typedef struct _HAL_DELETE_STA_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR StaIndex;
} HAL_DELETE_STA_REQ;

typedef struct _HAL_MAC_SSID {
    UCHAR Length;
    UCHAR Ssid[32];
} HAL_MAC_SSID;

typedef struct _HAL_RATE_SET {
    UCHAR NumRates;
    UCHAR Rate[12];
} HAL_RATE_SET;

typedef struct _HAL_EDCA_PARAM {
    UCHAR Aci, Cw;
    USHORT TxopLimit;
} HAL_EDCA_PARAM;

typedef struct _HAL_KEYS {
    UCHAR  Id;
    UCHAR  Unicast;
    ULONG  Direction;
    UCHAR  Rsc[16];
    UCHAR  PaeRole;
    USHORT Length;
    UCHAR  Key[32];
} HAL_KEYS;

typedef struct _HAL_SET_STA_KEY_PARAMS {
    USHORT   StaIndex;
    ULONG    EncType;
    ULONG    WepType;
    UCHAR    DefWepIdx;
    HAL_KEYS Key[4];
    UCHAR    SingleTidRc;
} HAL_SET_STA_KEY_PARAMS;

typedef struct _HAL_SET_STA_KEY_REQ {
    HAL_MSG_HDR            Hdr;
    HAL_SET_STA_KEY_PARAMS Params;
} HAL_SET_STA_KEY_REQ;

typedef struct _HAL_SET_BSS_KEY_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR       BssIdx;
    ULONG       EncType;
    UCHAR       NumKeys;
    HAL_KEYS    Keys[4];
    UCHAR       SingleTidRc;
} HAL_SET_BSS_KEY_REQ;

typedef struct _HAL_SUPPORTED_RATES_V1 {
    ULONG  OpRateMode;          // 0=11B, 1=11A, 2=11G, 3=11N
    USHORT DsssRates[4];
    USHORT OfdmRates[8];
    USHORT LegacyRates[3];
    USHORT Reserved;
    ULONG  EnhancedRateBitmap;
    UCHAR  SupportedMcsSet[16];
    USHORT RxHighestDataRate;
    USHORT VhtRxMcsMap;
    USHORT VhtRxHighestDataRate;
    USHORT VhtTxMcsMap;
    USHORT VhtTxHighestDataRate;
} HAL_SUPPORTED_RATES_V1;

typedef struct _HAL_CONFIG_STA_PARAMS_V1 {
    UCHAR  Bssid[6];
    USHORT Aid;
    UCHAR  Type;
    UCHAR  ShortPreambleSupported;
    UCHAR  Mac[6];
    USHORT ListenInterval;
    UCHAR  WmmEnabled;
    UCHAR  HtCapable;
    UCHAR  TxChannelWidthSet;
    UCHAR  RifsMode;
    UCHAR  LsigTxopProtection;
    UCHAR  MaxAmpduSize;
    UCHAR  MaxAmpduDensity;
    UCHAR  MaxAmsduSize;
    UCHAR  Sgi40Mhz;
    UCHAR  Sgi20Mhz;
    UCHAR  Rmf;
    ULONG  EncryptType;
    UCHAR  Action;
    UCHAR  Uapsd;
    UCHAR  MaxSpLen;
    UCHAR  GreenFieldCapable;
    ULONG  MimoPs;
    UCHAR  DelayedBaSupport;
    UCHAR  MaxAmpduDuration;
    UCHAR  DsssCckMode40Mhz;
    UCHAR  StaIndex;
    UCHAR  BssidIndex;
    UCHAR  P2p;
    UCHAR  LdpcVhtFlags;
    HAL_SUPPORTED_RATES_V1 SupportedRates;
    UCHAR  VhtCapable;
    UCHAR  VhtTxChannelWidthSet;
} HAL_CONFIG_STA_PARAMS_V1;

typedef struct _HAL_CONFIG_STA_REQ_V1 {
    HAL_MSG_HDR              Hdr;
    HAL_CONFIG_STA_PARAMS_V1 StaParams;
} HAL_CONFIG_STA_REQ_V1;

typedef struct _HAL_CONFIG_STA_RSP {
    HAL_MSG_HDR Hdr;
    ULONG Status;
    UCHAR StaIndex, BssidIndex, DpuIndex, BcastDpuIndex, BcastMgmtDpuIdx;
    UCHAR UcUcastSig, UcBcastSig, UcMgmtSig, P2p;
} HAL_CONFIG_STA_RSP;

typedef struct _HAL_CONFIG_BSS_PARAMS_V1 {
    UCHAR  Bssid[6];
    UCHAR  SelfMacAddr[6];
    ULONG  BssType;
    UCHAR  OperMode;
    ULONG  NwType;
    UCHAR  ShortSlotTimeSupported;
    UCHAR  LlaCoexist, LlbCoexist, LlgCoexist, Ht20Coexist, LlnNonGfCoexist;
    UCHAR  LsigTxOpProtectionFullSupport, RifsMode;
    USHORT BeaconInterval;
    UCHAR  DtimPeriod, TxChannelWidthSet, OperChannel, ExtChannel, Reserved;
    HAL_MAC_SSID Ssid;
    UCHAR  Action;
    HAL_RATE_SET RateSet;
    UCHAR  Ht, ObssProtEnabled, Rmf;
    ULONG  HtOperMode;
    UCHAR  DualCtsProtection, MaxProbeRespRetryLimit, HiddenSsid, ProxyProbeResp;
    UCHAR  EdcaParamsValid;
    HAL_EDCA_PARAM Acbe, Acbk, Acvi, Acvo;
    UCHAR  ExtSetStaKeyParamValid;
    HAL_SET_STA_KEY_PARAMS ExtSetStaKeyParam;
    UCHAR  Persona;
    UCHAR  SpectrumMgtEnable;
    CHAR   TxMgmtPower;
    CHAR   MaxTxPower;
    HAL_CONFIG_STA_PARAMS_V1 Sta;
    UCHAR  VhtCapable;
    UCHAR  VhtTxChannelWidthSet;
} HAL_CONFIG_BSS_PARAMS_V1;

typedef struct _HAL_CONFIG_BSS_REQ_V1 {
    HAL_MSG_HDR              Hdr;
    HAL_CONFIG_BSS_PARAMS_V1 BssParams;
} HAL_CONFIG_BSS_REQ_V1;

typedef struct _HAL_CONFIG_BSS_RSP {
    HAL_MSG_HDR Hdr;
    ULONG Status;
    UCHAR BssIndex, DpuDescIndex, UcastDpuSignature;
    UCHAR BcastDpuDescIdx, BcastDpuSignature, MgmtDpuDescIdx, MgmtDpuSignature;
    UCHAR BssStaIndex, BssSelfStaIndex, BssBcastStaIdx;
    UCHAR Mac[6];
    CHAR  TxMgmtPower;
} HAL_CONFIG_BSS_RSP;
#pragma pack(pop)

typedef struct _SMD_CHANNEL {
    BOOLEAN         Valid;
    BOOLEAN         WordAligned;
    ULONG           Cid;
    volatile UCHAR *TxInfo;
    volatile UCHAR *RxInfo;
    volatile UCHAR *TxFifo;
    volatile UCHAR *RxFifo;
    ULONG           FifoHalf;
} SMD_CHANNEL;

typedef struct _DXE_RING {
    WCN36XX_DXE_DESC *Descs;
    ULONG             DescsPhys;
    PUCHAR            Bufs;
    ULONG             BufsPhys;
    PUCHAR            BdBufs;      // TX only
    ULONG             BdBufsPhys;  // TX only
    ULONG             Count;
    ULONG             Head;
} DXE_RING;

typedef struct _SANTONI_WIFI_ADAPTER {
    NDIS_HANDLE    MiniportHandle;
    NDIS_HANDLE    NblPool;

    PUCHAR         SmemBase;
    PUCHAR         ApcsIpcBase;
    PUCHAR         DxeBase;
    PUCHAR         CcuBase;
    SMD_CHANNEL    WlanCtrl;

    DXE_RING       TxLow;
    DXE_RING       TxHigh;
    DXE_RING       RxLow;
    DXE_RING       RxHigh;
    KSPIN_LOCK     TxLock;

    PUCHAR         HalBuf;
    FAST_MUTEX     OpMutex;

    // Self & BSS/STA hardware indices
    UCHAR          SelfMac[6];
    UCHAR          SelfStaIndex;
    UCHAR          SelfDpuDescIdx;
    UCHAR          SelfDpuSign;

    UCHAR          BssIndex;
    UCHAR          BssStaIndex;
    UCHAR          BssDpuDescIdx;
    UCHAR          BssUcastSign;
    UCHAR          StaIndex;
    UCHAR          StaDpuDescIdx;
    UCHAR          StaUcastSign;

    ULONG          EncryptType;
    BOOLEAN        DataEncrypted;
    USHORT         TxSeqNum;
    ULONG          TxWq;

    // Auth / Assoc wait events
    KEVENT         AuthEvent;
    USHORT         AuthStatus;
    BOOLEAN        WaitingAuth;

    KEVENT         AssocEvent;
    USHORT         AssocStatus;
    USHORT         AssocAid;
    BOOLEAN        WaitingAssoc;

    // Active scan collection
    BOOLEAN                   Scanning;
    UCHAR                     ScanChannel;
    SANTONI_WIFI_SCAN_RESULT *ScanTarget;

    // EAPOL RX queue (protected by EapolLock)
    KSPIN_LOCK                EapolLock;
    SANTONI_WIFI_EAPOL_FRAME  EapolQ[EAPOL_QUEUE_SIZE];
    ULONG                     EapolHead;
    ULONG                     EapolTail;

    // NDIS state
    ULONG          PacketFilter;
    BOOLEAN        Paused;
    volatile LONG  OutstandingRxNbls;

    // Background polling thread
    BOOLEAN        StopThread;
    PETHREAD       PollThreadObj;
    ULONGLONG      LastKeepAliveTime;
    ULONGLONG      LastApRxTime;
    ULONGLONG      LastDxeKickTime;

    SANTONI_WIFI_STATUS Status;
} SANTONI_WIFI_ADAPTER, *PSANTONI_WIFI_ADAPTER;

static NDIS_HANDLE           gMiniportDriverHandle = NULL;
static NDIS_HANDLE           gControlDeviceHandle  = NULL;
static PDEVICE_OBJECT        gControlDeviceObject  = NULL;
static PSANTONI_WIFI_ADAPTER gAdapter              = NULL;

static const struct { USHORT Id; ULONG Val; } gWcn3620CfgVals[] = {
    { 1, 1 }, { 2, 1 }, { 3, 0 }, { 4, 785 }, { 5, 5 }, { 6, 1 }, { 7, 0 }, { 8, 3 },
    { 9, 6000 }, { 10, 64 }, { 11, 2347 }, { 12, 15 }, { 13, 15 }, { 14, 8000 },
    { 15, 5 }, { 16, 10 }, { 17, 15 }, { 18, 0 }, { 19, 4 }, { 20, 0 }, { 21, 0 },
    { 22, 5 }, { 23, 1 }, { 24, 5 }, { 26, 5 }, { 27, 40 }, { 28, 200 }, { 29, 0 },
    { 30, 1 }, { 31, 20 }, { 32, 10 }, { 33, 30000 }, { 34, 0 }, { 40, 128 },
    { 41, 2560 }, { 57, 0 }, { 64, 1 }, { 75, 1 },
    // Balanced BT + WLAN Smart Coexistence (prevents BT keyboard/mouse + Wi-Fi download starvation)
    { 76, 0 },      // BTC_EXECUTION_MODE = 0 (Smart Coex)
    { 86, 30000 },  // BTC_STATIC_LEN_CONN_BT
    { 87, 30000 },  // BTC_STATIC_LEN_LE_BT
    { 90, 60000 },  // BTC_STATIC_LEN_CONN_WLAN
    { 91, 60000 },  // BTC_STATIC_LEN_LE_WLAN
    { 92, 40000 },  // BTC_DYN_MAX_LEN_BT
    { 93, 60000 },  // BTC_DYN_MAX_LEN_WLAN
    { 98, 10 }, { 99, 0 }, { 100, 0 }, { 210, 133 }, { 215, 1000 },
    { 226, 0 }      // ENABLE_POWERSAVE_OFFLOAD = 0 (stay awake, no BMPS stalls!)
};

static const NDIS_OID gSupportedOids[] = {
    OID_GEN_SUPPORTED_LIST,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,
    OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_RECEIVE_BLOCK_SIZE,
    OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,
    OID_GEN_VENDOR_DRIVER_VERSION,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_GEN_MAXIMUM_SEND_PACKETS,
    OID_GEN_XMIT_OK,
    OID_GEN_RCV_OK,
    OID_GEN_XMIT_ERROR,
    OID_GEN_RCV_ERROR,
    OID_GEN_RCV_NO_BUFFER,
    OID_GEN_STATISTICS,
    OID_GEN_LINK_STATE,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,
    OID_802_3_RCV_ERROR_ALIGNMENT,
    OID_802_3_XMIT_ONE_COLLISION,
    OID_802_3_XMIT_MORE_COLLISIONS
};

// ============================================================================
// Low-level MMIO, SMD & HAL Helpers
// ============================================================================

static VOID WriteRegDword(PCWSTR Name, ULONG Val)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"SantoniWifi", Name, REG_DWORD, &Val, sizeof(Val));
}

static __inline ULONG Rd32(volatile VOID *Base, ULONG Off)
{
    return READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)Base + Off));
}

static __inline VOID Wr32(volatile VOID *Base, ULONG Off, ULONG Val)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)Base + Off), Val);
}

static __inline ULONG Bswap32(ULONG x)
{
    return ((x & 0x000000FFUL) << 24) |
           ((x & 0x0000FF00UL) << 8)  |
           ((x & 0x00FF0000UL) >> 8)  |
           ((x & 0xFF000000UL) >> 24);
}

static VOID SleepMs(ULONG Ms)
{
    LARGE_INTEGER Intv;
    Intv.QuadPart = -(LONGLONG)Ms * 10000LL;
    KeDelayExecutionThread(KernelMode, FALSE, &Intv);
}

static __inline VOID RingWcnssDoorbell(PSANTONI_WIFI_ADAPTER A)
{
    if (A->ApcsIpcBase) {
        KeMemoryBarrier();
        Wr32(A->ApcsIpcBase, APCS_IPC_OFFSET, APCS_IPC_WCNSS_SMD_BIT);
    }
}

static __inline ULONG SmdGetState(const SMD_CHANNEL *Ch, volatile UCHAR *Info) { (void)Ch; return Rd32(Info, 0); }
static __inline VOID  SmdSetState(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG v) { (void)Ch; Wr32(Info, 0, v); }
static __inline ULONG SmdGetTail(const SMD_CHANNEL *Ch, volatile UCHAR *Info) { return Rd32(Info, Ch->WordAligned ? SMD_W_TAIL : SMD_B_TAIL); }
static __inline VOID  SmdSetTail(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG v) { Wr32(Info, Ch->WordAligned ? SMD_W_TAIL : SMD_B_TAIL, v); }
static __inline ULONG SmdGetHead(const SMD_CHANNEL *Ch, volatile UCHAR *Info) { return Rd32(Info, Ch->WordAligned ? SMD_W_HEAD : SMD_B_HEAD); }
static __inline VOID  SmdSetHead(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG v) { Wr32(Info, Ch->WordAligned ? SMD_W_HEAD : SMD_B_HEAD, v); }

static __inline ULONG SmdGetFlag(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG WOff, ULONG BOff)
{
    return Ch->WordAligned ? Rd32(Info, WOff) : (ULONG)READ_REGISTER_UCHAR((volatile UCHAR *)(Info + BOff));
}

static __inline VOID SmdSetFlag(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG WOff, ULONG BOff, ULONG v)
{
    if (Ch->WordAligned) Wr32(Info, WOff, v);
    else WRITE_REGISTER_UCHAR((volatile UCHAR *)(Info + BOff), (UCHAR)v);
}

static PUCHAR SmemFindPrivateItem(PUCHAR PartBase, ULONG PartSize, USHORT ItemId, PULONG OutSize)
{
    volatile SMEM_PARTITION_HEADER *Hdr = (volatile SMEM_PARTITION_HEADER *)PartBase;
    if (Hdr->Magic != 0x54525024UL) return NULL;
    ULONG FreeU = (Hdr->OffsetFreeUncached <= PartSize) ? Hdr->OffsetFreeUncached : PartSize;
    ULONG Off = sizeof(SMEM_PARTITION_HEADER);
    while (Off + sizeof(SMEM_PRIVATE_ENTRY) <= FreeU) {
        volatile SMEM_PRIVATE_ENTRY *Ent = (volatile SMEM_PRIVATE_ENTRY *)(PartBase + Off);
        if (Ent->Canary != 0xA5A5U) break;
        ULONG DataOff = Off + sizeof(SMEM_PRIVATE_ENTRY) + (ULONG)Ent->PaddingHdr;
        ULONG NextOff = DataOff + Ent->Size;
        if (NextOff <= Off || NextOff > PartSize) break;
        if (Ent->Item == ItemId) {
            if (OutSize) *OutSize = (Ent->Size >= Ent->PaddingData) ? (Ent->Size - Ent->PaddingData) : Ent->Size;
            return PartBase + DataOff;
        }
        Off = NextOff;
    }
    return NULL;
}

static BOOLEAN SmdLocateChannel(PSANTONI_WIFI_ADAPTER A, PCSTR TargetName, SMD_CHANNEL *OutCh)
{
    RtlZeroMemory(OutCh, sizeof(*OutCh));
    if (!A->SmemBase) return FALSE;
    volatile SMEM_PTABLE *Pt = (volatile SMEM_PTABLE *)(A->SmemBase + SMEM_PHYS_SIZE - 0x1000UL);
    if (Pt->Magic != 0x434F5424UL) return FALSE;
    ULONG Num = (Pt->NumEntries > 16UL) ? 16UL : Pt->NumEntries;

    static const USHORT AllocIds[2] = { 13, 266 };
    static const USHORT InfoIds[2]  = { 14, 267 };
    static const USHORT FifoIds[2]  = { 338, 268 };

    for (ULONG p = 0; p < Num; p++) {
        ULONG POff = Pt->Entries[p].Offset, PSize = Pt->Entries[p].Size;
        if (POff == 0 || PSize < sizeof(SMEM_PARTITION_HEADER) || (POff + PSize) > SMEM_PHYS_SIZE) continue;
        if (Pt->Entries[p].Host0 != 0 && Pt->Entries[p].Host1 != 0) continue;
        PUCHAR PartBase = A->SmemBase + POff;
        for (ULONG t = 0; t < 2; t++) {
            ULONG TblSize = 0;
            PUCHAR TblPtr = SmemFindPrivateItem(PartBase, PSize, AllocIds[t], &TblSize);
            if (!TblPtr || TblSize < sizeof(SMD_ALLOC_ENTRY)) continue;
            ULONG Cnt = TblSize / sizeof(SMD_ALLOC_ENTRY);
            if (Cnt > 64) Cnt = 64;
            for (ULONG i = 0; i < Cnt; i++) {
                volatile SMD_ALLOC_ENTRY *Ent = (volatile SMD_ALLOC_ENTRY *)(TblPtr + i * sizeof(SMD_ALLOC_ENTRY));
                if (Ent->RefCount == 0) continue;
                CHAR Name[21];
                for (ULONG k = 0; k < 20; k++) Name[k] = Ent->Name[k];
                Name[20] = '\0';
                if (strcmp(Name, TargetName) == 0) {
                    ULONG Cid = Ent->Cid, InfoSz = 0, FifoSz = 0;
                    PUCHAR InfoPtr = SmemFindPrivateItem(PartBase, PSize, (USHORT)(InfoIds[t] + Cid), &InfoSz);
                    PUCHAR FifoPtr = SmemFindPrivateItem(PartBase, PSize, (USHORT)(FifoIds[t] + Cid), &FifoSz);
                    if (InfoPtr && FifoPtr && (InfoSz == 40 || InfoSz == 88) && FifoSz >= 512) {
                        BOOLEAN Word = (InfoSz == 88);
                        ULONG Half = Word ? SMD_W_HALF_SIZE : SMD_B_HALF_SIZE;
                        BOOLEAN Swap = (Rd32(InfoPtr, 0) != 0 && Rd32(InfoPtr + Half, 0) == 0);
                        OutCh->Valid       = TRUE;
                        OutCh->WordAligned = Word;
                        OutCh->Cid         = Cid;
                        OutCh->FifoHalf    = FifoSz / 2UL;
                        OutCh->TxInfo      = Swap ? (InfoPtr + Half) : InfoPtr;
                        OutCh->RxInfo      = Swap ? InfoPtr : (InfoPtr + Half);
                        OutCh->TxFifo      = Swap ? (FifoPtr + OutCh->FifoHalf) : FifoPtr;
                        OutCh->RxFifo      = Swap ? FifoPtr : (FifoPtr + OutCh->FifoHalf);
                        return TRUE;
                    }
                }
            }
        }
    }
    return FALSE;
}

static VOID SmdOpenChannel(PSANTONI_WIFI_ADAPTER A, SMD_CHANNEL *Ch)
{
    if (!Ch->Valid || SmdGetState(Ch, Ch->TxInfo) == SMD_STATE_OPENED) return;
    SmdSetHead(Ch, Ch->TxInfo, 0);
    SmdSetTail(Ch, Ch->TxInfo, 0);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FDSR, SMD_B_FDSR, 1);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FCTS, SMD_B_FCTS, 1);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FCD,  SMD_B_FCD,  1);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FRI,  SMD_B_FRI,  0);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FBLOCKREADINTR, SMD_B_FBLOCKREADINTR, 0);
    SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENING);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
    RingWcnssDoorbell(A);
    for (ULONG i = 0; i < 200; i++) {
        ULONG st = SmdGetState(Ch, Ch->RxInfo);
        if (st == SMD_STATE_OPENING || st == SMD_STATE_OPENED) break;
        SleepMs(1);
    }
    SmdSetTail(Ch, Ch->RxInfo, SmdGetHead(Ch, Ch->RxInfo));
    SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENED);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
    RingWcnssDoorbell(A);
    for (ULONG i = 0; i < 200; i++) {
        if (SmdGetState(Ch, Ch->RxInfo) == SMD_STATE_OPENED) break;
        SleepMs(1);
    }
}

static BOOLEAN SmdWritePacket(PSANTONI_WIFI_ADAPTER A, SMD_CHANNEL *Ch, const UCHAR *Data, ULONG Len)
{
    if (!Ch->Valid || Len == 0 || Len > WCN36XX_HAL_BUF_SIZE) return FALSE;
    ULONG Mask  = Ch->FifoHalf - 1UL;
    ULONG Need  = SMD_PKT_HDR_SIZE + Len;
    ULONG Head  = SmdGetHead(Ch, Ch->TxInfo);
    ULONG Tail  = SmdGetTail(Ch, Ch->TxInfo);
    ULONG Avail = (Head == Tail) ? (Ch->FifoHalf - 4UL) : ((Tail - Head - 4UL) & Mask);
    if (Avail < Need) return FALSE;

    UCHAR Hdr[SMD_PKT_HDR_SIZE];
    RtlZeroMemory(Hdr, sizeof(Hdr));
    Hdr[0] = (UCHAR)(Len & 0xFF);
    Hdr[1] = (UCHAR)((Len >> 8) & 0xFF);
    Hdr[2] = (UCHAR)((Len >> 16) & 0xFF);
    Hdr[3] = (UCHAR)((Len >> 24) & 0xFF);

    ULONG Pos = Head;
    for (ULONG i = 0; i < SMD_PKT_HDR_SIZE; i++) {
        WRITE_REGISTER_UCHAR((volatile UCHAR *)(Ch->TxFifo + Pos), Hdr[i]);
        Pos = (Pos + 1UL) & Mask;
    }
    for (ULONG i = 0; i < Len; i++) {
        WRITE_REGISTER_UCHAR((volatile UCHAR *)(Ch->TxFifo + Pos), Data[i]);
        Pos = (Pos + 1UL) & Mask;
    }
    KeMemoryBarrier();
    SmdSetHead(Ch, Ch->TxInfo, Pos);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FHEAD, SMD_B_FHEAD, 1);
    RingWcnssDoorbell(A);
    return TRUE;
}

static BOOLEAN SmdReadPacket(PSANTONI_WIFI_ADAPTER A, SMD_CHANNEL *Ch, UCHAR *OutBuf, ULONG MaxLen, PULONG OutLen)
{
    if (!Ch->Valid) return FALSE;
    if (SmdGetFlag(Ch, Ch->RxInfo, SMD_W_FSTATE, SMD_B_FSTATE) != 0) {
        SmdSetFlag(Ch, Ch->RxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 0);
    }
    ULONG Mask = Ch->FifoHalf - 1UL;
    ULONG Head = SmdGetHead(Ch, Ch->RxInfo);
    ULONG Tail = SmdGetTail(Ch, Ch->RxInfo);
    ULONG Have = (Head - Tail) & Mask;
    if (Have < SMD_PKT_HDR_SIZE) return FALSE;

    KeMemoryBarrier();
    UCHAR Hdr[SMD_PKT_HDR_SIZE];
    ULONG Pos = Tail;
    for (ULONG i = 0; i < SMD_PKT_HDR_SIZE; i++) {
        Hdr[i] = READ_REGISTER_UCHAR((volatile UCHAR *)(Ch->RxFifo + Pos));
        Pos = (Pos + 1UL) & Mask;
    }
    ULONG PktLen = (ULONG)Hdr[0] | ((ULONG)Hdr[1] << 8) | ((ULONG)Hdr[2] << 16) | ((ULONG)Hdr[3] << 24);
    if (PktLen == 0 || PktLen > Ch->FifoHalf - SMD_PKT_HDR_SIZE) {
        SmdSetTail(Ch, Ch->RxInfo, Head);
        SmdSetFlag(Ch, Ch->RxInfo, SMD_W_FTAIL, SMD_B_FTAIL, 1);
        RingWcnssDoorbell(A);
        return FALSE;
    }
    if (Have < SMD_PKT_HDR_SIZE + PktLen) return FALSE;

    ULONG CopyLen = (PktLen <= MaxLen) ? PktLen : MaxLen;
    for (ULONG i = 0; i < PktLen; i++) {
        UCHAR b = READ_REGISTER_UCHAR((volatile UCHAR *)(Ch->RxFifo + Pos));
        if (i < CopyLen) OutBuf[i] = b;
        Pos = (Pos + 1UL) & Mask;
    }
    KeMemoryBarrier();
    SmdSetTail(Ch, Ch->RxInfo, Pos);
    SmdSetFlag(Ch, Ch->RxInfo, SMD_W_FTAIL, SMD_B_FTAIL, 1);
    RingWcnssDoorbell(A);
    *OutLen = CopyLen;
    return TRUE;
}

static BOOLEAN HalSendAndWait(PSANTONI_WIFI_ADAPTER A, ULONG SendLen, PULONG OutRspLen)
{
    USHORT ReqType = ((HAL_MSG_HDR *)A->HalBuf)->MsgType;
    USHORT ExpRsp  = ReqType + 1;
    ULONG  Dummy   = 0;
    UCHAR  Trash[256];
    while (SmdReadPacket(A, &A->WlanCtrl, Trash, sizeof(Trash), &Dummy)) {}

    BOOLEAN Sent = FALSE;
    for (ULONG r = 0; r < 200; r++) {
        if (SmdWritePacket(A, &A->WlanCtrl, A->HalBuf, SendLen)) { Sent = TRUE; break; }
        SleepMs(2);
    }
    if (!Sent) return FALSE;

    for (ULONG w = 0; w < 1000; w++) {
        ULONG RspLen = 0;
        if (SmdReadPacket(A, &A->WlanCtrl, A->HalBuf, WCN36XX_HAL_BUF_SIZE, &RspLen)) {
            if (RspLen >= sizeof(HAL_MSG_HDR)) {
                USHORT RspType = ((HAL_MSG_HDR *)A->HalBuf)->MsgType;
                if (RspType == ExpRsp) {
                    if (OutRspLen) *OutRspLen = RspLen;
                    return TRUE;
                }
            }
        }
        SleepMs(2);
    }
    return FALSE;
}

// ============================================================================
// WCN3620 HAL Operations (NV, Start, AddStaSelf, Join, ConfigBSS/STA, Keys)
// ============================================================================

static BOOLEAN WcnHalLoadNv(PSANTONI_WIFI_ADAPTER A)
{
    UNICODE_STRING Path;
    OBJECT_ATTRIBUTES ObjAttr;
    IO_STATUS_BLOCK IoStatus;
    HANDLE FileHandle = NULL;
    FILE_STANDARD_INFORMATION FileInfo;

    RtlInitUnicodeString(&Path, L"\\SystemRoot\\System32\\drivers\\WCNSS_qcom_wlan_nv.bin");
    InitializeObjectAttributes(&ObjAttr, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    NTSTATUS St = ZwCreateFile(
        &FileHandle, GENERIC_READ | SYNCHRONIZE, &ObjAttr, &IoStatus, NULL,
        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0
    );
    if (!NT_SUCCESS(St)) { A->Status.LastError = 101; return FALSE; }

    St = ZwQueryInformationFile(FileHandle, &IoStatus, &FileInfo, sizeof(FileInfo), FileStandardInformation);
    ULONG FileSize = (NT_SUCCESS(St) && FileInfo.EndOfFile.QuadPart > 4 && FileInfo.EndOfFile.QuadPart <= 131072)
                       ? FileInfo.EndOfFile.LowPart : 0;
    if (FileSize == 0) { ZwClose(FileHandle); A->Status.LastError = 102; return FALSE; }

    PUCHAR NvBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, FileSize, SANTONI_WIFI_TAG);
    if (!NvBuf) { ZwClose(FileHandle); A->Status.LastError = 103; return FALSE; }

    St = ZwReadFile(FileHandle, NULL, NULL, NULL, &IoStatus, NvBuf, FileSize, NULL, NULL);
    ZwClose(FileHandle);
    if (!NT_SUCCESS(St) || IoStatus.Information < 8) {
        ExFreePoolWithTag(NvBuf, SANTONI_WIFI_TAG); A->Status.LastError = 104; return FALSE;
    }

    PUCHAR Data = NvBuf + 4;
    ULONG  Left = (ULONG)IoStatus.Information - 4;
    USHORT FragNum = 0;
    BOOLEAN Ok = TRUE;

    while (Left > 0) {
        ULONG Frag = (Left > WCN36XX_NV_FRAGMENT_SIZE) ? WCN36XX_NV_FRAGMENT_SIZE : Left;
        HAL_DOWNLOAD_NV_REQ *Req = (HAL_DOWNLOAD_NV_REQ *)A->HalBuf;
        RtlZeroMemory(Req, sizeof(*Req));
        Req->Hdr.MsgType     = WCN36XX_HAL_DOWNLOAD_NV_REQ;
        Req->Hdr.Len         = (ULONG)sizeof(*Req) + Frag;
        Req->FragNumber      = FragNum;
        Req->LastFragment    = (Left <= WCN36XX_NV_FRAGMENT_SIZE) ? 1 : 0;
        Req->NvImgBufferSize = Frag;
        RtlCopyMemory(A->HalBuf + sizeof(*Req), Data, Frag);

        ULONG RspLen = 0;
        if (!HalSendAndWait(A, Req->Hdr.Len, &RspLen) || RspLen < sizeof(HAL_MSG_HDR) + 4 ||
            *(ULONG *)(A->HalBuf + sizeof(HAL_MSG_HDR)) != 0) {
            A->Status.LastError = 105;
            Ok = FALSE;
            break;
        }
        A->Status.NvChunks++;
        Data += Frag; Left -= Frag; FragNum++;
    }
    ExFreePoolWithTag(NvBuf, SANTONI_WIFI_TAG);
    return Ok;
}

static BOOLEAN WcnHalStart(PSANTONI_WIFI_ADAPTER A)
{
    HAL_START_REQ *Req = (HAL_START_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_START_REQ;
    Req->DriverType  = 0;

    ULONG Pos = sizeof(*Req);
    for (ULONG i = 0; i < RTL_NUMBER_OF(gWcn3620CfgVals); i++) {
        HAL_CFG_TLV *Tlv = (HAL_CFG_TLV *)(A->HalBuf + Pos);
        Tlv->Id = gWcn3620CfgVals[i].Id; Tlv->Len = sizeof(ULONG);
        Tlv->PadBytes = 0; Tlv->Reserve = 0; Tlv->Value = gWcn3620CfgVals[i].Val;
        Pos += sizeof(*Tlv);
    }
    Req->Hdr.Len = Pos;
    Req->CfgLen  = Pos - sizeof(*Req);

    ULONG RspLen = 0;
    if (!HalSendAndWait(A, Pos, &RspLen) || RspLen < sizeof(HAL_START_RSP)) {
        A->Status.LastError = 201; return FALSE;
    }
    HAL_START_RSP *Rsp = (HAL_START_RSP *)A->HalBuf;
    A->Status.HalStartStatus = Rsp->Status;
    if (Rsp->Status != 0) { A->Status.LastError = 202; return FALSE; }
    A->Status.FwMajor    = Rsp->Major;
    A->Status.FwMinor    = Rsp->Minor;
    A->Status.FwVersion  = Rsp->Version;
    A->Status.FwRevision = Rsp->Revision;
    return TRUE;
}

static BOOLEAN WcnHalFeatureCapsExchange(PSANTONI_WIFI_ADAPTER A)
{
    HAL_FEAT_CAPS_MSG *Req = (HAL_FEAT_CAPS_MSG *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_FEATURE_CAPS_EXCHANGE_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    Req->FeatCaps[0] = (1UL << 1); // STA_POWERSAVE
    ULONG RspLen = 0;
    BOOLEAN Ok = HalSendAndWait(A, sizeof(*Req), &RspLen);
    if (Ok) A->Status.DbgHalMask |= (1UL << 0);
    return Ok;
}

static BOOLEAN WcnHalUpdateChannelList(PSANTONI_WIFI_ADAPTER A)
{
    HAL_UPDATE_CHANNEL_LIST_REQ *Req = (HAL_UPDATE_CHANNEL_LIST_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_UPDATE_CHANNEL_LIST_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    Req->NumChannel  = 13;
    for (ULONG i = 0; i < 13; i++) {
        ULONG Mhz = 2412UL + i * 5UL;
        Req->Channels[i].Mhz             = Mhz;
        Req->Channels[i].BandCenterFreq1 = Mhz;
        Req->Channels[i].BandCenterFreq2 = 0;
        Req->Channels[i].ChannelInfo     = 1UL; // PHY_11BG, ACTIVE (no PASSIVE bit!)
        Req->Channels[i].RegInfo1        = (6UL) | (20UL << 8) | (20UL << 16); // min=6, max=20, reg=20 dBm
        Req->Channels[i].RegInfo2        = 6UL; // ant_gain=6
    }
    ULONG RspLen = 0;
    BOOLEAN Ok = (HalSendAndWait(A, sizeof(*Req), &RspLen) && RspLen >= sizeof(HAL_MSG_HDR) + 4 &&
                  *(ULONG *)(A->HalBuf + sizeof(HAL_MSG_HDR)) == 0);
    if (Ok) A->Status.DbgHalMask |= (1UL << 1);
    return Ok;
}

static VOID WcnHalDelStaSelf(PSANTONI_WIFI_ADAPTER A)
{
    HAL_DEL_STA_SELF_REQ *Req = (HAL_DEL_STA_SELF_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_DEL_STA_SELF_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    RtlCopyMemory(Req->SelfAddr, A->SelfMac, 6);
    ULONG RspLen = 0;
    HalSendAndWait(A, sizeof(*Req), &RspLen);
}

static VOID WcnHalStop(PSANTONI_WIFI_ADAPTER A)
{
    HAL_STOP_REQ *Req = (HAL_STOP_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_STOP_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    Req->Reason      = 2; // HAL_STOP_TYPE_RF_KILL
    ULONG RspLen = 0;
    HalSendAndWait(A, sizeof(*Req), &RspLen);
}

static BOOLEAN WcnHalAddStaSelf(PSANTONI_WIFI_ADAPTER A)
{
    HAL_ADD_STA_SELF_REQ *Req = (HAL_ADD_STA_SELF_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_ADD_STA_SELF_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    RtlCopyMemory(Req->SelfAddr, A->SelfMac, 6);
    ULONG RspLen = 0;
    if (!HalSendAndWait(A, sizeof(*Req), &RspLen)) {
        A->Status.DbgSelfSt = 0xDEADUL;
        return FALSE;
    }
    if (RspLen < sizeof(HAL_ADD_STA_SELF_RSP)) {
        A->Status.DbgSelfSt = (RspLen << 16) | 0xEEEEUL;
        return FALSE;
    }
    HAL_ADD_STA_SELF_RSP *Rsp = (HAL_ADD_STA_SELF_RSP *)A->HalBuf;
    A->Status.DbgSelfSt = (RspLen << 16) | (Rsp->Status & 0xFFFFUL);
    if (Rsp->Status != 0) return FALSE;
    A->SelfStaIndex   = Rsp->SelfStaIndex;
    A->SelfDpuDescIdx = Rsp->DpuIndex;
    A->SelfDpuSign    = Rsp->DpuSignature;
    A->Status.SelfStaIndex   = A->SelfStaIndex;
    A->Status.SelfDpuDescIdx = A->SelfDpuDescIdx;
    A->Status.DbgHalMask    |= (1UL << 2);
    return TRUE;
}

static BOOLEAN WcnHalSwitchChannel(PSANTONI_WIFI_ADAPTER A, UCHAR Ch, const UCHAR *Bssid)
{
    UNREFERENCED_PARAMETER(Bssid);
    HAL_SWITCH_CHANNEL_REQ *Req = (HAL_SWITCH_CHANNEL_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType   = WCN36XX_HAL_CH_SWITCH_REQ;
    Req->Hdr.Len       = sizeof(*Req);
    Req->ChannelNumber = Ch;
    Req->TxMgmtPower   = 0xBF; // Firmware calibrated default (matches Linux smd.c)
    Req->MaxTxPower    = 0xBF;
    RtlCopyMemory(Req->SelfStaMac, A->SelfMac, 6);
    ULONG RspLen = 0;
    return HalSendAndWait(A, sizeof(*Req), &RspLen);
}

static BOOLEAN WcnHalSetLinkSt(PSANTONI_WIFI_ADAPTER A, const UCHAR *Bssid, ULONG State)
{
    HAL_SET_LINK_ST_REQ *Req = (HAL_SET_LINK_ST_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_SET_LINK_ST_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    if (Bssid) RtlCopyMemory(Req->Bssid, Bssid, 6);
    Req->State       = State;
    RtlCopyMemory(Req->SelfMac, A->SelfMac, 6);
    ULONG RspLen = 0;
    return HalSendAndWait(A, sizeof(*Req), &RspLen);
}

static BOOLEAN WcnHalJoin(PSANTONI_WIFI_ADAPTER A, const UCHAR *Bssid, UCHAR Ch)
{
    HAL_JOIN_REQ *Req = (HAL_JOIN_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_JOIN_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    RtlCopyMemory(Req->Bssid, Bssid, 6);
    Req->Channel     = Ch;
    RtlCopyMemory(Req->SelfStaMac, A->SelfMac, 6);
    Req->LinkState   = WCN36XX_HAL_LINK_PREASSOC_STATE;
    Req->MaxTxPower  = (CHAR)0xBF;
    ULONG RspLen = 0;
    return HalSendAndWait(A, sizeof(*Req), &RspLen);
}

static VOID FillDefaultStaParamsV1(PSANTONI_WIFI_ADAPTER A, const UCHAR *Bssid, USHORT Aid, HAL_CONFIG_STA_PARAMS_V1 *S)
{
    RtlZeroMemory(S, sizeof(*S));
    RtlCopyMemory(S->Bssid, Bssid, 6);
    RtlCopyMemory(S->Mac, A->SelfMac, 6);
    S->Aid                    = Aid;
    S->Type                   = 0; // Self/STA
    S->ShortPreambleSupported = 1;
    S->ListenInterval         = 10;
    S->WmmEnabled             = 0;
    S->HtCapable              = 0; // 11b/g rock-solid compatibility (54 Mbps!)
    S->EncryptType            = A->EncryptType;
    S->Action                 = 0;
    S->MimoPs                 = 3; // STATIC
    S->StaIndex               = A->SelfStaIndex;
    S->BssidIndex             = A->BssIndex;

    // 11b + 11g default rates (units of 500 kbps)
    S->SupportedRates.OpRateMode    = 2; // 11G
    S->SupportedRates.DsssRates[0]  = 2;
    S->SupportedRates.DsssRates[1]  = 4;
    S->SupportedRates.DsssRates[2]  = 11;
    S->SupportedRates.DsssRates[3]  = 22;
    S->SupportedRates.OfdmRates[0]  = 12;
    S->SupportedRates.OfdmRates[1]  = 18;
    S->SupportedRates.OfdmRates[2]  = 24;
    S->SupportedRates.OfdmRates[3]  = 36;
    S->SupportedRates.OfdmRates[4]  = 48;
    S->SupportedRates.OfdmRates[5]  = 72;
    S->SupportedRates.OfdmRates[6]  = 96;
    S->SupportedRates.OfdmRates[7]  = 108;
}

static BOOLEAN WcnHalConfigBss(PSANTONI_WIFI_ADAPTER A, const UCHAR *Bssid, const UCHAR *Ssid, UCHAR SsidLen, UCHAR Ch, USHORT Aid, BOOLEAN Update)
{
    HAL_CONFIG_BSS_REQ_V1 *Req = (HAL_CONFIG_BSS_REQ_V1 *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_CONFIG_BSS_REQ;
    Req->Hdr.Len     = (ULONG)sizeof(*Req) - WCN36XX_DIFF_BSS_PARAMS_V1_NOVHT;

    HAL_CONFIG_BSS_PARAMS_V1 *B = &Req->BssParams;
    RtlCopyMemory(B->Bssid, Bssid, 6);
    RtlCopyMemory(B->SelfMacAddr, A->SelfMac, 6);
    B->BssType                = 0; // INFRASTRUCTURE
    B->OperMode               = 1; // STA
    B->NwType                 = 2; // 11G
    B->ShortSlotTimeSupported = 1;
    B->BeaconInterval         = 100;
    B->DtimPeriod             = 1;
    B->OperChannel            = Ch;
    B->Ssid.Length            = (SsidLen > 32) ? 32 : SsidLen;
    if (B->Ssid.Length > 0) RtlCopyMemory(B->Ssid.Ssid, Ssid, B->Ssid.Length);
    B->Action                 = Update ? 1 : 0;
    B->Persona                = 0; // STA
    B->MaxTxPower             = 20;

    FillDefaultStaParamsV1(A, Bssid, Aid, &B->Sta);

    ULONG RspLen = 0;
    if (!HalSendAndWait(A, Req->Hdr.Len, &RspLen) || RspLen < sizeof(HAL_CONFIG_BSS_RSP)) return FALSE;
    HAL_CONFIG_BSS_RSP *Rsp = (HAL_CONFIG_BSS_RSP *)A->HalBuf;
    if (Rsp->Status != 0) return FALSE;

    A->BssIndex      = Rsp->BssIndex;
    A->BssStaIndex   = Rsp->BssStaIndex;
    A->BssDpuDescIdx = Rsp->DpuDescIndex;
    A->BssUcastSign  = Rsp->UcastDpuSignature;
    A->Status.BssIndex    = A->BssIndex;
    A->Status.BssStaIndex = A->BssStaIndex;
    return TRUE;
}

static BOOLEAN WcnHalConfigSta(PSANTONI_WIFI_ADAPTER A, const UCHAR *Bssid, USHORT Aid)
{
    HAL_CONFIG_STA_REQ_V1 *Req = (HAL_CONFIG_STA_REQ_V1 *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_CONFIG_STA_REQ;
    Req->Hdr.Len     = (ULONG)sizeof(*Req) - WCN36XX_DIFF_STA_PARAMS_V1_NOVHT;
    FillDefaultStaParamsV1(A, Bssid, Aid, &Req->StaParams);

    ULONG RspLen = 0;
    if (!HalSendAndWait(A, Req->Hdr.Len, &RspLen) || RspLen < sizeof(HAL_CONFIG_STA_RSP)) return FALSE;
    HAL_CONFIG_STA_RSP *Rsp = (HAL_CONFIG_STA_RSP *)A->HalBuf;
    if (Rsp->Status != 0) return FALSE;

    A->StaIndex      = Rsp->StaIndex;
    A->StaDpuDescIdx = Rsp->DpuIndex;
    A->StaUcastSign  = Rsp->UcUcastSig;
    return TRUE;
}

static BOOLEAN WcnHalDeleteSta(PSANTONI_WIFI_ADAPTER A)
{
    if (A->StaIndex == WCN36XX_HAL_STA_INVALID_IDX) return TRUE;
    HAL_DELETE_STA_REQ *Req = (HAL_DELETE_STA_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_DELETE_STA_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    Req->StaIndex    = A->StaIndex;
    ULONG RspLen = 0;
    HalSendAndWait(A, sizeof(*Req), &RspLen);
    A->StaIndex = WCN36XX_HAL_STA_INVALID_IDX;
    return TRUE;
}

static BOOLEAN WcnHalDeleteBss(PSANTONI_WIFI_ADAPTER A)
{
    if (A->BssIndex == WCN36XX_HAL_BSS_INVALID_IDX) return TRUE;
    HAL_DELETE_BSS_REQ *Req = (HAL_DELETE_BSS_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_DELETE_BSS_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    Req->BssIndex    = A->BssIndex;
    ULONG RspLen = 0;
    HalSendAndWait(A, sizeof(*Req), &RspLen);
    A->BssIndex    = WCN36XX_HAL_BSS_INVALID_IDX;
    A->BssStaIndex = WCN36XX_HAL_STA_INVALID_IDX;
    return TRUE;
}

static BOOLEAN WcnHalSetStaKey(PSANTONI_WIFI_ADAPTER A, const UCHAR *Key16)
{
    HAL_SET_STA_KEY_REQ *Req = (HAL_SET_STA_KEY_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType             = WCN36XX_HAL_SET_STAKEY_REQ;
    Req->Hdr.Len                 = sizeof(*Req);
    Req->Params.StaIndex         = A->BssStaIndex;
    Req->Params.EncType          = WCN36XX_HAL_ED_CCMP;
    Req->Params.Key[0].Id        = 0;
    Req->Params.Key[0].Unicast   = 1;
    Req->Params.Key[0].Direction = WCN36XX_HAL_TX_RX;
    Req->Params.Key[0].PaeRole   = 0;
    Req->Params.Key[0].Length    = 16;
    RtlCopyMemory(Req->Params.Key[0].Key, Key16, 16);
    Req->Params.SingleTidRc      = 1;

    ULONG RspLen = 0;
    if (!HalSendAndWait(A, sizeof(*Req), &RspLen) || RspLen < sizeof(HAL_MSG_HDR) + 4) return FALSE;
    return (*(ULONG *)(A->HalBuf + sizeof(HAL_MSG_HDR)) == 0);
}

static BOOLEAN WcnHalSetBssKey(PSANTONI_WIFI_ADAPTER A, UCHAR KeyId, UCHAR GroupCipher, const UCHAR *Key, UCHAR KeyLen)
{
    HAL_SET_BSS_KEY_REQ *Req = (HAL_SET_BSS_KEY_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType        = WCN36XX_HAL_SET_BSSKEY_REQ;
    Req->Hdr.Len            = sizeof(*Req);
    Req->BssIdx             = A->BssIndex;
    Req->EncType            = (GroupCipher == 2) ? WCN36XX_HAL_ED_TKIP : WCN36XX_HAL_ED_CCMP;
    Req->NumKeys            = 1;
    Req->Keys[0].Id         = KeyId;
    Req->Keys[0].Unicast    = 0;
    Req->Keys[0].Direction  = WCN36XX_HAL_RX_ONLY;
    Req->Keys[0].PaeRole    = 0;
    Req->Keys[0].Length     = (KeyLen > 32) ? 32 : KeyLen;
    if (GroupCipher == 2 && Req->Keys[0].Length == 32) {
        // WCN3620 expects TKIP key as: TK(16) + RX_MIC(8) + TX_MIC(8) (swap last two 8B halves)
        RtlCopyMemory(Req->Keys[0].Key, Key, 16);
        RtlCopyMemory(Req->Keys[0].Key + 16, Key + 24, 8);
        RtlCopyMemory(Req->Keys[0].Key + 24, Key + 16, 8);
    } else {
        RtlCopyMemory(Req->Keys[0].Key, Key, Req->Keys[0].Length);
    }
    Req->SingleTidRc        = 1;

    ULONG RspLen = 0;
    if (!HalSendAndWait(A, sizeof(*Req), &RspLen) || RspLen < sizeof(HAL_MSG_HDR) + 4) return FALSE;
    return (*(ULONG *)(A->HalBuf + sizeof(HAL_MSG_HDR)) == 0);
}

// ============================================================================
// Pronto v3 DXE DMA Init, TX & RX
// ============================================================================

static PVOID AllocDma32(SIZE_T Bytes, PULONG OutPhys32)
{
    PHYSICAL_ADDRESS Low, High, Boundary;
    Low.QuadPart = 0; High.QuadPart = 0xFFFFFFFFULL; Boundary.QuadPart = 0;
    PVOID Va = MmAllocateContiguousMemorySpecifyCache(Bytes, Low, High, Boundary, MmNonCached);
    if (Va) {
        RtlZeroMemory(Va, Bytes);
        *OutPhys32 = MmGetPhysicalAddress(Va).LowPart;
    }
    return Va;
}

static BOOLEAN InitDxeRing(DXE_RING *Ring, ULONG Count, BOOLEAN IsRx, ULONG InitCtrl, ULONG Wq)
{
    RtlZeroMemory(Ring, sizeof(*Ring));
    Ring->Count = Count;
    Ring->Descs = (WCN36XX_DXE_DESC *)AllocDma32(Count * sizeof(WCN36XX_DXE_DESC), &Ring->DescsPhys);
    if (!Ring->Descs) return FALSE;

    if (IsRx) {
        Ring->Bufs = (PUCHAR)AllocDma32(Count * RX_BUF_STRIDE, &Ring->BufsPhys);
        if (!Ring->Bufs) { MmFreeContiguousMemory(Ring->Descs); Ring->Descs = NULL; return FALSE; }
    } else {
        ULONG Pairs = Count / 2UL;
        Ring->BdBufs = (PUCHAR)AllocDma32(Pairs * TX_BD_STRIDE,  &Ring->BdBufsPhys);
        Ring->Bufs   = (PUCHAR)AllocDma32(Pairs * TX_BUF_STRIDE, &Ring->BufsPhys);
        if (!Ring->BdBufs || !Ring->Bufs) {
            if (Ring->BdBufs) MmFreeContiguousMemory(Ring->BdBufs);
            if (Ring->Bufs)   MmFreeContiguousMemory(Ring->Bufs);
            MmFreeContiguousMemory(Ring->Descs);
            RtlZeroMemory(Ring, sizeof(*Ring));
            return FALSE;
        }
    }

    for (ULONG i = 0; i < Count; i++) {
        WCN36XX_DXE_DESC *d = &Ring->Descs[i];
        d->Ctrl = InitCtrl;
        if (IsRx) {
            d->SrcAddrL = Wq;
            d->DstAddrL = Ring->BufsPhys + i * RX_BUF_STRIDE;
        } else {
            d->DstAddrL = Wq;
        }
        d->PhyNextL = Ring->DescsPhys + ((i + 1UL) % Count) * sizeof(WCN36XX_DXE_DESC);
    }
    KeMemoryBarrier();
    return TRUE;
}

static VOID FreeDxeRing(DXE_RING *Ring)
{
    if (Ring->BdBufs) { MmFreeContiguousMemory(Ring->BdBufs); Ring->BdBufs = NULL; }
    if (Ring->Bufs)   { MmFreeContiguousMemory(Ring->Bufs);   Ring->Bufs   = NULL; }
    if (Ring->Descs)  { MmFreeContiguousMemory(Ring->Descs);  Ring->Descs  = NULL; }
}

static BOOLEAN WcnDxeInit(PSANTONI_WIFI_ADAPTER A)
{
    if (!A->DxeBase || !A->CcuBase) return FALSE;
    A->Status.DxeCsrRaw = Rd32(A->DxeBase, WCN36XX_DXE_REG_CSR_RESET);
    A->Status.CcuIntRaw = Rd32(A->CcuBase, WCN36XX_CCU_DXE_INT_SELECT_PRONTO);
    if (A->Status.DxeCsrRaw == 0xBAADBAADUL || A->Status.CcuIntRaw == 0xBAADBAADUL) {
        A->Status.LastError = 301; return FALSE;
    }

    A->TxWq = WCN36XX_DXE_WQ_TX_PRONTO_V2; // Start with 0x17 (Pronto v2), auto-fallback to 0x6 (Pronto v3)
    A->Status.DbgTxWq = A->TxWq;

    if (!InitDxeRing(&A->TxLow,  TX_LOW_DESC_NUM,  FALSE, WCN36XX_DXE_CTRL_TX_L, A->TxWq) ||
        !InitDxeRing(&A->TxHigh, TX_HIGH_DESC_NUM, FALSE, WCN36XX_DXE_CTRL_TX_H, A->TxWq) ||
        !InitDxeRing(&A->RxLow,  RX_LOW_DESC_NUM,  TRUE,  WCN36XX_DXE_CTRL_RX_L, WCN36XX_DXE_WQ_RX_L) ||
        !InitDxeRing(&A->RxHigh, RX_HIGH_DESC_NUM, TRUE,  WCN36XX_DXE_CTRL_RX_H, WCN36XX_DXE_WQ_RX_H))
    {
        A->Status.LastError = 302; return FALSE;
    }

    Wr32(A->DxeBase, WCN36XX_DXE_REG_CSR_RESET, WCN36XX_DXE_REG_RESET);

    ULONG IntSel = ((WCN36XX_INT_MASK_CHAN_RX_H | WCN36XX_INT_MASK_CHAN_RX_L) << 16) |
                   WCN36XX_INT_MASK_CHAN_TX_L | WCN36XX_INT_MASK_CHAN_TX_H;
    Wr32(A->CcuBase, WCN36XX_CCU_DXE_INT_SELECT_PRONTO, IntSel);

    // TX_L
    Wr32(A->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->TxLow.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->TxWq);
    (void)Rd32(A->DxeBase, WCN36XX_DXE_REG_CH_EN);

    // TX_H
    Wr32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->TxHigh.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->TxWq);
    (void)Rd32(A->DxeBase, WCN36XX_DXE_REG_CH_EN);

    // RX_L
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->RxLow.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_SRC_ADDR_OFF,  WCN36XX_DXE_WQ_RX_L);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->RxLow.Descs[0].PhyNextL);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET, WCN36XX_DXE_CH_DEFAULT_CTL_RX_L);

    // RX_H
    Wr32(A->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->RxHigh.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_SRC_ADDR_OFF,  WCN36XX_DXE_WQ_RX_H);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->RxHigh.Descs[0].PhyNextL);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET, WCN36XX_DXE_CH_DEFAULT_CTL_RX_H);

    ULONG Mask = Rd32(A->DxeBase, WCN36XX_DXE_INT_MASK_REG);
    Mask |= WCN36XX_INT_MASK_CHAN_TX_L | WCN36XX_INT_MASK_CHAN_TX_H |
            WCN36XX_INT_MASK_CHAN_RX_L | WCN36XX_INT_MASK_CHAN_RX_H;
    Wr32(A->DxeBase, WCN36XX_DXE_INT_MASK_REG, Mask);
    return TRUE;
}

static BOOLEAN WcnDxeTx80211(
    PSANTONI_WIFI_ADAPTER A,
    const UCHAR          *Frame,
    ULONG                 FrameLen,
    BOOLEAN               IsData,
    BOOLEAN               Encrypt,
    BOOLEAN               IsBcast,
    BOOLEAN               ReqTxComp
)
{
    if (A->Status.Stage < 4 || FrameLen < 24 || FrameLen > TX_BUF_STRIDE) return FALSE;

    // Build 40-byte wcn36xx_tx_bd (10 ULONGs)
    ULONG Bd[10];
    RtlZeroMemory(Bd, sizeof(Bd));

    UCHAR StaIdx = IsData ? A->BssStaIndex : A->SelfStaIndex;
    UCHAR DpuIdx = IsData ? A->BssDpuDescIdx : A->SelfDpuDescIdx;
    UCHAR DpuSig = IsData ? A->BssUcastSign : A->SelfDpuSign;
    ULONG DpuNe  = Encrypt ? 0UL : 1UL;
    ULONG TxComp = ReqTxComp ? 1UL : 0UL;
    ULONG Ub     = IsBcast ? 1UL : 0UL;
    ULONG AckPol = IsBcast ? 1UL : 0UL;
    ULONG Qid    = IsData ? 0UL : (IsBcast ? WCN36XX_TX_B_WQ_ID : WCN36XX_TX_U_WQ_ID);
    ULONG BdRate = IsData ? WCN36XX_BD_RATE_DATA : WCN36XX_BD_RATE_MGMT;
    ULONG Tid    = IsData ? 0UL : 7UL;

    // Word 0: dpu_ne[3], tx_comp[5], ub[7], dpu_sign[23:21], dpu_rf[31:24]
    Bd[0] = (DpuNe << 3) | (TxComp << 5) | (Ub << 7) | (((ULONG)DpuSig & 7UL) << 21) | (WCN36XX_BMU_WQ_TX << 24);
    // Word 3 (pdu + 0x08): mpdu_data_off[15:7] = 40+24=64, mpdu_header_off[23:16] = 40, mpdu_header_len[31:24] = 24
    Bd[3] = ((40UL + 24UL) << 7) | (40UL << 16) | (24UL << 24);
    // Word 4 (pdu + 0x0C): tid[11:8], bd_ssn[13:12]=1, mpdu_len[31:16]=FrameLen
    Bd[4] = (Tid << 8) | (WCN36XX_TXBD_SSN_FILL_DPU_NON_QOS << 12) | (FrameLen << 16);
    // Word 5: queue_id[11:7], bd_rate[13:12], ack_policy[15:14], sta_index[23:16], dpu_desc_idx[31:24]
    Bd[5] = (Qid << 7) | (BdRate << 12) | (AckPol << 14) | ((ULONG)StaIdx << 16) | ((ULONG)DpuIdx << 24);

    for (ULONG k = 0; k < 10; k++) Bd[k] = Bswap32(Bd[k]);
    Bd[6] = 0xBDBDBDBDUL;

    DXE_RING *Ring = IsData ? &A->TxLow : &A->TxHigh;
    ULONG CtrlBd   = IsData ? WCN36XX_DXE_CTRL_TX_L_BD  : WCN36XX_DXE_CTRL_TX_H_BD;
    ULONG CtrlSkb  = IsData ? WCN36XX_DXE_CTRL_TX_L_SKB : WCN36XX_DXE_CTRL_TX_H_SKB;
    ULONG RegCtrl  = IsData ? WCN36XX_DXE_TX_LOW_OFFSET : WCN36XX_DXE_TX_HIGH_OFFSET;
    ULONG DefCtrl  = IsData ? WCN36XX_DXE_CH_DEFAULT_CTL_TX_L : WCN36XX_DXE_CH_DEFAULT_CTL_TX_H;

    KIRQL OldIrql;
    KeAcquireSpinLock(&A->TxLock, &OldIrql);

    ULONG IdxBd  = Ring->Head;
    ULONG IdxSkb = (IdxBd + 1UL) % Ring->Count;
    ULONG Pair   = IdxBd / 2UL;

    WCN36XX_DXE_DESC *DescBd  = &Ring->Descs[IdxBd];
    WCN36XX_DXE_DESC *DescSkb = &Ring->Descs[IdxSkb];

    if ((READ_REGISTER_ULONG((volatile ULONG *)&DescBd->Ctrl) & WCN36xx_DXE_CTRL_VLD) ||
        (READ_REGISTER_ULONG((volatile ULONG *)&DescSkb->Ctrl) & WCN36xx_DXE_CTRL_VLD))
    {
        KeReleaseSpinLock(&A->TxLock, OldIrql);
        return FALSE;
    }

    PUCHAR BdVa  = Ring->BdBufs + Pair * TX_BD_STRIDE;
    ULONG  BdPa  = Ring->BdBufsPhys + Pair * TX_BD_STRIDE;
    PUCHAR BufVa = Ring->Bufs   + Pair * TX_BUF_STRIDE;
    ULONG  BufPa = Ring->BufsPhys + Pair * TX_BUF_STRIDE;

    RtlCopyMemory(BdVa, Bd, 40);
    RtlCopyMemory(BufVa, Frame, FrameLen);

    DescBd->SrcAddrL  = BdPa;
    DescBd->DstAddrL  = A->TxWq;
    DescBd->FrLen     = 40;

    DescSkb->SrcAddrL = BufPa;
    DescSkb->DstAddrL = A->TxWq;
    DescSkb->FrLen    = FrameLen;

    Ring->Head = (IdxSkb + 1UL) % Ring->Count;

    KeMemoryBarrier();
    WRITE_REGISTER_ULONG((volatile ULONG *)&DescSkb->Ctrl, CtrlSkb);
    KeMemoryBarrier();
    WRITE_REGISTER_ULONG((volatile ULONG *)&DescBd->Ctrl, CtrlBd);
    KeMemoryBarrier();
    Wr32(A->DxeBase, RegCtrl, DefCtrl);

    KeReleaseSpinLock(&A->TxLock, OldIrql);
    return TRUE;
}

static VOID ClearTxInt(PSANTONI_WIFI_ADAPTER A, ULONG StatusReg, ULONG Mask)
{
    ULONG St = Rd32(A->DxeBase, StatusReg);
    if (St & (WCN36XX_CH_STAT_INT_DONE_MASK | WCN36XX_CH_STAT_INT_ED_MASK | WCN36XX_CH_STAT_INT_ERR_MASK)) {
        Wr32(A->DxeBase, WCN36XX_DXE_0_INT_CLR, Mask);
        if (St & WCN36XX_CH_STAT_INT_ERR_MASK)  Wr32(A->DxeBase, WCN36XX_DXE_0_INT_ERR_CLR,  Mask);
        if (St & WCN36XX_CH_STAT_INT_DONE_MASK) Wr32(A->DxeBase, WCN36XX_DXE_0_INT_DONE_CLR, Mask);
        if (St & WCN36XX_CH_STAT_INT_ED_MASK)   Wr32(A->DxeBase, WCN36XX_DXE_0_INT_ED_CLR,   Mask);
    }
}

// ============================================================================
// 802.11 Frame Processing (Beacons, Auth/Assoc, EAPOL, Ethernet Data)
// ============================================================================

static VOID RecordBeacon(SANTONI_WIFI_SCAN_RESULT *Res, const UCHAR *Frame, ULONG Len, UCHAR DefChan, CHAR Rssi)
{
    if (!Res || Len < 38) return;
    const UCHAR *Bssid = Frame + 16;
    CHAR  Ssid[33];
    UCHAR SsidLen = 0, Chan = DefChan, Sec = 0, GrpCipher = 4; // default CCMP
    RtlZeroMemory(Ssid, sizeof(Ssid));

    USHORT Cap = (USHORT)Frame[34] | ((USHORT)Frame[35] << 8);
    if (Cap & 0x0010U) Sec = 1;

    ULONG Pos = 36;
    while (Pos + 2 <= Len) {
        UCHAR Tag = Frame[Pos], TLen = Frame[Pos + 1];
        Pos += 2;
        if (Pos + TLen > Len) break;
        if (Tag == 0 && TLen > 0) {
            SsidLen = (TLen > 32) ? 32 : TLen;
            RtlCopyMemory(Ssid, Frame + Pos, SsidLen);
            Ssid[SsidLen] = '\0';
        } else if (Tag == 3 && TLen == 1) {
            Chan = Frame[Pos];
        } else if (Tag == 48) {
            Sec = 1;
            // RSN IE: Version(2), GroupCipher OUI(3) + SuiteType(1) at offset 5
            if (TLen >= 6 && Frame[Pos + 2] == 0x00 && Frame[Pos + 3] == 0x0F && Frame[Pos + 4] == 0xAC) {
                GrpCipher = Frame[Pos + 5];
            }
        }
        Pos += TLen;
    }

    for (ULONG i = 0; i < Res->Count; i++) {
        if (RtlCompareMemory(Res->Aps[i].Bssid, Bssid, 6) == 6) {
            if (Rssi > Res->Aps[i].Rssi) Res->Aps[i].Rssi = Rssi;
            if (SsidLen > 0 && Res->Aps[i].SsidLen == 0) {
                Res->Aps[i].SsidLen = SsidLen;
                RtlCopyMemory(Res->Aps[i].Ssid, Ssid, 33);
            }
            if (Sec) Res->Aps[i].GroupCipher = GrpCipher;
            return;
        }
    }
    if (Res->Count < SANTONI_WIFI_MAX_APS) {
        SANTONI_WIFI_AP *Ap = &Res->Aps[Res->Count++];
        RtlCopyMemory(Ap->Bssid, Bssid, 6);
        Ap->Channel = Chan; Ap->Security = Sec; Ap->Rssi = Rssi;
        Ap->SsidLen = SsidLen; RtlCopyMemory(Ap->Ssid, Ssid, 33);
        Ap->GroupCipher = GrpCipher;
    }
}

static VOID IndicateEthernetRx(PSANTONI_WIFI_ADAPTER A, const UCHAR *EthFrame, ULONG EthLen)
{
    if (!A->MiniportHandle || !A->NblPool || A->Paused || EthLen < 14 || EthLen > SANTONI_MAX_ETH_FRAME) return;

    PUCHAR Buf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, EthLen, SANTONI_WIFI_TAG);
    if (!Buf) return;
    RtlCopyMemory(Buf, EthFrame, EthLen);

    PMDL Mdl = NdisAllocateMdl(A->MiniportHandle, Buf, EthLen);
    if (!Mdl) { ExFreePoolWithTag(Buf, SANTONI_WIFI_TAG); return; }

    PNET_BUFFER_LIST Nbl = NdisAllocateNetBufferAndNetBufferList(A->NblPool, 0, 0, Mdl, 0, EthLen);
    if (!Nbl) { NdisFreeMdl(Mdl); ExFreePoolWithTag(Buf, SANTONI_WIFI_TAG); return; }

    Nbl->SourceHandle = A->MiniportHandle;
    Nbl->MiniportReserved[0] = Buf;
    Nbl->MiniportReserved[1] = Mdl;
    NET_BUFFER_LIST_STATUS(Nbl) = NDIS_STATUS_SUCCESS;

    InterlockedIncrement(&A->OutstandingRxNbls);
    A->Status.RxDataFrames++;
    NdisMIndicateReceiveNetBufferLists(A->MiniportHandle, Nbl, NDIS_DEFAULT_PORT_NUMBER, 1, 0);
}

static VOID IndicateNdisLinkState(PSANTONI_WIFI_ADAPTER A, BOOLEAN Connected);

static VOID HandleRx80211Frame(PSANTONI_WIFI_ADAPTER A, const UCHAR *Buf, ULONG HdrOff, ULONG DataOff, ULONG MpduLen, CHAR Rssi)
{
    const UCHAR *Frame = Buf + HdrOff;
    USHORT Fc      = (USHORT)Frame[0] | ((USHORT)Frame[1] << 8);
    UCHAR  Type    = (UCHAR)((Fc >> 2) & 0x03U);
    UCHAR  Subtype = (UCHAR)((Fc >> 4) & 0x0FU);

    if (Type == 0) { // Management
        A->Status.DbgRxMgmtCnt++;
        if (Subtype != 8 && Subtype != 5 && A->WaitingAuth) {
            A->Status.DbgLastMgmtSub = Subtype;
        }
        if (Subtype == 8 || Subtype == 5) { // Beacon or ProbeResp
            A->Status.RxBeaconsTotal++;
            if (A->Scanning && A->ScanTarget) {
                RecordBeacon(A->ScanTarget, Frame, MpduLen, A->ScanChannel, Rssi);
            }
            if (A->Status.LinkState >= SANTONI_LINK_HANDSHAKE &&
                RtlCompareMemory(Frame + 16, A->Status.CurBssid, 6) == 6) {
                A->Status.CurRssi = Rssi;
                A->LastApRxTime   = KeQueryInterruptTime();
            }
        } else if ((Subtype == 10 || Subtype == 12) && A->Status.LinkState == SANTONI_LINK_CONNECTED) {
            // Disassociation (10) or Deauthentication (12) from our AP -> mark disconnected cleanly
            if (RtlCompareMemory(Frame + 4, A->SelfMac, 6) == 6 &&
                RtlCompareMemory(Frame + 16, A->Status.CurBssid, 6) == 6) {
                A->Status.LastError = (Subtype == 12) ? 612 : 610;
                A->Status.LinkState = SANTONI_LINK_DISCONNECTED;
                A->DataEncrypted    = FALSE;
                IndicateNdisLinkState(A, FALSE);
            }
        } else if (Subtype == 11 && A->WaitingAuth && MpduLen >= 30) { // Authentication
            if (RtlCompareMemory(Frame + 4, A->SelfMac, 6) == 6 &&
                RtlCompareMemory(Frame + 16, A->Status.CurBssid, 6) == 6) {
                USHORT Seq    = (USHORT)Frame[26] | ((USHORT)Frame[27] << 8);
                USHORT Status = (USHORT)Frame[28] | ((USHORT)Frame[29] << 8);
                if (Seq == 2) {
                    A->AuthStatus  = Status;
                    A->WaitingAuth = FALSE;
                    KeSetEvent(&A->AuthEvent, IO_NO_INCREMENT, FALSE);
                }
            }
        } else if (Subtype == 1 && A->WaitingAssoc && MpduLen >= 30) { // Association Response
            if (RtlCompareMemory(Frame + 4, A->SelfMac, 6) == 6 &&
                RtlCompareMemory(Frame + 16, A->Status.CurBssid, 6) == 6) {
                USHORT Status = (USHORT)Frame[26] | ((USHORT)Frame[27] << 8);
                USHORT Aid    = ((USHORT)Frame[28] | ((USHORT)Frame[29] << 8)) & 0x3FFFU;
                A->AssocStatus  = Status;
                A->AssocAid     = Aid;
                A->WaitingAssoc = FALSE;
                KeSetEvent(&A->AssocEvent, IO_NO_INCREMENT, FALSE);
            }
        }
    } else if (Type == 2 && A->Status.LinkState >= SANTONI_LINK_HANDSHAKE) { // Data
        if ((Subtype & 0x04U) != 0) return; // Ignore Null / QoS-Null
        if ((Fc & 0x0300U) != 0x0200U) return; // Must be FromDS=1, ToDS=0
        if (RtlCompareMemory(Frame + 10, A->Status.CurBssid, 6) != 6) return; // Addr2 == BSSID
        A->LastApRxTime = KeQueryInterruptTime();

        ULONG HdrLen = (Subtype & 0x08U) ? 26UL : 24UL;
        ULONG PayOff = (DataOff >= HdrOff + HdrLen && DataOff < HdrOff + MpduLen) ? DataOff : (HdrOff + HdrLen);
        if (PayOff + 8 > HdrOff + MpduLen) return;

        const UCHAR *Llc = Buf + PayOff;
        ULONG LlcLen = (HdrOff + MpduLen) - PayOff;

        // LLC/SNAP: AA AA 03 00 00 00 <EtherTypeHi> <EtherTypeLo>
        if (Llc[0] == 0xAA && Llc[1] == 0xAA && Llc[2] == 0x03 &&
            Llc[3] == 0x00 && Llc[4] == 0x00 && Llc[5] == 0x00)
        {
            USHORT EtherType = ((USHORT)Llc[6] << 8) | (USHORT)Llc[7];
            const UCHAR *Payload = Llc + 8;
            ULONG PayLen = LlcLen - 8;

            if (EtherType == 0x888EU) { // EAPOL (WPA2 4-way handshake)
                if (PayLen > 0 && PayLen <= SANTONI_WIFI_MAX_EAPOL) {
                    KIRQL OldIrql;
                    KeAcquireSpinLock(&A->EapolLock, &OldIrql);
                    ULONG NextHead = (A->EapolHead + 1UL) % EAPOL_QUEUE_SIZE;
                    if (NextHead != A->EapolTail) {
                        A->EapolQ[A->EapolHead].Length = PayLen;
                        RtlCopyMemory(A->EapolQ[A->EapolHead].Data, Payload, PayLen);
                        A->EapolHead = NextHead;
                        A->Status.EapolRxCount++;
                    }
                    KeReleaseSpinLock(&A->EapolLock, OldIrql);
                }
            } else if (A->Status.LinkState == SANTONI_LINK_CONNECTED) {
                if (PayLen + 14 <= SANTONI_MAX_ETH_FRAME) {
                    UCHAR Eth[SANTONI_MAX_ETH_FRAME];
                    RtlCopyMemory(Eth + 0, Frame + 4, 6);   // Dst = Addr1
                    RtlCopyMemory(Eth + 6, Frame + 16, 6);  // Src = Addr3
                    Eth[12] = Llc[6];
                    Eth[13] = Llc[7];
                    if (PayLen > 0) RtlCopyMemory(Eth + 14, Payload, PayLen);
                    IndicateEthernetRx(A, Eth, PayLen + 14);
                }
            }
        }
    }
}

static VOID PollDxeRxRing(PSANTONI_WIFI_ADAPTER A, DXE_RING *Ring, ULONG RearmCtrl, ULONG ChMask, ULONG StatusReg)
{
    ULONG IntReason = Rd32(A->DxeBase, StatusReg);
    if (IntReason & (WCN36XX_CH_STAT_INT_DONE_MASK | WCN36XX_CH_STAT_INT_ED_MASK | WCN36XX_CH_STAT_INT_ERR_MASK)) {
        Wr32(A->DxeBase, WCN36XX_DXE_0_INT_CLR, ChMask);
        if (IntReason & WCN36XX_CH_STAT_INT_ERR_MASK)  Wr32(A->DxeBase, WCN36XX_DXE_0_INT_ERR_CLR,  ChMask);
        if (IntReason & WCN36XX_CH_STAT_INT_DONE_MASK) Wr32(A->DxeBase, WCN36XX_DXE_0_INT_DONE_CLR, ChMask);
        if (IntReason & WCN36XX_CH_STAT_INT_ED_MASK)   Wr32(A->DxeBase, WCN36XX_DXE_0_INT_ED_CLR,   ChMask);
    }

    ULONG Reaped = 0;
    while (Reaped < Ring->Count) {
        WCN36XX_DXE_DESC *d = &Ring->Descs[Ring->Head];
        if ((READ_REGISTER_ULONG((volatile ULONG *)&d->Ctrl) & WCN36xx_DXE_CTRL_VLD) != 0) break;
        KeMemoryBarrier();

        PUCHAR Buf = Ring->Bufs + Ring->Head * RX_BUF_STRIDE;
        ULONG BdWords[19];
        for (ULONG k = 0; k < 19; k++) BdWords[k] = Bswap32(((volatile ULONG *)Buf)[k]);

        ULONG DataOff = (BdWords[3] >> 7)  & 0x1FFUL;
        ULONG HdrOff  = (BdWords[3] >> 16) & 0xFFUL;
        ULONG MpduLen = (BdWords[4] >> 16) & 0xFFFFUL;
        LONG  Rssi    = -(100L - (LONG)((BdWords[7] >> 24) & 0xFFUL));
        if (Rssi < -120) Rssi = -120;
        if (Rssi > -10)  Rssi = -10;

        A->Status.RxPacketsTotal++;
        if (A->Scanning && A->ScanTarget) A->ScanTarget->RxDuringScan++;

        if (HdrOff >= 76 && MpduLen >= 24 && (HdrOff + MpduLen) <= RX_BUF_STRIDE) {
            HandleRx80211Frame(A, Buf, HdrOff, DataOff, MpduLen, (CHAR)Rssi);
        }

        d->DstAddrL = Ring->BufsPhys + Ring->Head * RX_BUF_STRIDE;
        KeMemoryBarrier();
        WRITE_REGISTER_ULONG((volatile ULONG *)&d->Ctrl, RearmCtrl);

        Ring->Head = (Ring->Head + 1UL) % Ring->Count;
        Reaped++;
    }

    if (Reaped > 0 || (IntReason & (WCN36XX_CH_STAT_INT_DONE_MASK | WCN36XX_CH_STAT_INT_ED_MASK | WCN36XX_CH_STAT_INT_ERR_MASK))) {
        Wr32(A->DxeBase, WCN36XX_DXE_ENCH_ADDR, ChMask);
    }
}

static VOID DrainWlanCtrlIndications(PSANTONI_WIFI_ADAPTER A)
{
    // CRITICAL FOR BT+WIFI COEXISTENCE:
    // WCN3620 continuously sends HAL_COEX_IND / MISSED_BEACON_IND / AVOID_FREQ_IND over WLAN_CTRL.
    // If we don't drain WLAN_CTRL SMD RX FIFO, it fills up and stalls WCNSS firmware (killing BOTH Wi-Fi & BT!).
    if (!ExTryToAcquireFastMutex(&A->OpMutex)) {
        return; // HAL command in progress on another thread; skip this tick
    }
    UCHAR IndBuf[512];
    ULONG IndLen = 0;
    for (ULONG n = 0; n < 8; n++) {
        if (!SmdReadPacket(A, &A->WlanCtrl, IndBuf, sizeof(IndBuf), &IndLen)) {
            break;
        }
        if (IndLen >= sizeof(HAL_MSG_HDR)) {
            USHORT MsgType = ((HAL_MSG_HDR *)IndBuf)->MsgType;
            if ((MsgType == WCN36XX_HAL_DEL_STA_CTX_IND || MsgType == WCN36XX_HAL_MISSED_BEACON_IND) &&
                A->Status.LinkState == SANTONI_LINK_CONNECTED) {
                A->Status.LastError = (MsgType == WCN36XX_HAL_MISSED_BEACON_IND) ? 650 : 667;
                A->Status.LinkState = SANTONI_LINK_DISCONNECTED;
                A->DataEncrypted    = FALSE;
                IndicateNdisLinkState(A, FALSE);
            }
        }
    }
    ExReleaseFastMutex(&A->OpMutex);
}

static VOID SendKeepAliveNullFrame(PSANTONI_WIFI_ADAPTER A)
{
    if (A->Status.LinkState != SANTONI_LINK_CONNECTED) return;
    UCHAR NullFrm[24];
    RtlZeroMemory(NullFrm, sizeof(NullFrm));
    NullFrm[0] = 0x48; // Data + Null Function (subtype 4)
    NullFrm[1] = 0x01; // ToDS=1, PM=0 (stay awake!)
    NullFrm[2] = 0x3A; NullFrm[3] = 0x01;
    RtlCopyMemory(NullFrm + 4,  A->Status.CurBssid, 6);
    RtlCopyMemory(NullFrm + 10, A->SelfMac, 6);
    RtlCopyMemory(NullFrm + 16, A->Status.CurBssid, 6);
    USHORT Seq = (USHORT)((++A->TxSeqNum) << 4);
    NullFrm[22] = (UCHAR)(Seq & 0xFF);
    NullFrm[23] = (UCHAR)(Seq >> 8);
    WcnDxeTx80211(A, NullFrm, sizeof(NullFrm), TRUE, FALSE, FALSE, FALSE);
}

static VOID DxePollThread(PVOID Context)
{
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Context;
    while (!A->StopThread) {
        if (A->Status.Stage >= 4) {
            ULONGLONG Now = KeQueryInterruptTime();

            PollDxeRxRing(A, &A->RxHigh, WCN36XX_DXE_CTRL_RX_H, WCN36XX_INT_MASK_CHAN_RX_H,
                          WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_STATUS_OFF);
            PollDxeRxRing(A, &A->RxLow,  WCN36XX_DXE_CTRL_RX_L, WCN36XX_INT_MASK_CHAN_RX_L,
                          WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_STATUS_OFF);
            ClearTxInt(A, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_STATUS_OFF, WCN36XX_INT_MASK_CHAN_TX_H);
            ClearTxInt(A, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_STATUS_OFF, WCN36XX_INT_MASK_CHAN_TX_L);

            DrainWlanCtrlIndications(A);

            // Periodically re-arm RX channels every 2 seconds (prevents silent RX stall after screen-off/idle)
            if (Now - A->LastDxeKickTime >= 20000000ULL) {
                A->LastDxeKickTime = Now;
                Wr32(A->DxeBase, WCN36XX_DXE_ENCH_ADDR, WCN36XX_INT_MASK_CHAN_RX_H | WCN36XX_INT_MASK_CHAN_RX_L);
            }

            if (A->Status.LinkState == SANTONI_LINK_CONNECTED) {
                // Real-clock 8-second Null-Data keepalive (immune to Windows timer coalescing!)
                if (Now - A->LastKeepAliveTime >= 80000000ULL) {
                    A->LastKeepAliveTime = Now;
                    SendKeepAliveNullFrame(A);
                }
                // Dead-link watchdog: if no Beacon or Data from our AP for > 18 seconds, declare disconnected
                // so 4X Wi-Fi.exe immediately performs a clean auto-reconnect instead of staying zombie!
                if (!A->Scanning && A->LastApRxTime != 0 && (Now - A->LastApRxTime) >= 180000000ULL) {
                    A->Status.LastError = 699;
                    A->Status.LinkState = SANTONI_LINK_DISCONNECTED;
                    A->DataEncrypted    = FALSE;
                    IndicateNdisLinkState(A, FALSE);
                }
            } else {
                A->LastKeepAliveTime = Now;
            }
        }
        SleepMs((A->Status.LinkState >= SANTONI_LINK_AUTH || A->Scanning) ? 1 : 10);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

// ============================================================================
// High-Level Wi-Fi Control Operations (Scan, Connect, Disconnect, EAPOL, Keys)
// ============================================================================

static VOID IndicateNdisLinkState(PSANTONI_WIFI_ADAPTER A, BOOLEAN Connected)
{
    if (!A->MiniportHandle) return;
    NDIS_LINK_STATE Link;
    NdisZeroMemory(&Link, sizeof(Link));
    Link.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
    Link.Header.Revision = NDIS_LINK_STATE_REVISION_1;
    Link.Header.Size     = NDIS_SIZEOF_LINK_STATE_REVISION_1;
    Link.MediaConnectState = Connected ? MediaConnectStateConnected : MediaConnectStateDisconnected;
    Link.MediaDuplexState  = MediaDuplexStateFull;
    Link.XmitLinkSpeed     = Connected ? SANTONI_LINK_SPEED : NDIS_LINK_SPEED_UNKNOWN;
    Link.RcvLinkSpeed      = Connected ? SANTONI_LINK_SPEED : NDIS_LINK_SPEED_UNKNOWN;

    NDIS_STATUS_INDICATION Ind;
    NdisZeroMemory(&Ind, sizeof(Ind));
    Ind.Header.Type     = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    Ind.Header.Revision = NDIS_STATUS_INDICATION_REVISION_1;
    Ind.Header.Size     = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    Ind.SourceHandle    = A->MiniportHandle;
    Ind.StatusCode      = NDIS_STATUS_LINK_STATE;
    Ind.StatusBuffer    = &Link;
    Ind.StatusBufferSize = sizeof(Link);
    NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
}

static VOID WifiDisconnectInternal(PSANTONI_WIFI_ADAPTER A)
{
    BOOLEAN WasConnected = (A->Status.LinkState == SANTONI_LINK_CONNECTED);
    A->Status.LinkState = SANTONI_LINK_DISCONNECTED;
    A->DataEncrypted    = FALSE;
    A->EncryptType      = WCN36XX_HAL_ED_NONE;
    A->WaitingAuth      = FALSE;
    A->WaitingAssoc     = FALSE;

    if (A->Status.Stage >= 4) {
        WcnHalDeleteSta(A);
        WcnHalDeleteBss(A);
        UCHAR ZeroMac[6] = { 0 };
        WcnHalSetLinkSt(A, ZeroMac, WCN36XX_HAL_LINK_IDLE_STATE);
    }

    RtlZeroMemory(A->Status.CurBssid, 6);
    RtlZeroMemory(A->Status.CurSsid, sizeof(A->Status.CurSsid));
    A->Status.CurSsidLen = 0;
    A->Status.CurChannel = 0;
    A->Status.AssocId    = 0;

    if (WasConnected) IndicateNdisLinkState(A, FALSE);
}

static NTSTATUS WifiScan(PSANTONI_WIFI_ADAPTER A, SANTONI_WIFI_SCAN_RESULT *OutRes)
{
    RtlZeroMemory(OutRes, sizeof(*OutRes));
    if (A->Status.Stage < 4) return STATUS_DEVICE_NOT_READY;

    ExAcquireFastMutex(&A->OpMutex);
    A->ScanTarget = OutRes;
    A->Scanning   = TRUE;

    {
        HAL_INIT_SCAN_REQ *Req = (HAL_INIT_SCAN_REQ *)A->HalBuf;
        RtlZeroMemory(Req, sizeof(*Req));
        Req->Hdr.MsgType = WCN36XX_HAL_INIT_SCAN_REQ;
        Req->Hdr.Len     = sizeof(*Req);
        Req->Mode        = HAL_SYS_MODE_SCAN;
        ULONG RspLen = 0;
        HalSendAndWait(A, sizeof(*Req), &RspLen);
    }

    for (UCHAR ch = 1; ch <= 11; ch++) {
        A->ScanChannel = ch;
        HAL_START_SCAN_REQ *SReq = (HAL_START_SCAN_REQ *)A->HalBuf;
        RtlZeroMemory(SReq, sizeof(*SReq));
        SReq->Hdr.MsgType = WCN36XX_HAL_START_SCAN_REQ;
        SReq->Hdr.Len     = sizeof(*SReq);
        SReq->ScanChannel = ch;
        ULONG RspLen = 0;
        if (HalSendAndWait(A, sizeof(*SReq), &RspLen)) {
            SleepMs(120);
            HAL_END_SCAN_REQ *EReq = (HAL_END_SCAN_REQ *)A->HalBuf;
            RtlZeroMemory(EReq, sizeof(*EReq));
            EReq->Hdr.MsgType = WCN36XX_HAL_END_SCAN_REQ;
            EReq->Hdr.Len     = sizeof(*EReq);
            EReq->ScanChannel = ch;
            HalSendAndWait(A, sizeof(*EReq), &RspLen);
        }
    }

    {
        HAL_FINISH_SCAN_REQ *FReq = (HAL_FINISH_SCAN_REQ *)A->HalBuf;
        RtlZeroMemory(FReq, sizeof(*FReq));
        FReq->Hdr.MsgType = WCN36XX_HAL_FINISH_SCAN_REQ;
        FReq->Hdr.Len     = sizeof(*FReq);
        FReq->Mode        = HAL_SYS_MODE_SCAN;
        FReq->OperChannel = (A->Status.CurChannel >= 1 && A->Status.CurChannel <= 13) ? A->Status.CurChannel : 1;
        ULONG RspLen = 0;
        HalSendAndWait(A, sizeof(*FReq), &RspLen);
    }

    A->Scanning   = FALSE;
    A->ScanTarget = NULL;
    ExReleaseFastMutex(&A->OpMutex);
    return STATUS_SUCCESS;
}

static NTSTATUS WifiConnect(PSANTONI_WIFI_ADAPTER A, const SANTONI_WIFI_CONNECT_REQ *Req)
{
    if (A->Status.Stage < 4 || Req->Channel < 1 || Req->Channel > 13) return STATUS_INVALID_PARAMETER;

    ExAcquireFastMutex(&A->OpMutex);
    WifiDisconnectInternal(A);

    // Clear EAPOL queue
    {
        KIRQL OldIrql;
        KeAcquireSpinLock(&A->EapolLock, &OldIrql);
        A->EapolHead = A->EapolTail = 0;
        KeReleaseSpinLock(&A->EapolLock, OldIrql);
    }

    RtlCopyMemory(A->Status.CurBssid, Req->Bssid, 6);
    A->Status.CurChannel     = Req->Channel;
    A->Status.CurSecurity    = Req->Security;
    A->Status.CurGroupCipher = (Req->GroupCipher == 2) ? 2 : 4;
    A->Status.CurSsidLen     = (Req->SsidLen > 32) ? 32 : Req->SsidLen;
    RtlCopyMemory(A->Status.CurSsid, Req->Ssid, A->Status.CurSsidLen);
    A->Status.CurSsid[A->Status.CurSsidLen] = '\0';
    A->Status.LastError      = 0;
    A->Status.DbgAssocStatus = 0xFFFF;

    // 1. Pre-association HAL setup
    if ((A->Status.DbgHalMask & (1UL << 2)) == 0) {
        WcnHalDelStaSelf(A);
        WcnHalAddStaSelf(A);
    }
    A->Status.DbgHalMask &= 0x07UL;
    A->Status.DbgOtaInd = 0;
    A->Status.DbgLastMgmtSub = 0;
    if (WcnHalSwitchChannel(A, Req->Channel, Req->Bssid)) A->Status.DbgHalMask |= (1UL << 3);
    if (WcnHalSetLinkSt(A, Req->Bssid, WCN36XX_HAL_LINK_PREASSOC_STATE)) A->Status.DbgHalMask |= (1UL << 4);
    if (WcnHalJoin(A, Req->Bssid, Req->Channel)) A->Status.DbgHalMask |= (1UL << 5);
    if (!WcnHalConfigBss(A, Req->Bssid, (const UCHAR *)A->Status.CurSsid, A->Status.CurSsidLen, Req->Channel, 0, FALSE)) {
        A->Status.LastError = 401;
        WifiDisconnectInternal(A);
        ExReleaseFastMutex(&A->OpMutex);
        return STATUS_UNSUCCESSFUL;
    }
    A->Status.DbgHalMask |= (1UL << 6);

    // 2. 802.11 Open Authentication (auto-tries WQ_TX=0x17 [Pronto v2] then 0x6 [Pronto v3])
    A->Status.LinkState = SANTONI_LINK_AUTH;
    BOOLEAN AuthOk = FALSE;
    ULONG RxBeforeAuth = A->Status.RxPacketsTotal;
    for (ULONG attempt = 0; attempt < 4 && !AuthOk; attempt++) {
        ULONG TryWq = (attempt < 2) ? WCN36XX_DXE_WQ_TX_PRONTO_V2 : WCN36XX_DXE_WQ_TX_PRONTO_V3;
        if (A->TxWq != TryWq) {
            A->TxWq = TryWq;
            A->Status.DbgTxWq = TryWq;
            Wr32(A->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_DEST_ADDR_OFF, TryWq);
            Wr32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, TryWq);
        }

        UCHAR Auth[30];
        RtlZeroMemory(Auth, sizeof(Auth));
        Auth[0] = 0xB0; Auth[1] = 0x00; // Authentication
        Auth[2] = 0x3A; Auth[3] = 0x01; // Duration
        RtlCopyMemory(Auth + 4,  Req->Bssid, 6);
        RtlCopyMemory(Auth + 10, A->SelfMac, 6);
        RtlCopyMemory(Auth + 16, Req->Bssid, 6);
        USHORT Seq = (USHORT)((++A->TxSeqNum) << 4);
        Auth[22] = (UCHAR)(Seq & 0xFF); Auth[23] = (UCHAR)(Seq >> 8);
        Auth[24] = 0; Auth[25] = 0;     // Open System (0)
        Auth[26] = 1; Auth[27] = 0;     // Seq 1
        Auth[28] = 0; Auth[29] = 0;     // Status 0

        KeClearEvent(&A->AuthEvent);
        A->AuthStatus  = 0xFFFF;
        A->WaitingAuth = TRUE;
        ULONG PrevHead = A->TxHigh.Head;
        WcnDxeTx80211(A, Auth, sizeof(Auth), FALSE, FALSE, FALSE, TRUE);

        // Wait up to 450 ms, also polling WLAN_CTRL for OTA_TX_COMPL_IND (130)
        for (ULONG w = 0; w < 45; w++) {
            LARGE_INTEGER To; To.QuadPart = -10LL * 10000LL; // 10 ms
            if (KeWaitForSingleObject(&A->AuthEvent, Executive, KernelMode, FALSE, &To) == STATUS_SUCCESS) {
                if (A->AuthStatus == 0) AuthOk = TRUE;
                break;
            }
            ULONG IndLen = 0;
            UCHAR IndBuf[64];
            if (SmdReadPacket(A, &A->WlanCtrl, IndBuf, sizeof(IndBuf), &IndLen) && IndLen >= sizeof(HAL_MSG_HDR) + 4) {
                USHORT MsgT = ((HAL_MSG_HDR *)IndBuf)->MsgType;
                if (MsgT == WCN36XX_HAL_OTA_TX_COMPL_IND) {
                    ULONG OtaSt = *(ULONG *)(IndBuf + sizeof(HAL_MSG_HDR));
                    A->Status.DbgOtaInd = (OtaSt == 0) ? 1UL : ((OtaSt == 1) ? 2UL : (0x100UL | OtaSt));
                }
            }
        }
        A->Status.DbgTxHCtrl   = READ_REGISTER_ULONG((volatile ULONG *)&A->TxHigh.Descs[PrevHead].Ctrl);
        A->Status.DbgTxSkbCtrl = READ_REGISTER_ULONG((volatile ULONG *)&A->TxHigh.Descs[(PrevHead + 1UL) % A->TxHigh.Count].Ctrl);
        A->Status.DbgTxHStat   = Rd32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_STATUS_OFF);
        A->WaitingAuth = FALSE;
    }
    A->Status.DbgAuthRxDelta = A->Status.RxPacketsTotal - RxBeforeAuth;
    if (!AuthOk) {
        A->Status.LastError = 402; // Auth timeout / rejected
        WifiDisconnectInternal(A);
        ExReleaseFastMutex(&A->OpMutex);
        return STATUS_IO_TIMEOUT;
    }

    // 3. 802.11 Association Request (retry up to 4x)
    A->Status.LinkState = SANTONI_LINK_ASSOC;
    BOOLEAN AssocOk = FALSE;
    for (ULONG attempt = 0; attempt < 4 && !AssocOk; attempt++) {
        UCHAR Assoc[128];
        RtlZeroMemory(Assoc, sizeof(Assoc));
        Assoc[0] = 0x00; Assoc[1] = 0x00; // Assoc Req
        Assoc[2] = 0x3A; Assoc[3] = 0x01;
        RtlCopyMemory(Assoc + 4,  Req->Bssid, 6);
        RtlCopyMemory(Assoc + 10, A->SelfMac, 6);
        RtlCopyMemory(Assoc + 16, Req->Bssid, 6);
        USHORT Seq = (USHORT)((++A->TxSeqNum) << 4);
        Assoc[22] = (UCHAR)(Seq & 0xFF); Assoc[23] = (UCHAR)(Seq >> 8);

        // Capability: ESS | ShortPreamble | ShortSlot | (Privacy if WPA2)
        USHORT Cap = 0x0421U | (Req->Security ? 0x0010U : 0x0000U);
        Assoc[24] = (UCHAR)(Cap & 0xFF); Assoc[25] = (UCHAR)(Cap >> 8);
        Assoc[26] = 10; Assoc[27] = 0; // Listen interval = 10

        ULONG p = 28;
        // SSID IE
        Assoc[p++] = 0; Assoc[p++] = A->Status.CurSsidLen;
        RtlCopyMemory(Assoc + p, A->Status.CurSsid, A->Status.CurSsidLen); p += A->Status.CurSsidLen;
        // Supported Rates (1,2,5.5,11,6,9,12,18 Mbps)
        static const UCHAR SuppRates[] = { 1, 8, 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24 };
        RtlCopyMemory(Assoc + p, SuppRates, sizeof(SuppRates)); p += sizeof(SuppRates);
        // Extended Rates (24,36,48,54 Mbps)
        static const UCHAR ExtRates[]  = { 50, 4, 0x30, 0x48, 0x60, 0x6C };
        RtlCopyMemory(Assoc + p, ExtRates, sizeof(ExtRates)); p += sizeof(ExtRates);
        // RSN IE for WPA2-PSK (matches AP's Group Cipher: CCMP=4 or TKIP=2)
        if (Req->Security) {
            UCHAR RsnIe[22] = {
                0x30, 0x14, 0x01, 0x00,
                0x00, 0x0F, 0xAC, 0x04, // Group Cipher (patched below)
                0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, // Pairwise: CCMP
                0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, // AKM: PSK
                0x00, 0x00
            };
            RsnIe[7] = A->Status.CurGroupCipher;
            RtlCopyMemory(Assoc + p, RsnIe, sizeof(RsnIe)); p += sizeof(RsnIe);
        }

        KeClearEvent(&A->AssocEvent);
        A->AssocStatus  = 0xFFFF;
        A->AssocAid     = 0;
        A->WaitingAssoc = TRUE;
        WcnDxeTx80211(A, Assoc, p, FALSE, FALSE, FALSE, FALSE);

        LARGE_INTEGER To; To.QuadPart = -500LL * 10000LL; // 500 ms
        if (KeWaitForSingleObject(&A->AssocEvent, Executive, KernelMode, FALSE, &To) == STATUS_SUCCESS) {
            A->Status.DbgAssocStatus = A->AssocStatus;
            if (A->AssocStatus == 0) AssocOk = TRUE;
        }
        A->WaitingAssoc = FALSE;
    }
    if (!AssocOk) {
        A->Status.LastError = 403; // Assoc timeout / rejected
        WifiDisconnectInternal(A);
        ExReleaseFastMutex(&A->OpMutex);
        return STATUS_IO_TIMEOUT;
    }

    A->Status.AssocId = A->AssocAid;

    // 4. Post-association HAL setup
    WcnHalSetLinkSt(A, Req->Bssid, WCN36XX_HAL_LINK_POSTASSOC_STATE);
    if (!WcnHalConfigBss(A, Req->Bssid, (const UCHAR *)A->Status.CurSsid, A->Status.CurSsidLen, Req->Channel, A->AssocAid, TRUE) ||
        !WcnHalConfigSta(A, Req->Bssid, A->AssocAid)) {
        A->Status.LastError = 404;
        WifiDisconnectInternal(A);
        ExReleaseFastMutex(&A->OpMutex);
        return STATUS_UNSUCCESSFUL;
    }

    if (Req->Security == 0) {
        ULONGLONG Now = KeQueryInterruptTime();
        A->LastApRxTime      = Now;
        A->LastKeepAliveTime = Now;
        A->Status.LinkState  = SANTONI_LINK_CONNECTED;
        IndicateNdisLinkState(A, TRUE);
    } else {
        A->Status.LinkState = SANTONI_LINK_HANDSHAKE;
    }

    ExReleaseFastMutex(&A->OpMutex);
    return STATUS_SUCCESS;
}

static NTSTATUS WifiSendEapol(PSANTONI_WIFI_ADAPTER A, const SANTONI_WIFI_EAPOL_FRAME *Frm)
{
    if (A->Status.LinkState < SANTONI_LINK_HANDSHAKE || Frm->Length == 0 || Frm->Length > SANTONI_WIFI_MAX_EAPOL) {
        return STATUS_INVALID_PARAMETER;
    }
    UCHAR Dot11[32 + SANTONI_WIFI_MAX_EAPOL];
    RtlZeroMemory(Dot11, 32);
    Dot11[0] = 0x08; Dot11[1] = 0x01; // Data, ToDS=1, unencrypted
    Dot11[2] = 0x3A; Dot11[3] = 0x01;
    RtlCopyMemory(Dot11 + 4,  A->Status.CurBssid, 6); // Addr1 = BSSID
    RtlCopyMemory(Dot11 + 10, A->SelfMac, 6);         // Addr2 = Self
    RtlCopyMemory(Dot11 + 16, A->Status.CurBssid, 6); // Addr3 = Dst (AP)
    Dot11[24] = 0xAA; Dot11[25] = 0xAA; Dot11[26] = 0x03;
    Dot11[27] = 0x00; Dot11[28] = 0x00; Dot11[29] = 0x00;
    Dot11[30] = 0x88; Dot11[31] = 0x8E;
    RtlCopyMemory(Dot11 + 32, Frm->Data, Frm->Length);

    if (!WcnDxeTx80211(A, Dot11, 32 + Frm->Length, TRUE, FALSE, FALSE, FALSE)) {
        return STATUS_DEVICE_BUSY;
    }
    A->Status.EapolTxCount++;
    return STATUS_SUCCESS;
}

static NTSTATUS WifiSetKeys(PSANTONI_WIFI_ADAPTER A, const SANTONI_WIFI_KEYS *Keys)
{
    if (A->Status.LinkState < SANTONI_LINK_HANDSHAKE) return STATUS_INVALID_DEVICE_STATE;

    ExAcquireFastMutex(&A->OpMutex);

    // If already Connected, this is a WPA2 Group Key (GTK) rotation — only update BSS key!
    if (A->Status.LinkState == SANTONI_LINK_CONNECTED && A->DataEncrypted) {
        if (Keys->HasGtk) {
            UCHAR GtkLen = (Keys->GtkLen > 0 && Keys->GtkLen <= 32) ? Keys->GtkLen : 16;
            WcnHalSetBssKey(A, Keys->GtkKeyId, Keys->GroupCipher, Keys->Gtk, GtkLen);
        }
        ExReleaseFastMutex(&A->OpMutex);
        return STATUS_SUCCESS;
    }

    A->EncryptType = WCN36XX_HAL_ED_CCMP;

    // Re-configure BSS & STA with EncryptType=CCMP (exact wcn36xx_set_key sequence!)
    WcnHalConfigBss(A, A->Status.CurBssid, (const UCHAR *)A->Status.CurSsid, A->Status.CurSsidLen,
                    A->Status.CurChannel, A->Status.AssocId, TRUE);
    WcnHalConfigSta(A, A->Status.CurBssid, A->Status.AssocId);

    if (!WcnHalSetStaKey(A, Keys->PtkTk)) {
        A->Status.LastError = 501;
        ExReleaseFastMutex(&A->OpMutex);
        return STATUS_UNSUCCESSFUL;
    }
    if (Keys->HasGtk) {
        UCHAR GtkLen = (Keys->GtkLen > 0 && Keys->GtkLen <= 32) ? Keys->GtkLen : 16;
        WcnHalSetBssKey(A, Keys->GtkKeyId, Keys->GroupCipher, Keys->Gtk, GtkLen);
    }

    {
        ULONGLONG Now = KeQueryInterruptTime();
        A->LastApRxTime      = Now;
        A->LastKeepAliveTime = Now;
    }
    A->DataEncrypted    = TRUE;
    A->Status.LinkState = SANTONI_LINK_CONNECTED;
    IndicateNdisLinkState(A, TRUE);
    ExReleaseFastMutex(&A->OpMutex);
    return STATUS_SUCCESS;
}

// ============================================================================
// Control Device IOCTLs (\\.\SantoniWifi for 4X Wi-Fi.exe)
// ============================================================================

static NTSTATUS ControlCreateClose(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS ControlIoctl(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    PIO_STACK_LOCATION Sp   = IoGetCurrentIrpStackLocation(Irp);
    ULONG              Code = Sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG              InL  = Sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG              OutL = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID              Buf  = Irp->AssociatedIrp.SystemBuffer;
    NTSTATUS           St   = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR          Info = 0;

    PSANTONI_WIFI_ADAPTER A = gAdapter;
    if (!A) {
        St = STATUS_DEVICE_NOT_READY;
    } else if (Code == IOCTL_SANTONI_WIFI_STATUS) {
        if (Buf && OutL >= sizeof(SANTONI_WIFI_STATUS)) {
            RtlCopyMemory(Buf, &A->Status, sizeof(SANTONI_WIFI_STATUS));
            St = STATUS_SUCCESS; Info = sizeof(SANTONI_WIFI_STATUS);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_WIFI_SCAN) {
        if (Buf && OutL >= sizeof(SANTONI_WIFI_SCAN_RESULT)) {
            St = WifiScan(A, (SANTONI_WIFI_SCAN_RESULT *)Buf);
            if (NT_SUCCESS(St)) Info = sizeof(SANTONI_WIFI_SCAN_RESULT);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_WIFI_CONNECT) {
        if (Buf && InL >= sizeof(SANTONI_WIFI_CONNECT_REQ)) {
            St = WifiConnect(A, (const SANTONI_WIFI_CONNECT_REQ *)Buf);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_WIFI_DISCONNECT) {
        ExAcquireFastMutex(&A->OpMutex);
        WifiDisconnectInternal(A);
        ExReleaseFastMutex(&A->OpMutex);
        St = STATUS_SUCCESS;
    } else if (Code == IOCTL_SANTONI_WIFI_RECV_EAPOL) {
        if (Buf && OutL >= sizeof(SANTONI_WIFI_EAPOL_FRAME)) {
            SANTONI_WIFI_EAPOL_FRAME *Out = (SANTONI_WIFI_EAPOL_FRAME *)Buf;
            Out->Length = 0;
            KIRQL OldIrql;
            KeAcquireSpinLock(&A->EapolLock, &OldIrql);
            if (A->EapolTail != A->EapolHead) {
                RtlCopyMemory(Out, &A->EapolQ[A->EapolTail], sizeof(*Out));
                A->EapolTail = (A->EapolTail + 1UL) % EAPOL_QUEUE_SIZE;
            }
            KeReleaseSpinLock(&A->EapolLock, OldIrql);
            St = STATUS_SUCCESS; Info = sizeof(SANTONI_WIFI_EAPOL_FRAME);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_WIFI_SEND_EAPOL) {
        if (Buf && InL >= sizeof(SANTONI_WIFI_EAPOL_FRAME)) {
            St = WifiSendEapol(A, (const SANTONI_WIFI_EAPOL_FRAME *)Buf);
        } else St = STATUS_BUFFER_TOO_SMALL;
    } else if (Code == IOCTL_SANTONI_WIFI_SET_KEYS) {
        if (Buf && InL >= sizeof(SANTONI_WIFI_KEYS)) {
            St = WifiSetKeys(A, (const SANTONI_WIFI_KEYS *)Buf);
        } else St = STATUS_BUFFER_TOO_SMALL;
    }

    Irp->IoStatus.Status      = St;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return St;
}

// ============================================================================
// NDIS 6.20 Miniport Handlers
// ============================================================================

static NDIS_STATUS MiniportInitializeEx(
    NDIS_HANDLE MiniportAdapterHandle,
    NDIS_HANDLE MiniportDriverContext,
    PNDIS_MINIPORT_INIT_PARAMETERS MiniportInitParameters
)
{
    UNREFERENCED_PARAMETER(MiniportDriverContext);
    UNREFERENCED_PARAMETER(MiniportInitParameters);

    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*A), SANTONI_WIFI_TAG);
    if (!A) return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(A, sizeof(*A));

    A->MiniportHandle = MiniportAdapterHandle;
    A->BssIndex       = WCN36XX_HAL_BSS_INVALID_IDX;
    A->BssStaIndex    = WCN36XX_HAL_STA_INVALID_IDX;
    A->StaIndex       = WCN36XX_HAL_STA_INVALID_IDX;
    A->SelfMac[0] = 0x64; A->SelfMac[1] = 0xCC; A->SelfMac[2] = 0x2E;
    A->SelfMac[3] = 0x89; A->SelfMac[4] = 0x40; A->SelfMac[5] = 0x02;
    RtlCopyMemory(A->Status.SelfMac, A->SelfMac, 6);

    ExInitializeFastMutex(&A->OpMutex);
    KeInitializeSpinLock(&A->TxLock);
    KeInitializeSpinLock(&A->EapolLock);
    KeInitializeEvent(&A->AuthEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&A->AssocEvent, NotificationEvent, FALSE);

    WriteRegDword(L"DbgInitStep", 1);

    // 1. NDIS Registration Attributes
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES RegAttr;
    NdisZeroMemory(&RegAttr, sizeof(RegAttr));
    RegAttr.Header.Type     = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;
    RegAttr.Header.Revision = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    RegAttr.Header.Size     = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    RegAttr.MiniportAdapterContext = (NDIS_HANDLE)A;
    RegAttr.AttributeFlags         = NDIS_MINIPORT_ATTRIBUTES_NDIS_WDM;
    RegAttr.CheckForHangTimeInSeconds = 0;
    RegAttr.InterfaceType          = NdisInterfaceInternal;

    NDIS_STATUS Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&RegAttr);
    WriteRegDword(L"DbgRegAttrSt", (ULONG)Status);
    if (Status != NDIS_STATUS_SUCCESS) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return Status; }

    // 2. NDIS General Attributes (Standard 802.3 Ethernet so DHCP works out of the box!)
    NDIS_PM_CAPABILITIES PmCaps;
    NdisZeroMemory(&PmCaps, sizeof(PmCaps));
    PmCaps.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
    PmCaps.Header.Revision = NDIS_PM_CAPABILITIES_REVISION_1;
    PmCaps.Header.Size     = NDIS_SIZEOF_NDIS_PM_CAPABILITIES_REVISION_1;

    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES GenAttr;
    NdisZeroMemory(&GenAttr, sizeof(GenAttr));
    GenAttr.Header.Type     = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES;
    GenAttr.Header.Revision = NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2;
    GenAttr.Header.Size     = NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2;
    GenAttr.MediaType          = NdisMedium802_3;
    GenAttr.PhysicalMediumType = NdisPhysicalMedium802_3;
    GenAttr.MtuSize            = SANTONI_MTU;
    GenAttr.MaxXmitLinkSpeed   = SANTONI_LINK_SPEED;
    GenAttr.MaxRcvLinkSpeed    = SANTONI_LINK_SPEED;
    GenAttr.XmitLinkSpeed      = NDIS_LINK_SPEED_UNKNOWN;
    GenAttr.RcvLinkSpeed       = NDIS_LINK_SPEED_UNKNOWN;
    GenAttr.MediaConnectState  = MediaConnectStateDisconnected;
    GenAttr.MediaDuplexState   = MediaDuplexStateFull;
    GenAttr.LookaheadSize      = SANTONI_MTU;
    GenAttr.PowerManagementCapabilitiesEx = &PmCaps;
    GenAttr.MacOptions         = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK;
    GenAttr.SupportedPacketFilters = NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_MULTICAST |
                                     NDIS_PACKET_TYPE_ALL_MULTICAST | NDIS_PACKET_TYPE_BROADCAST | NDIS_PACKET_TYPE_PROMISCUOUS;
    GenAttr.MaxMulticastListSize = 32;
    GenAttr.MacAddressLength     = 6;
    RtlCopyMemory(GenAttr.PermanentMacAddress, A->SelfMac, 6);
    RtlCopyMemory(GenAttr.CurrentMacAddress,   A->SelfMac, 6);
    GenAttr.AccessType         = NET_IF_ACCESS_BROADCAST;
    GenAttr.DirectionType      = NET_IF_DIRECTION_SENDRECEIVE;
    GenAttr.ConnectionType     = NET_IF_CONNECTION_DEDICATED;
    GenAttr.IfType             = IF_TYPE_ETHERNET_CSMACD;
    GenAttr.IfConnectorPresent = TRUE;
    GenAttr.SupportedStatistics = NDIS_STATISTICS_XMIT_OK_SUPPORTED | NDIS_STATISTICS_RCV_OK_SUPPORTED;
    GenAttr.SupportedOidList      = (PNDIS_OID)gSupportedOids;
    GenAttr.SupportedOidListLength = sizeof(gSupportedOids);

    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&GenAttr);
    WriteRegDword(L"DbgGenAttrSt", (ULONG)Status);
    if (Status != NDIS_STATUS_SUCCESS) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return Status; }

    // 3. Allocate NBL Pool
    NET_BUFFER_LIST_POOL_PARAMETERS PoolP;
    NdisZeroMemory(&PoolP, sizeof(PoolP));
    PoolP.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
    PoolP.Header.Revision = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    PoolP.Header.Size     = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    PoolP.ProtocolId      = NDIS_PROTOCOL_ID_DEFAULT;
    PoolP.fAllocateNetBuffer = TRUE;
    PoolP.PoolTag         = SANTONI_WIFI_TAG;
    A->NblPool = NdisAllocateNetBufferListPool(MiniportAdapterHandle, &PoolP);
    if (!A->NblPool) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return NDIS_STATUS_RESOURCES; }

    // 4. Hardware init (SMEM, APCS, DXE, CCU -> WLAN_CTRL -> NV -> HAL_START -> ADD_STA_SELF -> DXE)
    A->HalBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, WCN36XX_HAL_BUF_SIZE, SANTONI_WIFI_TAG);
    PHYSICAL_ADDRESS Pa;
    Pa.QuadPart = SMEM_PHYS_BASE;     A->SmemBase    = (PUCHAR)MmMapIoSpace(Pa, SMEM_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = APCS_IPC_PHYS_BASE; A->ApcsIpcBase = (PUCHAR)MmMapIoSpace(Pa, APCS_IPC_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = DXE_PHYS_BASE;      A->DxeBase     = (PUCHAR)MmMapIoSpace(Pa, DXE_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = CCU_PHYS_BASE;      A->CcuBase     = (PUCHAR)MmMapIoSpace(Pa, CCU_PHYS_SIZE, MmNonCached);

    if (A->HalBuf && A->SmemBase && A->ApcsIpcBase && A->DxeBase && A->CcuBase) {
        if (SmdLocateChannel(A, "WLAN_CTRL", &A->WlanCtrl)) {
            SmdOpenChannel(A, &A->WlanCtrl);
            A->Status.Stage = 1;
            if (WcnHalLoadNv(A)) {
                A->Status.Stage = 2;
                if (WcnHalStart(A)) {
                    A->Status.Stage = 3;
                    WcnHalFeatureCapsExchange(A);
                    WcnHalUpdateChannelList(A);
                    if (WcnDxeInit(A)) {
                        WcnHalDelStaSelf(A);
                        WcnHalAddStaSelf(A);
                        A->Status.Stage = 4;
                    }
                }
            }
        } else {
            A->Status.LastError = 2;
        }
    }

    gAdapter = A;

    // 5. Register \\.\SantoniWifi control device (world-accessible so 4X Wi-Fi.exe needs no elevation)
    if (!gControlDeviceHandle) {
        UNICODE_STRING DevName, SymName, Sddl;
        RtlInitUnicodeString(&DevName, L"\\Device\\SantoniWifi");
        RtlInitUnicodeString(&SymName, SANTONI_WIFI_DOS_NAME);
        RtlInitUnicodeString(&Sddl, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;BU)(A;;GA;;;WD)");
        PDRIVER_DISPATCH MajorFn[IRP_MJ_MAXIMUM_FUNCTION + 1];
        RtlZeroMemory(MajorFn, sizeof(MajorFn));
        MajorFn[IRP_MJ_CREATE]         = ControlCreateClose;
        MajorFn[IRP_MJ_CLOSE]          = ControlCreateClose;
        MajorFn[IRP_MJ_DEVICE_CONTROL] = ControlIoctl;

        NDIS_DEVICE_OBJECT_ATTRIBUTES DevAttr;
        NdisZeroMemory(&DevAttr, sizeof(DevAttr));
        DevAttr.Header.Type       = NDIS_OBJECT_TYPE_DEVICE_OBJECT_ATTRIBUTES;
        DevAttr.Header.Revision   = NDIS_DEVICE_OBJECT_ATTRIBUTES_REVISION_1;
        DevAttr.Header.Size       = NDIS_SIZEOF_DEVICE_OBJECT_ATTRIBUTES_REVISION_1;
        DevAttr.DeviceName        = &DevName;
        DevAttr.SymbolicName      = &SymName;
        DevAttr.MajorFunctions    = MajorFn;
        DevAttr.DefaultSDDLString = &Sddl;
        NDIS_STATUS DevSt = NdisRegisterDeviceEx(gMiniportDriverHandle, &DevAttr, &gControlDeviceObject, &gControlDeviceHandle);
        WriteRegDword(L"DbgRegDevSt", (ULONG)DevSt);
    }
    WriteRegDword(L"DbgInitStep", 99);
    WriteRegDword(L"DbgStage", A->Status.Stage);

    // 6. Launch background DXE RX/TX poll thread
    HANDLE ThreadHandle = NULL;
    if (NT_SUCCESS(PsCreateSystemThread(&ThreadHandle, THREAD_ALL_ACCESS, NULL, NULL, NULL, DxePollThread, A))) {
        ObReferenceObjectByHandle(ThreadHandle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&A->PollThreadObj, NULL);
        ZwClose(ThreadHandle);
    }

    return NDIS_STATUS_SUCCESS;
}

static VOID MiniportHaltEx(NDIS_HANDLE MiniportAdapterContext, NDIS_HALT_ACTION HaltAction)
{
    UNREFERENCED_PARAMETER(HaltAction);
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)MiniportAdapterContext;
    if (!A) return;

    A->Paused     = TRUE;
    A->StopThread = TRUE;
    if (A->PollThreadObj) {
        KeWaitForSingleObject(A->PollThreadObj, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(A->PollThreadObj);
        A->PollThreadObj = NULL;
    }

    while (InterlockedCompareExchange(&A->OutstandingRxNbls, 0, 0) > 0) SleepMs(5);

    if (gControlDeviceHandle) {
        NdisDeregisterDeviceEx(gControlDeviceHandle);
        gControlDeviceHandle = NULL;
        gControlDeviceObject = NULL;
    }
    gAdapter = NULL;

    WifiDisconnectInternal(A);

    if (A->Status.Stage >= 3) {
        WcnHalDelStaSelf(A);
        WcnHalStop(A);
    }

    if (A->DxeBase && A->Status.Stage >= 4) {
        Wr32(A->DxeBase, WCN36XX_DXE_INT_MASK_REG, 0);
        Wr32(A->DxeBase, WCN36XX_DXE_REG_CSR_RESET, WCN36XX_DXE_REG_RESET);
    }
    FreeDxeRing(&A->TxLow);
    FreeDxeRing(&A->TxHigh);
    FreeDxeRing(&A->RxLow);
    FreeDxeRing(&A->RxHigh);

    A->WlanCtrl.Valid = FALSE;
    if (A->SmemBase)    MmUnmapIoSpace(A->SmemBase, SMEM_PHYS_SIZE);
    if (A->ApcsIpcBase) MmUnmapIoSpace(A->ApcsIpcBase, APCS_IPC_PHYS_SIZE);
    if (A->DxeBase)     MmUnmapIoSpace(A->DxeBase, DXE_PHYS_SIZE);
    if (A->CcuBase)     MmUnmapIoSpace(A->CcuBase, CCU_PHYS_SIZE);
    if (A->HalBuf)      ExFreePoolWithTag(A->HalBuf, SANTONI_WIFI_TAG);
    if (A->NblPool)     NdisFreeNetBufferListPool(A->NblPool);
    ExFreePoolWithTag(A, SANTONI_WIFI_TAG);
}

static NDIS_STATUS MiniportPause(NDIS_HANDLE Ctx, PNDIS_MINIPORT_PAUSE_PARAMETERS Params)
{
    UNREFERENCED_PARAMETER(Params);
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    A->Paused = TRUE;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS MiniportRestart(NDIS_HANDLE Ctx, PNDIS_MINIPORT_RESTART_PARAMETERS Params)
{
    UNREFERENCED_PARAMETER(Params);
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    A->Paused = FALSE;
    return NDIS_STATUS_SUCCESS;
}

static VOID MiniportSendNetBufferLists(NDIS_HANDLE Ctx, PNET_BUFFER_LIST NblList, NDIS_PORT_NUMBER Port, ULONG SendFlags)
{
    UNREFERENCED_PARAMETER(Port);
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    ULONG CompleteFlags = NDIS_TEST_SEND_AT_DISPATCH_LEVEL(SendFlags) ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0;

    PNET_BUFFER_LIST Cur = NblList;
    while (Cur) {
        PNET_BUFFER_LIST Next = NET_BUFFER_LIST_NEXT_NBL(Cur);
        NET_BUFFER_LIST_NEXT_NBL(Cur) = NULL;
        NDIS_STATUS St = NDIS_STATUS_SUCCESS;

        if (A->Paused || A->Status.LinkState != SANTONI_LINK_CONNECTED) {
            St = NDIS_STATUS_MEDIA_DISCONNECTED;
        } else {
            for (PNET_BUFFER Nb = NET_BUFFER_LIST_FIRST_NB(Cur); Nb; Nb = NET_BUFFER_NEXT_NB(Nb)) {
                ULONG EthLen = NET_BUFFER_DATA_LENGTH(Nb);
                if (EthLen < 14 || EthLen > SANTONI_MAX_ETH_FRAME) continue;

                UCHAR EthBuf[SANTONI_MAX_ETH_FRAME];
                PUCHAR EthPtr = (PUCHAR)NdisGetDataBuffer(Nb, EthLen, EthBuf, 1, 0);
                if (!EthPtr) continue;

                // Encapsulate Ethernet II -> 802.11 Data (ToDS=1) + LLC/SNAP
                UCHAR Dot11[32 + SANTONI_MAX_ETH_FRAME];
                RtlZeroMemory(Dot11, 32);
                Dot11[0] = 0x08;
                Dot11[1] = A->DataEncrypted ? 0x41 : 0x01; // ToDS=1 | Protected if WPA2
                Dot11[2] = 0x3A; Dot11[3] = 0x01;
                RtlCopyMemory(Dot11 + 4,  A->Status.CurBssid, 6); // Addr1 = BSSID
                RtlCopyMemory(Dot11 + 10, A->SelfMac, 6);         // Addr2 = Src (our MAC)
                RtlCopyMemory(Dot11 + 16, EthPtr + 0, 6);         // Addr3 = Dst MAC
                Dot11[24] = 0xAA; Dot11[25] = 0xAA; Dot11[26] = 0x03;
                Dot11[27] = 0x00; Dot11[28] = 0x00; Dot11[29] = 0x00;
                Dot11[30] = EthPtr[12];
                Dot11[31] = EthPtr[13];
                ULONG PayLen = EthLen - 14;
                if (PayLen > 0) RtlCopyMemory(Dot11 + 32, EthPtr + 14, PayLen);

                // In STA mode (ToDS=1), Addr1 is always the AP's unicast BSSID.
                // Retry briefly if TX ring is momentarily full during heavy download/upload bursts.
                BOOLEAN Sent = FALSE;
                for (ULONG retry = 0; retry < 20; retry++) {
                    if (WcnDxeTx80211(A, Dot11, 32 + PayLen, TRUE, A->DataEncrypted, FALSE, FALSE)) {
                        Sent = TRUE;
                        break;
                    }
                    ClearTxInt(A, WCN36XX_DXE_TX_LOW_OFFSET + WCN36XX_DXE_CH_STATUS_OFF, WCN36XX_INT_MASK_CHAN_TX_L);
                    KeStallExecutionProcessor(50);
                }
                if (Sent) {
                    A->Status.TxDataFrames++;
                }
            }
        }
        NET_BUFFER_LIST_STATUS(Cur) = St;
        NdisMSendNetBufferListsComplete(A->MiniportHandle, Cur, CompleteFlags);
        Cur = Next;
    }
}

static VOID MiniportReturnNetBufferLists(NDIS_HANDLE Ctx, PNET_BUFFER_LIST NblList, ULONG ReturnFlags)
{
    UNREFERENCED_PARAMETER(ReturnFlags);
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    PNET_BUFFER_LIST Cur = NblList;
    while (Cur) {
        PNET_BUFFER_LIST Next = NET_BUFFER_LIST_NEXT_NBL(Cur);
        PUCHAR Buf = (PUCHAR)Cur->MiniportReserved[0];
        PMDL   Mdl = (PMDL)Cur->MiniportReserved[1];
        NdisFreeNetBufferList(Cur);
        if (Mdl) NdisFreeMdl(Mdl);
        if (Buf) ExFreePoolWithTag(Buf, SANTONI_WIFI_TAG);
        InterlockedDecrement(&A->OutstandingRxNbls);
        Cur = Next;
    }
}

static NDIS_STATUS MiniportOidRequest(NDIS_HANDLE Ctx, PNDIS_OID_REQUEST Req)
{
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    NDIS_STATUS St = NDIS_STATUS_SUCCESS;

    if (Req->RequestType == NdisRequestQueryInformation || Req->RequestType == NdisRequestQueryStatistics) {
        NDIS_OID Oid   = Req->DATA.QUERY_INFORMATION.Oid;
        PVOID    Buf   = Req->DATA.QUERY_INFORMATION.InformationBuffer;
        ULONG    BufL  = Req->DATA.QUERY_INFORMATION.InformationBufferLength;
        ULONG    Val32 = 0;
        const VOID *Src = &Val32;
        ULONG       Len = sizeof(ULONG);
        NDIS_STATISTICS_INFO Stats;
        NDIS_LINK_STATE      Link;
        static const CHAR    VendorDesc[] = "Qualcomm WCN3620 Wi-Fi (Santoni)";

        switch (Oid) {
            case OID_GEN_SUPPORTED_LIST:     Src = gSupportedOids; Len = sizeof(gSupportedOids); break;
            case OID_GEN_HARDWARE_STATUS:    Val32 = NdisHardwareStatusReady; break;
            case OID_GEN_MEDIA_SUPPORTED:
            case OID_GEN_MEDIA_IN_USE:       Val32 = NdisMedium802_3; break;
            case OID_GEN_MAXIMUM_LOOKAHEAD:
            case OID_GEN_CURRENT_LOOKAHEAD:
            case OID_GEN_MAXIMUM_FRAME_SIZE:
            case OID_GEN_TRANSMIT_BLOCK_SIZE:
            case OID_GEN_RECEIVE_BLOCK_SIZE: Val32 = SANTONI_MTU; break;
            case OID_GEN_MAXIMUM_TOTAL_SIZE: Val32 = SANTONI_MAX_ETH_FRAME; break;
            case OID_GEN_TRANSMIT_BUFFER_SPACE:
            case OID_GEN_RECEIVE_BUFFER_SPACE: Val32 = SANTONI_MAX_ETH_FRAME * 32UL; break;
            case OID_GEN_LINK_SPEED:         Val32 = (ULONG)(SANTONI_LINK_SPEED / 100ULL); break;
            case OID_GEN_VENDOR_ID:          Val32 = 0x00005143UL; break;
            case OID_GEN_VENDOR_DESCRIPTION: Src = VendorDesc; Len = sizeof(VendorDesc); break;
            case OID_GEN_VENDOR_DRIVER_VERSION: Val32 = 0x00020000UL; break;
            case OID_GEN_DRIVER_VERSION:     Val32 = 0x061EUL; Len = sizeof(USHORT); break;
            case OID_GEN_CURRENT_PACKET_FILTER: Val32 = A->PacketFilter; break;
            case OID_GEN_MAC_OPTIONS:        Val32 = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK; break;
            case OID_GEN_MEDIA_CONNECT_STATUS:
                Val32 = (A->Status.LinkState == SANTONI_LINK_CONNECTED) ? NdisMediaStateConnected : NdisMediaStateDisconnected;
                break;
            case OID_GEN_MAXIMUM_SEND_PACKETS: Val32 = 16; break;
            case OID_GEN_XMIT_OK:            Val32 = A->Status.TxDataFrames; break;
            case OID_GEN_RCV_OK:             Val32 = A->Status.RxDataFrames; break;
            case OID_GEN_XMIT_ERROR:
            case OID_GEN_RCV_ERROR:
            case OID_GEN_RCV_NO_BUFFER:
            case OID_802_3_RCV_ERROR_ALIGNMENT:
            case OID_802_3_XMIT_ONE_COLLISION:
            case OID_802_3_XMIT_MORE_COLLISIONS: Val32 = 0; break;
            case OID_802_3_PERMANENT_ADDRESS:
            case OID_802_3_CURRENT_ADDRESS:  Src = A->SelfMac; Len = 6; break;
            case OID_802_3_MAXIMUM_LIST_SIZE: Val32 = 32; break;
            case OID_GEN_STATISTICS:
                NdisZeroMemory(&Stats, sizeof(Stats));
                Stats.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
                Stats.Header.Revision = NDIS_STATISTICS_INFO_REVISION_1;
                Stats.Header.Size     = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
                Stats.SupportedStatistics = NDIS_STATISTICS_XMIT_OK_SUPPORTED | NDIS_STATISTICS_RCV_OK_SUPPORTED;
                Stats.ifHCInUcastPkts  = A->Status.RxDataFrames;
                Stats.ifHCOutUcastPkts = A->Status.TxDataFrames;
                Src = &Stats; Len = sizeof(Stats);
                break;
            case OID_GEN_LINK_STATE:
                NdisZeroMemory(&Link, sizeof(Link));
                Link.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
                Link.Header.Revision = NDIS_LINK_STATE_REVISION_1;
                Link.Header.Size     = NDIS_SIZEOF_LINK_STATE_REVISION_1;
                Link.MediaConnectState = (A->Status.LinkState == SANTONI_LINK_CONNECTED) ? MediaConnectStateConnected : MediaConnectStateDisconnected;
                Link.MediaDuplexState  = MediaDuplexStateFull;
                Link.XmitLinkSpeed     = (A->Status.LinkState == SANTONI_LINK_CONNECTED) ? SANTONI_LINK_SPEED : NDIS_LINK_SPEED_UNKNOWN;
                Link.RcvLinkSpeed      = Link.XmitLinkSpeed;
                Src = &Link; Len = sizeof(Link);
                break;
            default:
                return NDIS_STATUS_NOT_SUPPORTED;
        }

        if (BufL < Len) {
            Req->DATA.QUERY_INFORMATION.BytesNeeded = Len;
            return NDIS_STATUS_BUFFER_TOO_SHORT;
        }
        RtlCopyMemory(Buf, Src, Len);
        Req->DATA.QUERY_INFORMATION.BytesWritten = Len;
    } else if (Req->RequestType == NdisRequestSetInformation) {
        NDIS_OID Oid  = Req->DATA.SET_INFORMATION.Oid;
        PVOID    Buf  = Req->DATA.SET_INFORMATION.InformationBuffer;
        ULONG    BufL = Req->DATA.SET_INFORMATION.InformationBufferLength;
        if (Oid == OID_GEN_CURRENT_PACKET_FILTER && BufL >= sizeof(ULONG)) {
            A->PacketFilter = *(PULONG)Buf;
            Req->DATA.SET_INFORMATION.BytesRead = sizeof(ULONG);
        } else if (Oid == OID_GEN_CURRENT_LOOKAHEAD || Oid == OID_802_3_MULTICAST_LIST ||
                   Oid == OID_PNP_SET_POWER) {
            // Keep WCN3620 radio active on screen-off / idle power transitions
            Req->DATA.SET_INFORMATION.BytesRead = BufL;
        } else {
            St = NDIS_STATUS_NOT_SUPPORTED;
        }
    } else {
        St = NDIS_STATUS_NOT_SUPPORTED;
    }
    return St;
}

static VOID MiniportCancelSend(NDIS_HANDLE Ctx, PVOID CancelId) { UNREFERENCED_PARAMETER(Ctx); UNREFERENCED_PARAMETER(CancelId); }
static VOID MiniportCancelOid(NDIS_HANDLE Ctx, PVOID RequestId) { UNREFERENCED_PARAMETER(Ctx); UNREFERENCED_PARAMETER(RequestId); }
static BOOLEAN MiniportCheckForHang(NDIS_HANDLE Ctx) { UNREFERENCED_PARAMETER(Ctx); return FALSE; }
static NDIS_STATUS MiniportResetEx(NDIS_HANDLE Ctx, PBOOLEAN AddressingReset) { UNREFERENCED_PARAMETER(Ctx); *AddressingReset = FALSE; return NDIS_STATUS_SUCCESS; }
static VOID MiniportDevicePnPEvent(NDIS_HANDLE Ctx, PNET_DEVICE_PNP_EVENT Ev) { UNREFERENCED_PARAMETER(Ctx); UNREFERENCED_PARAMETER(Ev); }
static VOID MiniportShutdownEx(NDIS_HANDLE Ctx, NDIS_SHUTDOWN_ACTION Action) { UNREFERENCED_PARAMETER(Ctx); UNREFERENCED_PARAMETER(Action); }
static VOID MiniportUnload(PDRIVER_OBJECT Drv)
{
    UNREFERENCED_PARAMETER(Drv);
    if (gMiniportDriverHandle) {
        NdisMDeregisterMiniportDriver(gMiniportDriverHandle);
        gMiniportDriverHandle = NULL;
    }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING RegPath)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS Chars;
    NdisZeroMemory(&Chars, sizeof(Chars));
    Chars.Header.Type     = NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS;
    Chars.Header.Revision = NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2;
    Chars.Header.Size     = NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2;
    Chars.MajorNdisVersion    = 6;
    Chars.MinorNdisVersion    = 30;
    Chars.MajorDriverVersion  = 2;
    Chars.MinorDriverVersion  = 0;
    Chars.InitializeHandlerEx = MiniportInitializeEx;
    Chars.HaltHandlerEx       = MiniportHaltEx;
    Chars.UnloadHandler       = MiniportUnload;
    Chars.PauseHandler        = MiniportPause;
    Chars.RestartHandler      = MiniportRestart;
    Chars.OidRequestHandler   = MiniportOidRequest;
    Chars.SendNetBufferListsHandler   = MiniportSendNetBufferLists;
    Chars.ReturnNetBufferListsHandler = MiniportReturnNetBufferLists;
    Chars.CancelSendHandler           = MiniportCancelSend;
    Chars.CheckForHangHandlerEx       = MiniportCheckForHang;
    Chars.ResetHandlerEx              = MiniportResetEx;
    Chars.DevicePnPEventNotifyHandler = MiniportDevicePnPEvent;
    Chars.ShutdownHandlerEx           = MiniportShutdownEx;
    Chars.CancelOidRequestHandler     = MiniportCancelOid;

    return NdisMRegisterMiniportDriver(Drv, RegPath, NULL, &Chars, &gMiniportDriverHandle);
}

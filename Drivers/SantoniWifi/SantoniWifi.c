//
// SantoniWifi.c — v3.0.0: Native 802.11 ExtSTA NDIS 6.30 Wi-Fi Miniport
// Qualcomm WCN3620 (Pronto v3) for Xiaomi Redmi 4X (santoni / MSM8940) — Windows 11 ARM64
// 100% Native Windows 11 Wi-Fi (nwifi.sys + WlanSvc, taskbar Wi-Fi flyout, WPA2/WPA/Open)
//

#define NDIS_MINIPORT_DRIVER 1
#define NDIS630_MINIPORT     1

#include <ndis.h>
#include <windot11.h>

#define SANTONI_WIFI_TAG            'fWnS'
#define SANTONI_WIFI_VERSION        0x00030001UL
#define SANTONI_MTU                 1500UL
#define SANTONI_LINK_SPEED          54000000ULL // 54 Mbps (802.11g)

#define MAX_BSS_ENTRIES             32UL
#define MAX_BSS_IE_BYTES            768UL
#define HELD_RX_QUEUE_SIZE          16UL
#define MAX_DOT11_FRAME             1600UL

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
#define WCN36XX_HAL_START_REQ                 0U
#define WCN36XX_HAL_STOP_REQ                  2U
#define WCN36XX_HAL_INIT_SCAN_REQ             4U
#define WCN36XX_HAL_START_SCAN_REQ            6U
#define WCN36XX_HAL_END_SCAN_REQ              8U
#define WCN36XX_HAL_FINISH_SCAN_REQ           10U
#define WCN36XX_HAL_CONFIG_STA_REQ            12U
#define WCN36XX_HAL_DELETE_STA_REQ            14U
#define WCN36XX_HAL_CONFIG_BSS_REQ            16U
#define WCN36XX_HAL_DELETE_BSS_REQ            18U
#define WCN36XX_HAL_JOIN_REQ                  20U
#define WCN36XX_HAL_SET_BSSKEY_REQ            24U
#define WCN36XX_HAL_SET_STAKEY_REQ            26U
#define WCN36XX_HAL_CH_SWITCH_REQ             42U
#define WCN36XX_HAL_SET_LINK_ST_REQ           44U
#define WCN36XX_HAL_MISSED_BEACON_IND         50U
#define WCN36XX_HAL_DOWNLOAD_NV_REQ           55U
#define WCN36XX_HAL_DEL_STA_CTX_IND           67U
#define WCN36XX_HAL_ADD_STA_SELF_REQ          125U
#define WCN36XX_HAL_DEL_STA_SELF_REQ          127U
#define WCN36XX_HAL_COEX_IND                  129U
#define WCN36XX_HAL_OTA_TX_COMPL_IND          130U
#define WCN36XX_HAL_FEATURE_CAPS_EXCHANGE_REQ 175U
#define WCN36XX_HAL_UPDATE_CHANNEL_LIST_REQ   208U

#define HAL_SYS_MODE_SCAN                     2UL
#define WCN36XX_HAL_LINK_IDLE_STATE           0UL
#define WCN36XX_HAL_LINK_PREASSOC_STATE       1UL
#define WCN36XX_HAL_LINK_POSTASSOC_STATE      2UL
#define WCN36XX_HAL_ED_NONE                   0UL
#define WCN36XX_HAL_ED_TKIP                   3UL
#define WCN36XX_HAL_ED_CCMP                   4UL
#define WCN36XX_HAL_RX_ONLY                   1UL
#define WCN36XX_HAL_TX_RX                     2UL
#define WCN36XX_HAL_STA_INVALID_IDX           0xFFU
#define WCN36XX_HAL_BSS_INVALID_IDX           0xFFU
#define WCN36XX_DIFF_STA_PARAMS_V1_NOVHT      10UL
#define WCN36XX_DIFF_BSS_PARAMS_V1_NOVHT      12UL

#define WCN36XX_NV_FRAGMENT_SIZE              3072UL
#define WCN36XX_HAL_BUF_SIZE                  4096UL

// TX BD constants
#define WCN36XX_BMU_WQ_TX                     25UL
#define WCN36XX_TX_B_WQ_ID                    0xAUL
#define WCN36XX_TX_U_WQ_ID                    0x9UL
#define WCN36XX_BD_RATE_DATA                  0UL
#define WCN36XX_BD_RATE_MGMT                  2UL
#define WCN36XX_TXBD_SSN_FILL_DPU_NON_QOS     1UL

// Pronto v3 DXE register offsets & flags
#define WCN36XX_CCU_DXE_INT_SELECT_PRONTO     0x10DCUL
#define WCN36XX_DXE_REG_CSR_RESET             0x0000UL
#define WCN36XX_DXE_ENCH_ADDR                 0x0004UL
#define WCN36XX_DXE_REG_CH_EN                 0x0008UL
#define WCN36XX_DXE_INT_MASK_REG              0x0018UL
#define WCN36XX_DXE_0_INT_CLR                 0x0030UL
#define WCN36XX_DXE_0_INT_ED_CLR              0x0034UL
#define WCN36XX_DXE_0_INT_DONE_CLR            0x0038UL
#define WCN36XX_DXE_0_INT_ERR_CLR             0x003CUL
#define WCN36XX_DXE_REG_RESET                 0x5C89UL

#define WCN36XX_DXE_TX_LOW_OFFSET             0x0400UL
#define WCN36XX_DXE_RX_LOW_OFFSET             0x0440UL
#define WCN36XX_DXE_RX_HIGH_OFFSET            0x04C0UL
#define WCN36XX_DXE_TX_HIGH_OFFSET            0x0500UL

#define WCN36XX_DXE_CH_STATUS_OFF             0x0004UL
#define WCN36XX_DXE_CH_SRC_ADDR_OFF           0x000CUL
#define WCN36XX_DXE_CH_DEST_ADDR_OFF          0x0014UL
#define WCN36XX_DXE_CH_NEXT_DESC_OFF          0x001CUL

#define WCN36XX_INT_MASK_CHAN_TX_L            0x00000001UL
#define WCN36XX_INT_MASK_CHAN_RX_L            0x00000002UL
#define WCN36XX_INT_MASK_CHAN_RX_H            0x00000008UL
#define WCN36XX_INT_MASK_CHAN_TX_H            0x00000010UL

#define WCN36XX_CH_STAT_INT_DONE_MASK         0x00008000UL
#define WCN36XX_CH_STAT_INT_ERR_MASK          0x00004000UL
#define WCN36XX_CH_STAT_INT_ED_MASK           0x00002000UL

#define WCN36XX_DXE_WQ_TX_PRONTO_V2           0x17UL
#define WCN36XX_DXE_WQ_TX_PRONTO_V3           0x6UL
#define WCN36XX_DXE_WQ_RX_L                   0xBUL
#define WCN36XX_DXE_WQ_RX_H                   0x4UL

#define WCN36xx_DXE_CTRL_VLD                  (1UL << 0)
#define WCN36xx_DXE_CTRL_XTYPE(x)             ((ULONG)(x) << 1)
#define WCN36xx_DXE_CTRL_EOP                  (1UL << 3)
#define WCN36xx_DXE_CTRL_SIQ                  (1UL << 5)
#define WCN36xx_DXE_CTRL_DIQ                  (1UL << 6)
#define WCN36xx_DXE_CTRL_PDU_REL              (1UL << 8)
#define WCN36xx_DXE_CTRL_BTHLD_SEL(x)         ((ULONG)(x) << 9)
#define WCN36xx_DXE_CTRL_PRIO(x)              ((ULONG)(x) << 13)
#define WCN36xx_DXE_CTRL_INT                  (1UL << 17)
#define WCN36xx_DXE_CTRL_SWAP                 (1UL << 20)
#define WCN36xx_DXE_CTRL_ENDIANNESS           (1UL << 21)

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
#define TX_LOW_DESC_NUM             128UL
#define TX_HIGH_DESC_NUM            16UL
#define RX_BUF_STRIDE               4096UL
#define TX_BD_STRIDE                128UL
#define TX_BUF_STRIDE               2048UL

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
    ULONG Mhz, BandCenterFreq1, BandCenterFreq2, ChannelInfo, RegInfo1, RegInfo2;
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
    UCHAR ChannelNumber, LocalPowerConstraint;
    ULONG SecondaryChannelOffset;
    UCHAR TxMgmtPower, MaxTxPower, SelfStaMac[6], Bssid[6];
} HAL_SWITCH_CHANNEL_REQ;

typedef struct _HAL_SET_LINK_ST_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR Bssid[6];
    ULONG State;
    UCHAR SelfMac[6];
} HAL_SET_LINK_ST_REQ;

typedef struct _HAL_JOIN_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR Bssid[6], Channel, SelfStaMac[6], LocalPowerConstraint;
    ULONG SecondaryChannelOffset, LinkState;
    CHAR  MaxTxPower;
} HAL_JOIN_REQ;

typedef struct _HAL_DELETE_BSS_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR BssIndex;
} HAL_DELETE_BSS_REQ;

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
    UCHAR  Id, Unicast;
    ULONG  Direction;
    UCHAR  Rsc[16];
    UCHAR  PaeRole;
    USHORT Length;
    UCHAR  Key[32];
} HAL_KEYS;

typedef struct _HAL_SET_STA_KEY_PARAMS {
    USHORT   StaIndex;
    ULONG    EncType, WepType;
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
    ULONG  OpRateMode;
    USHORT DsssRates[4], OfdmRates[8], LegacyRates[3], Reserved;
    ULONG  EnhancedRateBitmap;
    UCHAR  SupportedMcsSet[16];
    USHORT RxHighestDataRate, VhtRxMcsMap, VhtRxHighestDataRate, VhtTxMcsMap, VhtTxHighestDataRate;
} HAL_SUPPORTED_RATES_V1;

typedef struct _HAL_CONFIG_STA_PARAMS_V1 {
    UCHAR  Bssid[6];
    USHORT Aid;
    UCHAR  Type, ShortPreambleSupported, Mac[6];
    USHORT ListenInterval;
    UCHAR  WmmEnabled, HtCapable, TxChannelWidthSet, RifsMode, LsigTxopProtection;
    UCHAR  MaxAmpduSize, MaxAmpduDensity, MaxAmsduSize, Sgi40Mhz, Sgi20Mhz, Rmf;
    ULONG  EncryptType;
    UCHAR  Action, Uapsd, MaxSpLen, GreenFieldCapable;
    ULONG  MimoPs;
    UCHAR  DelayedBaSupport, MaxAmpduDuration, DsssCckMode40Mhz;
    UCHAR  StaIndex, BssidIndex, P2p, LdpcVhtFlags;
    HAL_SUPPORTED_RATES_V1 SupportedRates;
    UCHAR  VhtCapable, VhtTxChannelWidthSet;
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
    UCHAR  Bssid[6], SelfMacAddr[6];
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
    UCHAR  Persona, SpectrumMgtEnable;
    CHAR   TxMgmtPower, MaxTxPower;
    HAL_CONFIG_STA_PARAMS_V1 Sta;
    UCHAR  VhtCapable, VhtTxChannelWidthSet;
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
    PUCHAR            BdBufs;
    ULONG             BdBufsPhys;
    ULONG             Count;
    ULONG             Head;
} DXE_RING;

typedef struct _BSS_ENTRY {
    BOOLEAN   Valid;
    UCHAR     Bssid[6];
    UCHAR     Ssid[32];
    UCHAR     SsidLen;
    UCHAR     Channel;
    CHAR      Rssi;
    USHORT    CapInfo;
    USHORT    BeaconPeriod;
    ULONGLONG Timestamp;
    BOOLEAN   HasRsn;
    BOOLEAN   HasWpa;
    UCHAR     RsnGroupCipher;  // 2=TKIP, 4=CCMP
    UCHAR     WpaGroupCipher;  // 2=TKIP, 4=CCMP
    ULONG     IeLen;
    UCHAR     Ie[MAX_BSS_IE_BYTES];
} BSS_ENTRY;

typedef struct _HELD_RX_FRAME {
    ULONG Len;
    CHAR  Rssi;
    UCHAR Data[MAX_DOT11_FRAME];
} HELD_RX_FRAME;

typedef struct _RX_PKT_BLOCK {
    DOT11_EXTSTA_RECV_CONTEXT RecvCtx;
    UCHAR                     Frame[1];
} RX_PKT_BLOCK;

typedef struct _SANTONI_WIFI_ADAPTER {
    NDIS_HANDLE    MiniportHandle;
    NDIS_HANDLE    NblPool;

    // Hardware MMIO & SMD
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

    ULONG          Stage;       // 0=init, 1=smd, 2=nv, 3=hal_start, 4=dxe_ready
    ULONG          LastError;
    ULONG          HalMask;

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
    BOOLEAN        PtkInstalled;
    BOOLEAN        GtkSaved;
    UCHAR          SavedGtkKeyId;
    ULONG          SavedGtkEncType;
    UCHAR          SavedGtkLen;
    UCHAR          SavedGtk[32];

    USHORT         TxSeqNum;
    ULONG          TxWq;

    // Auth / Assoc wait events
    KEVENT         AuthEvent;
    USHORT         AuthStatus;
    BOOLEAN        WaitingAuth;

    KEVENT         AssocEvent;
    USHORT         AssocStatus;
    USHORT         AssocAid;
    ULONG          AssocRespBodyLen;
    UCHAR          AssocRespBody[256];
    BOOLEAN        WaitingAssoc;

    // Native 802.11 ExtSTA State
    ULONG                  OpMode;
    BOOLEAN                RadioOn;
    ULONG                  CurPhyId;
    ULONG                  AutoConfig;
    BOOLEAN                ExcludeUnencrypted;
    DOT11_BSS_TYPE         DesiredBssType;
    ULONG                  DefaultKeyId;
    DOT11_AUTH_ALGORITHM   AuthAlgo;
    DOT11_CIPHER_ALGORITHM UcastCipher;
    DOT11_CIPHER_ALGORITHM McastCipher;
    DOT11_CIPHER_ALGORITHM McastCiphers[8];
    ULONG                  McastCipherCount;

    UCHAR                  DesiredSsid[32];
    ULONG                  DesiredSsidLen;
    UCHAR                  DesiredBssids[8][6];
    ULONG                  DesiredBssidCount;
    UCHAR                  ExcludedMacs[4][6];
    ULONG                  ExcludedMacCount;

    // Connected Link State
    BOOLEAN                Connected;
    UCHAR                  CurBssid[6];
    UCHAR                  CurSsid[32];
    UCHAR                  CurSsidLen;
    UCHAR                  CurChannel;
    CHAR                   CurRssi;
    USHORT                 AssocId;

    // Scan BSS Cache
    KSPIN_LOCK             BssLock;
    BOOLEAN                Scanning;
    UCHAR                  ScanChannel;
    ULONG                  BssCount;
    BSS_ENTRY              BssList[MAX_BSS_ENTRIES];

    // Held RX Data queue during association (captures early EAPOL M1 before ASSOC_COMPLETION)
    volatile LONG          HoldRxData;
    KSPIN_LOCK             HeldRxLock;
    HELD_RX_FRAME          HeldRxQ[HELD_RX_QUEUE_SIZE];
    ULONG                  HeldRxHead;
    ULONG                  HeldRxTail;

    // NDIS state & counters
    ULONG                  PacketFilter;
    ULONG                  Lookahead;
    BOOLEAN                Paused;
    volatile LONG          OutstandingRxNbls;
    ULONGLONG              TxOk;
    ULONGLONG              RxOk;
    ULONGLONG              TxBytes;
    ULONGLONG              RxBytes;
    ULONG                  TxDrop;
    ULONG                  EapolTxCnt;
    ULONG                  EapolRxCnt;
    ULONG                  ScanCnt;
    ULONG                  ConnCnt;

    // Background polling thread
    BOOLEAN                StopThread;
    PETHREAD               PollThreadObj;
    ULONGLONG              LastTxActivityTime;
    ULONGLONG              LastActiveTime;
    ULONGLONG              LastMissedBeaconTime;
    ULONG                  MissedBeaconStreak;
} SANTONI_WIFI_ADAPTER, *PSANTONI_WIFI_ADAPTER;

static NDIS_HANDLE gMiniportDriverHandle = NULL;

static const struct { USHORT Id; ULONG Val; } gWcn3620CfgVals[] = {
    { 1, 1 }, { 2, 1 }, { 3, 0 }, { 4, 785 }, { 5, 5 }, { 6, 1 }, { 7, 0 }, { 8, 3 },
    { 9, 6000 }, { 10, 64 }, { 11, 2347 }, { 12, 15 }, { 13, 15 }, { 14, 8000 },
    { 15, 5 }, { 16, 10 }, { 17, 15 }, { 18, 0 }, { 19, 4 }, { 20, 0 }, { 21, 0 },
    { 22, 5 }, { 23, 1 }, { 24, 5 }, { 26, 5 }, { 27, 40 }, { 28, 200 }, { 29, 0 },
    { 30, 1 }, { 31, 20 }, { 32, 10 }, { 33, 30000 }, { 34, 0 }, { 40, 128 },
    { 41, 2560 }, { 57, 0 }, { 64, 1 }, { 75, 1 },
    // Balanced BT + WLAN Smart Coexistence
    { 76, 0 },
    { 86, 30000 }, { 87, 30000 },
    { 90, 60000 }, { 91, 60000 },
    { 92, 40000 }, { 93, 60000 },
    { 98, 10 }, { 99, 0 }, { 100, 0 }, { 210, 133 }, { 215, 1000 },
    { 226, 0 } // ENABLE_POWERSAVE_OFFLOAD = 0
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
    OID_GEN_STATISTICS,
    OID_GEN_LINK_STATE,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,
    OID_DOT11_MAC_ADDRESS,
    OID_DOT11_CURRENT_ADDRESS,
    OID_DOT11_OPERATION_MODE_CAPABILITY,
    OID_DOT11_CURRENT_OPERATION_MODE,
    OID_DOT11_NIC_POWER_STATE,
    OID_DOT11_HARDWARE_PHY_STATE,
    OID_DOT11_CURRENT_PHY_ID,
    OID_DOT11_SUPPORTED_PHY_TYPES,
    OID_DOT11_DESIRED_PHY_LIST,
    OID_DOT11_ACTIVE_PHY_LIST,
    OID_DOT11_ENUM_BSS_LIST,
    OID_DOT11_FLUSH_BSS_LIST,
    OID_DOT11_SCAN_REQUEST,
    OID_DOT11_CONNECT_REQUEST,
    OID_DOT11_DISCONNECT_REQUEST,
    OID_DOT11_RESET_REQUEST,
    OID_DOT11_AUTO_CONFIG_ENABLED,
    OID_DOT11_EXCLUDE_UNENCRYPTED,
    OID_DOT11_DESIRED_BSS_TYPE,
    OID_DOT11_DESIRED_SSID_LIST,
    OID_DOT11_DESIRED_BSSID_LIST,
    OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST,
    OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM,
    OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM,
    OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM,
    OID_DOT11_SUPPORTED_UNICAST_ALGORITHM_PAIR,
    OID_DOT11_SUPPORTED_MULTICAST_ALGORITHM_PAIR,
    OID_DOT11_CIPHER_DEFAULT_KEY_ID,
    OID_DOT11_CIPHER_DEFAULT_KEY,
    OID_DOT11_CIPHER_KEY_MAPPING_KEY,
    OID_DOT11_EXTSTA_CAPABILITY,
    OID_DOT11_ENUM_ASSOCIATION_INFO,
    OID_DOT11_STATISTICS,
    OID_DOT11_UNICAST_USE_GROUP_ENABLED,
    OID_DOT11_CURRENT_CHANNEL,
    OID_DOT11_MPDU_MAX_LENGTH,
    OID_DOT11_SUPPORTED_POWER_LEVELS,
    OID_DOT11_CURRENT_TX_POWER_LEVEL,
    OID_DOT11_OPERATIONAL_RATE_SET,
    OID_DOT11_DATA_RATE_MAPPING_TABLE,
    OID_DOT11_RECV_SENSITIVITY_LIST,
    OID_DOT11_WME_IMPLEMENTED,
    OID_DOT11_POWER_MGMT_REQUEST,
    OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD,
    OID_DOT11_HIDDEN_NETWORK_ENABLED,
    OID_DOT11_SAFE_MODE_ENABLED,
    OID_DOT11_MEDIA_STREAMING_ENABLED,
    OID_DOT11_PMKID_LIST,
    OID_DOT11_PRIVACY_EXEMPTION_LIST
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

static ULONG ChannelToFreqMhz(UCHAR Ch)
{
    if (Ch >= 1 && Ch <= 13) return 2407UL + (ULONG)Ch * 5UL;
    if (Ch == 14) return 2484UL;
    return 2437UL;
}

static ULONG RssiToLinkQuality(CHAR Rssi)
{
    if (Rssi >= -50) return 100UL;
    if (Rssi <= -95) return 10UL;
    return (ULONG)(10L + ((LONG)Rssi + 95L) * 2L);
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
// WCN3620 HAL Operations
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
    if (!NT_SUCCESS(St)) { A->LastError = 101; return FALSE; }

    St = ZwQueryInformationFile(FileHandle, &IoStatus, &FileInfo, sizeof(FileInfo), FileStandardInformation);
    ULONG FileSize = (NT_SUCCESS(St) && FileInfo.EndOfFile.QuadPart > 4 && FileInfo.EndOfFile.QuadPart <= 131072)
                       ? FileInfo.EndOfFile.LowPart : 0;
    if (FileSize == 0) { ZwClose(FileHandle); A->LastError = 102; return FALSE; }

    PUCHAR NvBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, FileSize, SANTONI_WIFI_TAG);
    if (!NvBuf) { ZwClose(FileHandle); A->LastError = 103; return FALSE; }

    St = ZwReadFile(FileHandle, NULL, NULL, NULL, &IoStatus, NvBuf, FileSize, NULL, NULL);
    ZwClose(FileHandle);
    if (!NT_SUCCESS(St) || IoStatus.Information < 8) {
        ExFreePoolWithTag(NvBuf, SANTONI_WIFI_TAG); A->LastError = 104; return FALSE;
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
            A->LastError = 105;
            Ok = FALSE;
            break;
        }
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
        A->LastError = 201; return FALSE;
    }
    HAL_START_RSP *Rsp = (HAL_START_RSP *)A->HalBuf;
    if (Rsp->Status != 0) { A->LastError = 202; return FALSE; }
    return TRUE;
}

static BOOLEAN WcnHalFeatureCapsExchange(PSANTONI_WIFI_ADAPTER A)
{
    HAL_FEAT_CAPS_MSG *Req = (HAL_FEAT_CAPS_MSG *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType = WCN36XX_HAL_FEATURE_CAPS_EXCHANGE_REQ;
    Req->Hdr.Len     = sizeof(*Req);
    Req->FeatCaps[0] = (1UL << 1);
    ULONG RspLen = 0;
    BOOLEAN Ok = HalSendAndWait(A, sizeof(*Req), &RspLen);
    if (Ok) A->HalMask |= (1UL << 0);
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
        Req->Channels[i].ChannelInfo     = 1UL;
        Req->Channels[i].RegInfo1        = (6UL) | (20UL << 8) | (20UL << 16);
        Req->Channels[i].RegInfo2        = 6UL;
    }
    ULONG RspLen = 0;
    BOOLEAN Ok = (HalSendAndWait(A, sizeof(*Req), &RspLen) && RspLen >= sizeof(HAL_MSG_HDR) + 4 &&
                  *(ULONG *)(A->HalBuf + sizeof(HAL_MSG_HDR)) == 0);
    if (Ok) A->HalMask |= (1UL << 1);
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
    Req->Reason      = 2;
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
    if (!HalSendAndWait(A, sizeof(*Req), &RspLen) || RspLen < sizeof(HAL_ADD_STA_SELF_RSP)) return FALSE;
    HAL_ADD_STA_SELF_RSP *Rsp = (HAL_ADD_STA_SELF_RSP *)A->HalBuf;
    if (Rsp->Status != 0) return FALSE;
    A->SelfStaIndex   = Rsp->SelfStaIndex;
    A->SelfDpuDescIdx = Rsp->DpuIndex;
    A->SelfDpuSign    = Rsp->DpuSignature;
    A->HalMask       |= (1UL << 2);
    return TRUE;
}

static BOOLEAN WcnHalSwitchChannel(PSANTONI_WIFI_ADAPTER A, UCHAR Ch)
{
    HAL_SWITCH_CHANNEL_REQ *Req = (HAL_SWITCH_CHANNEL_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType   = WCN36XX_HAL_CH_SWITCH_REQ;
    Req->Hdr.Len       = sizeof(*Req);
    Req->ChannelNumber = Ch;
    Req->TxMgmtPower   = 0xBF;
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
    S->Type                   = 0;
    S->ShortPreambleSupported = 1;
    S->ListenInterval         = 10;
    S->WmmEnabled             = 0;
    S->HtCapable              = 0; // 11b/g rock-solid compatibility (54 Mbps)
    S->EncryptType            = A->EncryptType;
    S->Action                 = 0;
    S->MimoPs                 = 3;
    S->StaIndex               = A->SelfStaIndex;
    S->BssidIndex             = A->BssIndex;

    S->SupportedRates.OpRateMode   = 2; // 11G
    S->SupportedRates.DsssRates[0] = 2;
    S->SupportedRates.DsssRates[1] = 4;
    S->SupportedRates.DsssRates[2] = 11;
    S->SupportedRates.DsssRates[3] = 22;
    S->SupportedRates.OfdmRates[0] = 12;
    S->SupportedRates.OfdmRates[1] = 18;
    S->SupportedRates.OfdmRates[2] = 24;
    S->SupportedRates.OfdmRates[3] = 36;
    S->SupportedRates.OfdmRates[4] = 48;
    S->SupportedRates.OfdmRates[5] = 72;
    S->SupportedRates.OfdmRates[6] = 96;
    S->SupportedRates.OfdmRates[7] = 108;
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
    B->BssType                = 0;
    B->OperMode               = 1;
    B->NwType                 = 2;
    B->ShortSlotTimeSupported = 1;
    B->BeaconInterval         = 100;
    B->DtimPeriod             = 1;
    B->OperChannel            = Ch;
    B->Ssid.Length            = (SsidLen > 32) ? 32 : SsidLen;
    if (B->Ssid.Length > 0) RtlCopyMemory(B->Ssid.Ssid, Ssid, B->Ssid.Length);
    B->Action                 = Update ? 1 : 0;
    B->Persona                = 0;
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

static BOOLEAN WcnHalSetStaKey(PSANTONI_WIFI_ADAPTER A, ULONG EncType, const UCHAR *Key, UCHAR KeyLen)
{
    HAL_SET_STA_KEY_REQ *Req = (HAL_SET_STA_KEY_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType             = WCN36XX_HAL_SET_STAKEY_REQ;
    Req->Hdr.Len                 = sizeof(*Req);
    Req->Params.StaIndex         = A->BssStaIndex;
    Req->Params.EncType          = EncType;
    Req->Params.Key[0].Id        = 0;
    Req->Params.Key[0].Unicast   = 1;
    Req->Params.Key[0].Direction = WCN36XX_HAL_TX_RX;
    Req->Params.Key[0].PaeRole   = 0;
    Req->Params.Key[0].Length    = (KeyLen > 32) ? 32 : KeyLen;
    if (EncType == WCN36XX_HAL_ED_TKIP && Req->Params.Key[0].Length == 32) {
        RtlCopyMemory(Req->Params.Key[0].Key, Key, 16);
        RtlCopyMemory(Req->Params.Key[0].Key + 16, Key + 24, 8);
        RtlCopyMemory(Req->Params.Key[0].Key + 24, Key + 16, 8);
    } else {
        RtlCopyMemory(Req->Params.Key[0].Key, Key, Req->Params.Key[0].Length);
    }
    Req->Params.SingleTidRc      = 1;

    ULONG RspLen = 0;
    if (!HalSendAndWait(A, sizeof(*Req), &RspLen) || RspLen < sizeof(HAL_MSG_HDR) + 4) return FALSE;
    return (*(ULONG *)(A->HalBuf + sizeof(HAL_MSG_HDR)) == 0);
}

static BOOLEAN WcnHalSetBssKey(PSANTONI_WIFI_ADAPTER A, UCHAR KeyId, ULONG EncType, const UCHAR *Key, UCHAR KeyLen)
{
    if (A->BssIndex == WCN36XX_HAL_BSS_INVALID_IDX) return FALSE;
    HAL_SET_BSS_KEY_REQ *Req = (HAL_SET_BSS_KEY_REQ *)A->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType        = WCN36XX_HAL_SET_BSSKEY_REQ;
    Req->Hdr.Len            = sizeof(*Req);
    Req->BssIdx             = A->BssIndex;
    Req->EncType            = EncType;
    Req->NumKeys            = 1;
    Req->Keys[0].Id         = KeyId;
    Req->Keys[0].Unicast    = 0;
    Req->Keys[0].Direction  = WCN36XX_HAL_RX_ONLY;
    Req->Keys[0].PaeRole    = 0;
    Req->Keys[0].Length     = (KeyLen > 32) ? 32 : KeyLen;
    if (EncType == WCN36XX_HAL_ED_TKIP && Req->Keys[0].Length == 32) {
        // WCN3620 expects TKIP key as: TK(16) + RX_MIC(8) + TX_MIC(8)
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
    ULONG DxeCsr = Rd32(A->DxeBase, WCN36XX_DXE_REG_CSR_RESET);
    ULONG CcuInt = Rd32(A->CcuBase, WCN36XX_CCU_DXE_INT_SELECT_PRONTO);
    if (DxeCsr == 0xBAADBAADUL || CcuInt == 0xBAADBAADUL) {
        A->LastError = 301; return FALSE;
    }

    A->TxWq = WCN36XX_DXE_WQ_TX_PRONTO_V2;

    if (!InitDxeRing(&A->TxLow,  TX_LOW_DESC_NUM,  FALSE, WCN36XX_DXE_CTRL_TX_L, A->TxWq) ||
        !InitDxeRing(&A->TxHigh, TX_HIGH_DESC_NUM, FALSE, WCN36XX_DXE_CTRL_TX_H, A->TxWq) ||
        !InitDxeRing(&A->RxLow,  RX_LOW_DESC_NUM,  TRUE,  WCN36XX_DXE_CTRL_RX_L, WCN36XX_DXE_WQ_RX_L) ||
        !InitDxeRing(&A->RxHigh, RX_HIGH_DESC_NUM, TRUE,  WCN36XX_DXE_CTRL_RX_H, WCN36XX_DXE_WQ_RX_H))
    {
        A->LastError = 302; return FALSE;
    }

    Wr32(A->DxeBase, WCN36XX_DXE_REG_CSR_RESET, WCN36XX_DXE_REG_RESET);

    ULONG IntSel = ((WCN36XX_INT_MASK_CHAN_RX_H | WCN36XX_INT_MASK_CHAN_RX_L) << 16) |
                   WCN36XX_INT_MASK_CHAN_TX_L | WCN36XX_INT_MASK_CHAN_TX_H;
    Wr32(A->CcuBase, WCN36XX_CCU_DXE_INT_SELECT_PRONTO, IntSel);

    Wr32(A->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->TxLow.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->TxWq);
    (void)Rd32(A->DxeBase, WCN36XX_DXE_REG_CH_EN);

    Wr32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->TxHigh.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->TxWq);
    (void)Rd32(A->DxeBase, WCN36XX_DXE_REG_CH_EN);

    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_NEXT_DESC_OFF, A->RxLow.DescsPhys);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_SRC_ADDR_OFF,  WCN36XX_DXE_WQ_RX_L);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_DEST_ADDR_OFF, A->RxLow.Descs[0].PhyNextL);
    Wr32(A->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET, WCN36XX_DXE_CH_DEFAULT_CTL_RX_L);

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
    if (A->Stage < 4 || FrameLen < 24 || FrameLen > TX_BUF_STRIDE) return FALSE;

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

    Bd[0] = (DpuNe << 3) | (TxComp << 5) | (Ub << 7) | (((ULONG)DpuSig & 7UL) << 21) | (WCN36XX_BMU_WQ_TX << 24);
    Bd[3] = ((40UL + 24UL) << 7) | (40UL << 16) | (24UL << 24);
    Bd[4] = (Tid << 8) | (WCN36XX_TXBD_SSN_FILL_DPU_NON_QOS << 12) | (FrameLen << 16);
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
// Native 802.11 Indications & BSS Helpers
// ============================================================================

static VOID IndicateNdisLinkState(PSANTONI_WIFI_ADAPTER A, BOOLEAN Connected)
{
    if (!A->MiniportHandle) return;
    NDIS_LINK_STATE Link;
    NdisZeroMemory(&Link, sizeof(Link));
    Link.Header.Type       = NDIS_OBJECT_TYPE_DEFAULT;
    Link.Header.Revision   = NDIS_LINK_STATE_REVISION_1;
    Link.Header.Size       = NDIS_SIZEOF_LINK_STATE_REVISION_1;
    Link.MediaConnectState = Connected ? MediaConnectStateConnected : MediaConnectStateDisconnected;
    Link.MediaDuplexState  = MediaDuplexStateHalf;
    Link.XmitLinkSpeed     = Connected ? SANTONI_LINK_SPEED : NDIS_LINK_SPEED_UNKNOWN;
    Link.RcvLinkSpeed      = Connected ? SANTONI_LINK_SPEED : NDIS_LINK_SPEED_UNKNOWN;

    NDIS_STATUS_INDICATION Ind;
    NdisZeroMemory(&Ind, sizeof(Ind));
    Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
    Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    Ind.SourceHandle     = A->MiniportHandle;
    Ind.StatusCode       = NDIS_STATUS_LINK_STATE;
    Ind.StatusBuffer     = &Link;
    Ind.StatusBufferSize = sizeof(Link);
    NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
}

typedef struct _LINK_QUALITY_BUF {
    DOT11_LINK_QUALITY_PARAMETERS Params;
    DOT11_LINK_QUALITY_ENTRY      Entry;
} LINK_QUALITY_BUF;

static VOID IndicateLinkQuality(PSANTONI_WIFI_ADAPTER A)
{
    if (!A->MiniportHandle || !A->Connected) return;
    LINK_QUALITY_BUF Buf;
    RtlZeroMemory(&Buf, sizeof(Buf));
    Buf.Params.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
    Buf.Params.Header.Revision = DOT11_LINK_QUALITY_PARAMETERS_REVISION_1;
    Buf.Params.Header.Size     = sizeof(DOT11_LINK_QUALITY_PARAMETERS);
    Buf.Params.uLinkQualityListSize   = 1;
    Buf.Params.uLinkQualityListOffset = FIELD_OFFSET(LINK_QUALITY_BUF, Entry);
    RtlCopyMemory(Buf.Entry.PeerMacAddr, A->CurBssid, 6);
    Buf.Entry.ucLinkQuality = (UCHAR)RssiToLinkQuality(A->CurRssi);

    NDIS_STATUS_INDICATION Ind;
    NdisZeroMemory(&Ind, sizeof(Ind));
    Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
    Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    Ind.SourceHandle     = A->MiniportHandle;
    Ind.StatusCode       = NDIS_STATUS_DOT11_LINK_QUALITY;
    Ind.StatusBuffer     = &Buf;
    Ind.StatusBufferSize = sizeof(Buf);
    NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
}

static VOID IndicateDisassociation(PSANTONI_WIFI_ADAPTER A, const UCHAR *Bssid, ULONG Reason)
{
    if (!A->MiniportHandle) return;
    IndicateNdisLinkState(A, FALSE);

    DOT11_DISASSOCIATION_PARAMETERS Dp;
    RtlZeroMemory(&Dp, sizeof(Dp));
    Dp.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
    Dp.Header.Revision = DOT11_DISASSOCIATION_PARAMETERS_REVISION_1;
    Dp.Header.Size     = sizeof(Dp);
    RtlCopyMemory(Dp.MacAddr, Bssid, 6);
    Dp.uReason         = Reason;

    NDIS_STATUS_INDICATION Ind;
    NdisZeroMemory(&Ind, sizeof(Ind));
    Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
    Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    Ind.SourceHandle     = A->MiniportHandle;
    Ind.StatusCode       = NDIS_STATUS_DOT11_DISASSOCIATION;
    Ind.StatusBuffer     = &Dp;
    Ind.StatusBufferSize = sizeof(Dp);
    NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
}

static ULONG WholeIesLen(const UCHAR *Ies, ULONG Len, ULONG MaxBytes)
{
    ULONG Limit = (Len < MaxBytes) ? Len : MaxBytes;
    ULONG Pos = 0;
    while (Pos + 2 <= Limit) {
        ULONG TLen = (ULONG)Ies[Pos + 1];
        if (Pos + 2 + TLen > Limit) break;
        Pos += 2 + TLen;
    }
    return Pos;
}

static VOID RecordBeacon(PSANTONI_WIFI_ADAPTER A, const UCHAR *Frame, ULONG Len, UCHAR DefChan, CHAR Rssi)
{
    if (Len < 38) return;
    const UCHAR *Bssid = Frame + 16;

    ULONGLONG Ts = 0;
    RtlCopyMemory(&Ts, Frame + 24, 8);
    USHORT BeaconPeriod = (USHORT)Frame[32] | ((USHORT)Frame[33] << 8);
    USHORT CapInfo      = (USHORT)Frame[34] | ((USHORT)Frame[35] << 8);

    const UCHAR *RawIes = Frame + 36;
    ULONG RawIeLen = WholeIesLen(RawIes, Len - 36, MAX_BSS_IE_BYTES);

    UCHAR Ssid[32];
    UCHAR SsidLen = 0;
    UCHAR Chan = DefChan;
    BOOLEAN HasRsn = FALSE, HasWpa = FALSE;
    UCHAR RsnGrp = 4, WpaGrp = 2;
    RtlZeroMemory(Ssid, sizeof(Ssid));

    ULONG Pos = 0;
    while (Pos + 2 <= RawIeLen) {
        UCHAR Tag  = RawIes[Pos];
        UCHAR TLen = RawIes[Pos + 1];
        Pos += 2;
        if (Pos + TLen > RawIeLen) break;
        if (Tag == 0 && TLen > 0) {
            SsidLen = (TLen > 32) ? 32 : TLen;
            RtlCopyMemory(Ssid, RawIes + Pos, SsidLen);
        } else if (Tag == 3 && TLen == 1 && RawIes[Pos] >= 1 && RawIes[Pos] <= 14) {
            Chan = RawIes[Pos];
        } else if (Tag == 48) {
            HasRsn = TRUE;
            if (TLen >= 6 && RawIes[Pos + 2] == 0x00 && RawIes[Pos + 3] == 0x0F && RawIes[Pos + 4] == 0xAC) {
                RsnGrp = RawIes[Pos + 5];
            }
        } else if (Tag == 221 && TLen >= 10 &&
                   RawIes[Pos] == 0x00 && RawIes[Pos + 1] == 0x50 &&
                   RawIes[Pos + 2] == 0xF2 && RawIes[Pos + 3] == 0x01) {
            HasWpa = TRUE;
            if (RawIes[Pos + 6] == 0x00 && RawIes[Pos + 7] == 0x50 && RawIes[Pos + 8] == 0xF2) {
                WpaGrp = RawIes[Pos + 9];
            }
        }
        Pos += TLen;
    }

    KIRQL OldIrql;
    KeAcquireSpinLock(&A->BssLock, &OldIrql);

    BSS_ENTRY *Slot = NULL;
    for (ULONG i = 0; i < A->BssCount; i++) {
        if (A->BssList[i].Valid && RtlCompareMemory(A->BssList[i].Bssid, Bssid, 6) == 6) {
            Slot = &A->BssList[i];
            break;
        }
    }

    if (!Slot) {
        if (A->BssCount < MAX_BSS_ENTRIES) {
            Slot = &A->BssList[A->BssCount++];
            RtlZeroMemory(Slot, sizeof(*Slot));
            Slot->Valid = TRUE;
            RtlCopyMemory(Slot->Bssid, Bssid, 6);
            Slot->Rssi = -120;
        } else {
            KeReleaseSpinLock(&A->BssLock, OldIrql);
            return;
        }
    }

    BOOLEAN ReplaceIes = (Slot->IeLen == 0) || (SsidLen > 0 && Slot->SsidLen == 0) || (RawIeLen > Slot->IeLen);
    if (Rssi > Slot->Rssi || Slot->Rssi == -120) Slot->Rssi = Rssi;
    Slot->Channel      = Chan;
    Slot->Timestamp    = Ts;
    Slot->BeaconPeriod = BeaconPeriod ? BeaconPeriod : 100;
    Slot->CapInfo      = CapInfo;
    if (HasRsn) { Slot->HasRsn = TRUE; Slot->RsnGroupCipher = RsnGrp; }
    if (HasWpa) { Slot->HasWpa = TRUE; Slot->WpaGroupCipher = WpaGrp; }
    if (SsidLen > 0) {
        Slot->SsidLen = SsidLen;
        RtlCopyMemory(Slot->Ssid, Ssid, SsidLen);
    }
    if (ReplaceIes && RawIeLen > 0) {
        Slot->IeLen = RawIeLen;
        RtlCopyMemory(Slot->Ie, RawIes, RawIeLen);
    }

    KeReleaseSpinLock(&A->BssLock, OldIrql);
}

static VOID IndicateDot11Rx(PSANTONI_WIFI_ADAPTER A, const UCHAR *Dot11Frame, ULONG Dot11Len, CHAR Rssi)
{
    if (!A->MiniportHandle || !A->NblPool || A->Paused || Dot11Len < 32 || Dot11Len > MAX_DOT11_FRAME) return;

    SIZE_T AllocSz = FIELD_OFFSET(RX_PKT_BLOCK, Frame) + Dot11Len;
    RX_PKT_BLOCK *Blk = (RX_PKT_BLOCK *)ExAllocatePoolWithTag(NonPagedPoolNx, AllocSz, SANTONI_WIFI_TAG);
    if (!Blk) return;

    RtlZeroMemory(&Blk->RecvCtx, sizeof(Blk->RecvCtx));
    Blk->RecvCtx.Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
    Blk->RecvCtx.Header.Revision    = DOT11_EXTSTA_RECV_CONTEXT_REVISION_1;
    Blk->RecvCtx.Header.Size        = sizeof(DOT11_EXTSTA_RECV_CONTEXT);
    Blk->RecvCtx.uReceiveFlags      = 0;
    Blk->RecvCtx.uPhyId             = 0;
    Blk->RecvCtx.uChCenterFrequency = ChannelToFreqMhz(A->CurChannel);
    Blk->RecvCtx.lRSSI              = Rssi;
    Blk->RecvCtx.ucDataRate         = 108;

    RtlCopyMemory(Blk->Frame, Dot11Frame, Dot11Len);

    PMDL Mdl = NdisAllocateMdl(A->MiniportHandle, Blk->Frame, Dot11Len);
    if (!Mdl) { ExFreePoolWithTag(Blk, SANTONI_WIFI_TAG); return; }

    PNET_BUFFER_LIST Nbl = NdisAllocateNetBufferAndNetBufferList(A->NblPool, 0, 0, Mdl, 0, Dot11Len);
    if (!Nbl) { NdisFreeMdl(Mdl); ExFreePoolWithTag(Blk, SANTONI_WIFI_TAG); return; }

    Nbl->SourceHandle        = A->MiniportHandle;
    Nbl->MiniportReserved[0] = Blk;
    Nbl->MiniportReserved[1] = Mdl;
    NET_BUFFER_LIST_INFO(Nbl, MediaSpecificInformation) = &Blk->RecvCtx;
    NET_BUFFER_LIST_STATUS(Nbl) = NDIS_STATUS_SUCCESS;

    InterlockedIncrement(&A->OutstandingRxNbls);
    A->RxOk++;
    A->RxBytes += Dot11Len;
    NdisMIndicateReceiveNetBufferLists(A->MiniportHandle, Nbl, NDIS_DEFAULT_PORT_NUMBER, 1, 0);
}

static VOID FlushHeldRxQueue(PSANTONI_WIFI_ADAPTER A)
{
    for (;;) {
        HELD_RX_FRAME Frm;
        BOOLEAN Have = FALSE;
        KIRQL OldIrql;
        KeAcquireSpinLock(&A->HeldRxLock, &OldIrql);
        if (A->HeldRxTail != A->HeldRxHead) {
            Frm = A->HeldRxQ[A->HeldRxTail];
            A->HeldRxTail = (A->HeldRxTail + 1UL) % HELD_RX_QUEUE_SIZE;
            Have = TRUE;
        }
        KeReleaseSpinLock(&A->HeldRxLock, OldIrql);
        if (!Have) break;
        IndicateDot11Rx(A, Frm.Data, Frm.Len, Frm.Rssi);
    }
}

static VOID HandleRx80211Frame(PSANTONI_WIFI_ADAPTER A, const UCHAR *Buf, ULONG HdrOff, ULONG DataOff, ULONG MpduLen, CHAR Rssi)
{
    const UCHAR *Frame = Buf + HdrOff;
    USHORT Fc      = (USHORT)Frame[0] | ((USHORT)Frame[1] << 8);
    UCHAR  Type    = (UCHAR)((Fc >> 2) & 0x03U);
    UCHAR  Subtype = (UCHAR)((Fc >> 4) & 0x0FU);

    if (Type == 0) { // Management
        if (Subtype == 8 || Subtype == 5) { // Beacon or ProbeResp
            if (A->Scanning) {
                RecordBeacon(A, Frame, MpduLen, A->ScanChannel, Rssi);
            }
            if (A->Connected && RtlCompareMemory(Frame + 16, A->CurBssid, 6) == 6) {
                A->CurRssi = Rssi;
            }
        } else if ((Subtype == 10 || Subtype == 12) && A->Connected) {
            // Disassociation (10) or Deauthentication (12) from our AP
            if (RtlCompareMemory(Frame + 4, A->SelfMac, 6) == 6 &&
                RtlCompareMemory(Frame + 16, A->CurBssid, 6) == 6) {
                UCHAR OldBssid[6];
                RtlCopyMemory(OldBssid, A->CurBssid, 6);
                A->Connected     = FALSE;
                A->DataEncrypted = FALSE;
                A->PtkInstalled  = FALSE;
                IndicateDisassociation(A, OldBssid, DOT11_DISASSOC_REASON_PEER_UNREACHABLE);
            }
        } else if (Subtype == 11 && A->WaitingAuth && MpduLen >= 30) {
            if (RtlCompareMemory(Frame + 4, A->SelfMac, 6) == 6 &&
                RtlCompareMemory(Frame + 16, A->CurBssid, 6) == 6) {
                USHORT Seq    = (USHORT)Frame[26] | ((USHORT)Frame[27] << 8);
                USHORT Status = (USHORT)Frame[28] | ((USHORT)Frame[29] << 8);
                if (Seq == 2) {
                    A->AuthStatus  = Status;
                    A->WaitingAuth = FALSE;
                    KeSetEvent(&A->AuthEvent, IO_NO_INCREMENT, FALSE);
                }
            }
        } else if (Subtype == 1 && A->WaitingAssoc && MpduLen >= 30) {
            if (RtlCompareMemory(Frame + 4, A->SelfMac, 6) == 6 &&
                RtlCompareMemory(Frame + 16, A->CurBssid, 6) == 6) {
                USHORT Status = (USHORT)Frame[26] | ((USHORT)Frame[27] << 8);
                USHORT Aid    = ((USHORT)Frame[28] | ((USHORT)Frame[29] << 8)) & 0x3FFFU;
                ULONG BodyLen = MpduLen - 24;
                if (BodyLen > sizeof(A->AssocRespBody)) BodyLen = sizeof(A->AssocRespBody);
                RtlCopyMemory(A->AssocRespBody, Frame + 24, BodyLen);
                A->AssocRespBodyLen = BodyLen;
                A->AssocStatus      = Status;
                A->AssocAid         = Aid;
                A->WaitingAssoc     = FALSE;
                KeSetEvent(&A->AssocEvent, IO_NO_INCREMENT, FALSE);
            }
        }
    } else if (Type == 2 && (A->Connected || InterlockedCompareExchange(&A->HoldRxData, 0, 0) != 0)) {
        if ((Subtype & 0x04U) != 0) return; // Ignore Null / QoS-Null
        if ((Fc & 0x0300U) != 0x0200U) return; // Must be FromDS=1, ToDS=0
        if (RtlCompareMemory(Frame + 10, A->CurBssid, 6) != 6) return;

        ULONG HdrLen = (Subtype & 0x08U) ? 26UL : 24UL;
        ULONG PayOff = (DataOff >= HdrOff + HdrLen && DataOff < HdrOff + MpduLen) ? DataOff : (HdrOff + HdrLen);
        if (PayOff + 8 > HdrOff + MpduLen) return;

        const UCHAR *Llc = Buf + PayOff;
        ULONG LlcLen = (HdrOff + MpduLen) - PayOff;
        if (24 + LlcLen > MAX_DOT11_FRAME) return;

        // Only forward valid LLC/SNAP frames (excludes garbage or undecrypted frames)
        if (!(Llc[0] == 0xAA && Llc[1] == 0xAA && Llc[2] == 0x03 &&
              Llc[3] == 0x00 && Llc[4] == 0x00 && Llc[5] == 0x00)) {
            return;
        }
        USHORT EtherType = ((USHORT)Llc[6] << 8) | (USHORT)Llc[7];
        if (EtherType == 0x888EU) A->EapolRxCnt++;

        // Build clean 24-byte non-QoS decrypted 802.11 Data frame for nwifi.sys
        UCHAR Clean[MAX_DOT11_FRAME];
        Clean[0] = 0x08; // Data (non-QoS)
        Clean[1] = 0x02; // FromDS=1, Protected=0 (WCN3620 already hardware-decrypted)
        Clean[2] = 0x00;
        Clean[3] = 0x00;
        RtlCopyMemory(Clean + 4,  Frame + 4,  6); // Addr1 = DA
        RtlCopyMemory(Clean + 10, Frame + 10, 6); // Addr2 = BSSID
        RtlCopyMemory(Clean + 16, Frame + 16, 6); // Addr3 = SA
        Clean[22] = Frame[22];
        Clean[23] = Frame[23];
        RtlCopyMemory(Clean + 24, Llc, LlcLen);
        ULONG CleanLen = 24 + LlcLen;

        if (InterlockedCompareExchange(&A->HoldRxData, 0, 0) != 0) {
            KIRQL OldIrql;
            KeAcquireSpinLock(&A->HeldRxLock, &OldIrql);
            ULONG NextHead = (A->HeldRxHead + 1UL) % HELD_RX_QUEUE_SIZE;
            if (NextHead != A->HeldRxTail) {
                A->HeldRxQ[A->HeldRxHead].Len  = CleanLen;
                A->HeldRxQ[A->HeldRxHead].Rssi = Rssi;
                RtlCopyMemory(A->HeldRxQ[A->HeldRxHead].Data, Clean, CleanLen);
                A->HeldRxHead = NextHead;
            }
            KeReleaseSpinLock(&A->HeldRxLock, OldIrql);
        } else {
            IndicateDot11Rx(A, Clean, CleanLen, Rssi);
        }
    }
}

static BOOLEAN PollDxeRxRing(PSANTONI_WIFI_ADAPTER A, DXE_RING *Ring, ULONG RearmCtrl, ULONG ChMask, ULONG StatusReg)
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
    return (Reaped > 0);
}

static VOID SendKeepAliveNullFrame(PSANTONI_WIFI_ADAPTER A);

static VOID DrainWlanCtrlIndications(PSANTONI_WIFI_ADAPTER A)
{
    if (!ExTryToAcquireFastMutex(&A->OpMutex)) return;
    UCHAR IndBuf[512];
    ULONG IndLen = 0;
    for (ULONG n = 0; n < 8; n++) {
        if (!SmdReadPacket(A, &A->WlanCtrl, IndBuf, sizeof(IndBuf), &IndLen)) break;
        if (IndLen >= sizeof(HAL_MSG_HDR)) {
            USHORT MsgType = ((HAL_MSG_HDR *)IndBuf)->MsgType;
            if (MsgType == WCN36XX_HAL_DEL_STA_CTX_IND && A->Connected) {
                UCHAR OldBssid[6];
                RtlCopyMemory(OldBssid, A->CurBssid, 6);
                A->Connected     = FALSE;
                A->DataEncrypted = FALSE;
                A->PtkInstalled  = FALSE;
                IndicateDisassociation(A, OldBssid, DOT11_DISASSOC_REASON_PEER_UNREACHABLE);
            } else if (MsgType == WCN36XX_HAL_MISSED_BEACON_IND && A->Connected && !A->Scanning) {
                // Single MISSED_BEACON_IND can happen during BT+Wi-Fi coex or right after background scan.
                // Probe AP with a Null frame first; only disconnect if a 2nd warning fires within 15 s.
                ULONGLONG Now = KeQueryInterruptTime();
                if (A->LastMissedBeaconTime != 0 && (Now - A->LastMissedBeaconTime) < 150000000ULL) {
                    A->MissedBeaconStreak++;
                } else {
                    A->MissedBeaconStreak = 1;
                }
                A->LastMissedBeaconTime = Now;
                if (A->MissedBeaconStreak >= 2) {
                    UCHAR OldBssid[6];
                    RtlCopyMemory(OldBssid, A->CurBssid, 6);
                    A->Connected          = FALSE;
                    A->DataEncrypted      = FALSE;
                    A->PtkInstalled       = FALSE;
                    A->MissedBeaconStreak = 0;
                    IndicateDisassociation(A, OldBssid, DOT11_DISASSOC_REASON_PEER_UNREACHABLE);
                } else {
                    SendKeepAliveNullFrame(A);
                }
            }
        }
    }
    ExReleaseFastMutex(&A->OpMutex);
}

static VOID SendKeepAliveNullFrame(PSANTONI_WIFI_ADAPTER A)
{
    if (!A->Connected) return;
    UCHAR NullFrm[24];
    RtlZeroMemory(NullFrm, sizeof(NullFrm));
    NullFrm[0] = 0x48; // Data + Null Function
    NullFrm[1] = 0x01; // ToDS=1, PM=0
    NullFrm[2] = 0x3A; NullFrm[3] = 0x01;
    RtlCopyMemory(NullFrm + 4,  A->CurBssid, 6);
    RtlCopyMemory(NullFrm + 10, A->SelfMac, 6);
    RtlCopyMemory(NullFrm + 16, A->CurBssid, 6);
    WcnDxeTx80211(A, NullFrm, sizeof(NullFrm), TRUE, FALSE, FALSE, FALSE);
}

static VOID DxePollThread(PVOID Context)
{
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Context;
    ULONGLONG LastIndCheck = 0;
    while (!A->StopThread) {
        ULONG SleepInterval = 10;
        if (A->Stage >= 4) {
            BOOLEAN GotH = PollDxeRxRing(A, &A->RxHigh, WCN36XX_DXE_CTRL_RX_H, WCN36XX_INT_MASK_CHAN_RX_H,
                                         WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_STATUS_OFF);
            BOOLEAN GotL = PollDxeRxRing(A, &A->RxLow,  WCN36XX_DXE_CTRL_RX_L, WCN36XX_INT_MASK_CHAN_RX_L,
                                         WCN36XX_DXE_RX_LOW_OFFSET  + WCN36XX_DXE_CH_STATUS_OFF);
            ClearTxInt(A, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_STATUS_OFF, WCN36XX_INT_MASK_CHAN_TX_H);
            ClearTxInt(A, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_STATUS_OFF, WCN36XX_INT_MASK_CHAN_TX_L);

            ULONGLONG Now = KeQueryInterruptTime();
            if (GotH || GotL) {
                A->LastActiveTime = Now;
            }

            // Drain WLAN_CTRL indications every ~25 ms (keeps BT+Wi-Fi coex FIFO clear with minimal CPU load)
            if ((Now - LastIndCheck) >= 250000ULL) {
                LastIndCheck = Now;
                DrainWlanCtrlIndications(A);
            }

            if (A->Connected) {
                if (A->LastTxActivityTime == 0) {
                    A->LastTxActivityTime = Now;
                } else if ((Now - A->LastTxActivityTime) >= 550000000ULL) {
                    A->LastTxActivityTime = Now;
                    SendKeepAliveNullFrame(A);
                }
                // Adaptive polling: 1 ms during active TX/RX burst, 6 ms when idle (saves CPU & heat!)
                BOOLEAN Active = ((Now - A->LastActiveTime) < 2000000ULL) ||
                                 ((Now - A->LastTxActivityTime) < 2000000ULL);
                SleepInterval = (Active || A->Scanning) ? 1 : 6;
            } else {
                A->LastTxActivityTime = 0;
                SleepInterval = (A->Scanning || A->WaitingAuth || A->WaitingAssoc) ? 1 : 10;
            }
        }
        SleepMs(SleepInterval);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

// ============================================================================
// High-Level Native 802.11 Operations (Scan, Connect, Disconnect, Keys)
// ============================================================================

static VOID WifiDisconnectInternal(PSANTONI_WIFI_ADAPTER A, BOOLEAN Indicate, ULONG Reason)
{
    BOOLEAN WasConnected = A->Connected;
    UCHAR OldBssid[6];
    RtlCopyMemory(OldBssid, A->CurBssid, 6);

    A->Connected          = FALSE;
    A->DataEncrypted      = FALSE;
    A->PtkInstalled       = FALSE;
    A->GtkSaved           = FALSE;
    A->MissedBeaconStreak = 0;
    A->EncryptType   = WCN36XX_HAL_ED_NONE;
    A->WaitingAuth   = FALSE;
    A->WaitingAssoc  = FALSE;
    InterlockedExchange(&A->HoldRxData, 0);

    if (A->Stage >= 4) {
        if (WasConnected) {
            // Send polite 802.11 Deauthentication frame to AP
            UCHAR Deauth[26];
            RtlZeroMemory(Deauth, sizeof(Deauth));
            Deauth[0] = 0xC0; Deauth[1] = 0x00;
            Deauth[2] = 0x3A; Deauth[3] = 0x01;
            RtlCopyMemory(Deauth + 4,  OldBssid, 6);
            RtlCopyMemory(Deauth + 10, A->SelfMac, 6);
            RtlCopyMemory(Deauth + 16, OldBssid, 6);
            USHORT Seq = (USHORT)((++A->TxSeqNum) << 4);
            Deauth[22] = (UCHAR)(Seq & 0xFF); Deauth[23] = (UCHAR)(Seq >> 8);
            Deauth[24] = 3; Deauth[25] = 0; // Reason: STA is leaving
            WcnDxeTx80211(A, Deauth, sizeof(Deauth), FALSE, FALSE, FALSE, FALSE);
            SleepMs(10);
        }
        WcnHalDeleteBss(A);
        UCHAR ZeroMac[6] = { 0 };
        WcnHalSetLinkSt(A, ZeroMac, WCN36XX_HAL_LINK_IDLE_STATE);
    }

    RtlZeroMemory(A->CurBssid, 6);
    RtlZeroMemory(A->CurSsid, sizeof(A->CurSsid));
    A->CurSsidLen = 0;
    A->CurChannel = 0;
    A->AssocId    = 0;

    if (WasConnected && Indicate) {
        IndicateDisassociation(A, OldBssid, Reason);
    }
}

static VOID WifiDoScanInternal(PSANTONI_WIFI_ADAPTER A, BOOLEAN SendConfirm)
{
    if (A->Stage < 4 || !A->RadioOn) goto confirm;

    ExAcquireFastMutex(&A->OpMutex);

    // Clear stale BSS entries except our currently-connected AP
    {
        KIRQL OldIrql;
        KeAcquireSpinLock(&A->BssLock, &OldIrql);
        if (A->Connected) {
            BSS_ENTRY Saved;
            BOOLEAN Found = FALSE;
            for (ULONG i = 0; i < A->BssCount; i++) {
                if (A->BssList[i].Valid && RtlCompareMemory(A->BssList[i].Bssid, A->CurBssid, 6) == 6) {
                    Saved = A->BssList[i];
                    Found = TRUE;
                    break;
                }
            }
            A->BssCount = 0;
            if (Found) {
                A->BssList[0] = Saved;
                A->BssCount = 1;
            }
        } else {
            A->BssCount = 0;
        }
        KeReleaseSpinLock(&A->BssLock, OldIrql);
    }

    A->Scanning = TRUE;
    BOOLEAN IsConn = A->Connected;
    ULONG DwellMs  = IsConn ? 55UL : 100UL;

    {
        HAL_INIT_SCAN_REQ *Req = (HAL_INIT_SCAN_REQ *)A->HalBuf;
        RtlZeroMemory(Req, sizeof(*Req));
        Req->Hdr.MsgType = WCN36XX_HAL_INIT_SCAN_REQ;
        Req->Hdr.Len     = sizeof(*Req);
        Req->Mode        = HAL_SYS_MODE_SCAN;
        if (IsConn && A->BssIndex != WCN36XX_HAL_BSS_INVALID_IDX) {
            RtlCopyMemory(Req->Bssid, A->CurBssid, 6);
            Req->Notify         = 1;
            Req->BssIndex[0]    = A->BssIndex;
            Req->ActiveBssCount = 1;
        }
        ULONG RspLen = 0;
        HalSendAndWait(A, sizeof(*Req), &RspLen);
    }

    for (UCHAR ch = 1; ch <= 13; ch++) {
        A->ScanChannel = ch;
        HAL_START_SCAN_REQ *SReq = (HAL_START_SCAN_REQ *)A->HalBuf;
        RtlZeroMemory(SReq, sizeof(*SReq));
        SReq->Hdr.MsgType = WCN36XX_HAL_START_SCAN_REQ;
        SReq->Hdr.Len     = sizeof(*SReq);
        SReq->ScanChannel = ch;
        ULONG RspLen = 0;
        if (HalSendAndWait(A, sizeof(*SReq), &RspLen)) {
            SleepMs(DwellMs);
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
        FReq->OperChannel = (IsConn && A->CurChannel >= 1 && A->CurChannel <= 13) ? A->CurChannel : 1;
        if (IsConn && A->BssIndex != WCN36XX_HAL_BSS_INVALID_IDX) {
            RtlCopyMemory(FReq->Bssid, A->CurBssid, 6);
            FReq->BssIndex[0]    = A->BssIndex;
            FReq->ActiveBssCount = 1;
        }
        ULONG RspLen = 0;
        HalSendAndWait(A, sizeof(*FReq), &RspLen);
    }

    A->Scanning = FALSE;
    A->ScanCnt++;
    ExReleaseFastMutex(&A->OpMutex);

    WriteRegDword(L"DbgScanCnt", A->ScanCnt);
    WriteRegDword(L"DbgBssCnt",  A->BssCount);
    if (A->Connected) IndicateLinkQuality(A);

confirm:
    if (SendConfirm && A->MiniportHandle) {
        NDIS_STATUS ScanSt = NDIS_STATUS_SUCCESS;
        NDIS_STATUS_INDICATION Ind;
        NdisZeroMemory(&Ind, sizeof(Ind));
        Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
        Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
        Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
        Ind.SourceHandle     = A->MiniportHandle;
        Ind.StatusCode       = NDIS_STATUS_DOT11_SCAN_CONFIRM;
        Ind.StatusBuffer     = &ScanSt;
        Ind.StatusBufferSize = sizeof(ScanSt);
        NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
    }
}

static BOOLEAN IsWildcardMac(const UCHAR *Mac)
{
    return (Mac[0] == 0xFF && Mac[1] == 0xFF && Mac[2] == 0xFF &&
            Mac[3] == 0xFF && Mac[4] == 0xFF && Mac[5] == 0xFF);
}

static BOOLEAN FindBestCandidate(PSANTONI_WIFI_ADAPTER A, BSS_ENTRY *OutCand)
{
    BOOLEAN Found = FALSE;
    CHAR BestRssi = -127;

    KIRQL OldIrql;
    KeAcquireSpinLock(&A->BssLock, &OldIrql);

    for (ULONG i = 0; i < A->BssCount; i++) {
        BSS_ENTRY *B = &A->BssList[i];
        if (!B->Valid) continue;

        // Check SSID match
        if (A->DesiredSsidLen > 0) {
            if (B->SsidLen != A->DesiredSsidLen ||
                RtlCompareMemory(B->Ssid, A->DesiredSsid, A->DesiredSsidLen) != A->DesiredSsidLen) {
                continue;
            }
        }

        // Check Desired BSSID list (if non-wildcard entries exist)
        if (A->DesiredBssidCount > 0) {
            BOOLEAN AnyWildcard = FALSE, MatchedBssid = FALSE;
            for (ULONG k = 0; k < A->DesiredBssidCount; k++) {
                if (IsWildcardMac(A->DesiredBssids[k])) { AnyWildcard = TRUE; break; }
                if (RtlCompareMemory(A->DesiredBssids[k], B->Bssid, 6) == 6) { MatchedBssid = TRUE; break; }
            }
            if (!AnyWildcard && !MatchedBssid) continue;
        }

        // Check Excluded MAC list
        BOOLEAN Excluded = FALSE;
        for (ULONG k = 0; k < A->ExcludedMacCount; k++) {
            if (RtlCompareMemory(A->ExcludedMacs[k], B->Bssid, 6) == 6) { Excluded = TRUE; break; }
        }
        if (Excluded) continue;

        if (!Found || B->Rssi > BestRssi) {
            *OutCand = *B;
            BestRssi = B->Rssi;
            Found = TRUE;
        }
    }

    KeReleaseSpinLock(&A->BssLock, OldIrql);
    return Found;
}

static VOID WifiDoConnect(PSANTONI_WIFI_ADAPTER A)
{
    A->ConnCnt++;
    WriteRegDword(L"DbgConnCnt", A->ConnCnt);

    // 1. CONNECTION_START
    {
        DOT11_CONNECTION_START_PARAMETERS Cs;
        NDIS_STATUS_INDICATION Ind;
        RtlZeroMemory(&Cs, sizeof(Cs));
        Cs.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
        Cs.Header.Revision = DOT11_CONNECTION_START_PARAMETERS_REVISION_1;
        Cs.Header.Size     = sizeof(Cs);
        Cs.BSSType         = dot11_BSS_type_infrastructure;
        RtlZeroMemory(&Ind, sizeof(Ind));
        Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
        Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
        Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
        Ind.SourceHandle     = A->MiniportHandle;
        Ind.StatusCode       = NDIS_STATUS_DOT11_CONNECTION_START;
        Ind.StatusBuffer     = &Cs;
        Ind.StatusBufferSize = sizeof(Cs);
        NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
    }

    BSS_ENTRY Cand;
    RtlZeroMemory(&Cand, sizeof(Cand));
    BOOLEAN HaveCand = FindBestCandidate(A, &Cand);
    if (!HaveCand && A->Stage >= 4 && A->RadioOn) {
        // Cache empty or AP not yet scanned (e.g. auto-connect at boot) -> run 1 quick scan
        WifiDoScanInternal(A, FALSE);
        HaveCand = FindBestCandidate(A, &Cand);
    }

    BOOLEAN Ok = FALSE;
    USHORT LastAuthSt  = 0xFFFF;
    USHORT LastAssocSt = 0xFFFF;

    if (HaveCand && A->Stage >= 4 && A->RadioOn && Cand.Channel >= 1 && Cand.Channel <= 13) {
        // 2. ASSOCIATION_START
        {
            DOT11_ASSOCIATION_START_PARAMETERS As;
            NDIS_STATUS_INDICATION Ind;
            RtlZeroMemory(&As, sizeof(As));
            As.Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            As.Header.Revision    = DOT11_ASSOCIATION_START_PARAMETERS_REVISION_1;
            As.Header.Size        = sizeof(As);
            As.SSID.uSSIDLength   = Cand.SsidLen;
            RtlCopyMemory(As.SSID.ucSSID, Cand.Ssid, Cand.SsidLen);
            RtlCopyMemory(As.MacAddr, Cand.Bssid, 6);
            RtlZeroMemory(&Ind, sizeof(Ind));
            Ind.Header.Type       = NDIS_OBJECT_TYPE_STATUS_INDICATION;
            Ind.Header.Revision   = NDIS_STATUS_INDICATION_REVISION_1;
            Ind.Header.Size       = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
            Ind.SourceHandle      = A->MiniportHandle;
            Ind.StatusCode        = NDIS_STATUS_DOT11_ASSOCIATION_START;
            Ind.StatusBuffer      = &As;
            Ind.StatusBufferSize  = sizeof(As);
            NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
        }

        ExAcquireFastMutex(&A->OpMutex);
        WifiDisconnectInternal(A, FALSE, 0);

        // Clear held RX queue & start holding RX Data frames (for fast APs' EAPOL M1)
        {
            KIRQL OldIrql;
            KeAcquireSpinLock(&A->HeldRxLock, &OldIrql);
            A->HeldRxHead = A->HeldRxTail = 0;
            KeReleaseSpinLock(&A->HeldRxLock, OldIrql);
        }
        InterlockedExchange(&A->HoldRxData, 1);

        RtlCopyMemory(A->CurBssid, Cand.Bssid, 6);
        A->CurChannel = Cand.Channel;
        A->CurRssi    = Cand.Rssi;
        A->CurSsidLen = Cand.SsidLen;
        RtlCopyMemory(A->CurSsid, Cand.Ssid, Cand.SsidLen);
        A->AssocRespBodyLen = 0;

        // Pre-association HAL setup
        if ((A->HalMask & (1UL << 2)) == 0) {
            WcnHalDelStaSelf(A);
            WcnHalAddStaSelf(A);
        }
        WcnHalSwitchChannel(A, Cand.Channel);
        WcnHalSetLinkSt(A, Cand.Bssid, WCN36XX_HAL_LINK_PREASSOC_STATE);
        WcnHalJoin(A, Cand.Bssid, Cand.Channel);

        BOOLEAN PreOk = WcnHalConfigBss(A, Cand.Bssid, A->CurSsid, A->CurSsidLen, Cand.Channel, 0, FALSE);

        // 802.11 Open Authentication (auto-tries WQ_TX 0x17 then 0x6)
        BOOLEAN AuthOk = FALSE;
        if (PreOk) {
            for (ULONG attempt = 0; attempt < 4 && !AuthOk; attempt++) {
                ULONG TryWq = (attempt < 2) ? WCN36XX_DXE_WQ_TX_PRONTO_V2 : WCN36XX_DXE_WQ_TX_PRONTO_V3;
                if (A->TxWq != TryWq) {
                    A->TxWq = TryWq;
                    Wr32(A->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET  + WCN36XX_DXE_CH_DEST_ADDR_OFF, TryWq);
                    Wr32(A->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, TryWq);
                }

                UCHAR Auth[30];
                RtlZeroMemory(Auth, sizeof(Auth));
                Auth[0] = 0xB0; Auth[1] = 0x00;
                Auth[2] = 0x3A; Auth[3] = 0x01;
                RtlCopyMemory(Auth + 4,  Cand.Bssid, 6);
                RtlCopyMemory(Auth + 10, A->SelfMac, 6);
                RtlCopyMemory(Auth + 16, Cand.Bssid, 6);
                USHORT Seq = (USHORT)((++A->TxSeqNum) << 4);
                Auth[22] = (UCHAR)(Seq & 0xFF); Auth[23] = (UCHAR)(Seq >> 8);
                Auth[24] = 0; Auth[25] = 0; // Open System
                Auth[26] = 1; Auth[27] = 0; // Seq 1
                Auth[28] = 0; Auth[29] = 0;

                KeClearEvent(&A->AuthEvent);
                A->AuthStatus  = 0xFFFF;
                A->WaitingAuth = TRUE;
                WcnDxeTx80211(A, Auth, sizeof(Auth), FALSE, FALSE, FALSE, TRUE);

                LARGE_INTEGER To; To.QuadPart = -450LL * 10000LL;
                if (KeWaitForSingleObject(&A->AuthEvent, Executive, KernelMode, FALSE, &To) == STATUS_SUCCESS) {
                    LastAuthSt = A->AuthStatus;
                    if (A->AuthStatus == 0) AuthOk = TRUE;
                }
                A->WaitingAuth = FALSE;
            }
        }

        // Negotiate ciphers & build Association Request
        BOOLEAN IsWpa2 = (A->AuthAlgo == DOT11_AUTH_ALGO_RSNA_PSK || A->AuthAlgo == DOT11_AUTH_ALGO_RSNA);
        BOOLEAN IsWpa1 = (A->AuthAlgo == DOT11_AUTH_ALGO_WPA_PSK  || A->AuthAlgo == DOT11_AUTH_ALGO_WPA);
        BOOLEAN IsSec  = IsWpa2 || IsWpa1;

        DOT11_CIPHER_ALGORITHM NegUcast = IsSec ? A->UcastCipher : DOT11_CIPHER_ALGO_NONE;
        DOT11_CIPHER_ALGORITHM NegMcast = DOT11_CIPHER_ALGO_NONE;
        if (IsWpa2) {
            NegMcast = (Cand.RsnGroupCipher == 2) ? DOT11_CIPHER_ALGO_TKIP : DOT11_CIPHER_ALGO_CCMP;
            if (NegUcast == DOT11_CIPHER_ALGO_NONE) NegUcast = DOT11_CIPHER_ALGO_CCMP;
        } else if (IsWpa1) {
            NegMcast = (Cand.WpaGroupCipher == 4) ? DOT11_CIPHER_ALGO_CCMP : DOT11_CIPHER_ALGO_TKIP;
            if (NegUcast == DOT11_CIPHER_ALGO_NONE) NegUcast = DOT11_CIPHER_ALGO_TKIP;
        }

        UCHAR Assoc[160];
        ULONG AssocLen = 0;
        BOOLEAN AssocOk = FALSE;
        if (AuthOk) {
            for (ULONG attempt = 0; attempt < 4 && !AssocOk; attempt++) {
                RtlZeroMemory(Assoc, sizeof(Assoc));
                Assoc[0] = 0x00; Assoc[1] = 0x00;
                Assoc[2] = 0x3A; Assoc[3] = 0x01;
                RtlCopyMemory(Assoc + 4,  Cand.Bssid, 6);
                RtlCopyMemory(Assoc + 10, A->SelfMac, 6);
                RtlCopyMemory(Assoc + 16, Cand.Bssid, 6);
                USHORT Seq = (USHORT)((++A->TxSeqNum) << 4);
                Assoc[22] = (UCHAR)(Seq & 0xFF); Assoc[23] = (UCHAR)(Seq >> 8);

                USHORT Cap = 0x0421U | (IsSec ? 0x0010U : 0x0000U);
                Assoc[24] = (UCHAR)(Cap & 0xFF); Assoc[25] = (UCHAR)(Cap >> 8);
                Assoc[26] = 10; Assoc[27] = 0;

                ULONG p = 28;
                Assoc[p++] = 0; Assoc[p++] = A->CurSsidLen;
                RtlCopyMemory(Assoc + p, A->CurSsid, A->CurSsidLen); p += A->CurSsidLen;

                static const UCHAR SuppRates[] = { 1, 8, 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24 };
                RtlCopyMemory(Assoc + p, SuppRates, sizeof(SuppRates)); p += sizeof(SuppRates);

                static const UCHAR ExtRates[]  = { 50, 4, 0x30, 0x48, 0x60, 0x6C };
                RtlCopyMemory(Assoc + p, ExtRates, sizeof(ExtRates)); p += sizeof(ExtRates);

                if (IsWpa2) {
                    UCHAR RsnIe[22] = {
                        0x30, 0x14, 0x01, 0x00,
                        0x00, 0x0F, 0xAC, 0x04,
                        0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04,
                        0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02,
                        0x00, 0x00
                    };
                    RsnIe[7]  = (NegMcast == DOT11_CIPHER_ALGO_TKIP) ? 2 : 4;
                    RsnIe[13] = (NegUcast == DOT11_CIPHER_ALGO_TKIP) ? 2 : 4;
                    RsnIe[19] = (A->AuthAlgo == DOT11_AUTH_ALGO_RSNA) ? 1 : 2;
                    RtlCopyMemory(Assoc + p, RsnIe, sizeof(RsnIe)); p += sizeof(RsnIe);
                } else if (IsWpa1) {
                    UCHAR WpaIe[24] = {
                        0xDD, 0x16, 0x00, 0x50, 0xF2, 0x01,
                        0x01, 0x00,
                        0x00, 0x50, 0xF2, 0x02,
                        0x01, 0x00, 0x00, 0x50, 0xF2, 0x02,
                        0x01, 0x00, 0x00, 0x50, 0xF2, 0x02
                    };
                    WpaIe[11] = (NegMcast == DOT11_CIPHER_ALGO_CCMP) ? 4 : 2;
                    WpaIe[17] = (NegUcast == DOT11_CIPHER_ALGO_CCMP) ? 4 : 2;
                    WpaIe[23] = (A->AuthAlgo == DOT11_AUTH_ALGO_WPA) ? 1 : 2;
                    RtlCopyMemory(Assoc + p, WpaIe, sizeof(WpaIe)); p += sizeof(WpaIe);
                }

                AssocLen = p;
                KeClearEvent(&A->AssocEvent);
                A->AssocStatus  = 0xFFFF;
                A->AssocAid     = 0;
                A->WaitingAssoc = TRUE;
                WcnDxeTx80211(A, Assoc, AssocLen, FALSE, FALSE, FALSE, FALSE);

                LARGE_INTEGER To; To.QuadPart = -500LL * 10000LL;
                if (KeWaitForSingleObject(&A->AssocEvent, Executive, KernelMode, FALSE, &To) == STATUS_SUCCESS) {
                    LastAssocSt = A->AssocStatus;
                    if (A->AssocStatus == 0) AssocOk = TRUE;
                }
                A->WaitingAssoc = FALSE;
            }
        }

        // Post-association HAL setup
        if (AssocOk) {
            A->AssocId = A->AssocAid;
            WcnHalSetLinkSt(A, Cand.Bssid, WCN36XX_HAL_LINK_POSTASSOC_STATE);
            if (WcnHalConfigBss(A, Cand.Bssid, A->CurSsid, A->CurSsidLen, Cand.Channel, A->AssocAid, TRUE) &&
                WcnHalConfigSta(A, Cand.Bssid, A->AssocAid))
            {
                Ok = TRUE;
                A->Connected          = TRUE;
                A->LastTxActivityTime = KeQueryInterruptTime();
            }
        }

        if (!Ok) {
            WifiDisconnectInternal(A, FALSE, 0);
        }
        ExReleaseFastMutex(&A->OpMutex);

        // 3. ASSOCIATION_COMPLETION
        {
            ULONG AllocSz = sizeof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS) + 160 + 256 + 12 + MAX_BSS_IE_BYTES + 16;
            PUCHAR Abuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, AllocSz, SANTONI_WIFI_TAG);
            if (Abuf) {
                RtlZeroMemory(Abuf, AllocSz);
                DOT11_ASSOCIATION_COMPLETION_PARAMETERS *Ac = (DOT11_ASSOCIATION_COMPLETION_PARAMETERS *)Abuf;
                ULONG Used = sizeof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS);

                Ac->Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
                Ac->Header.Revision = DOT11_ASSOCIATION_COMPLETION_PARAMETERS_REVISION_1;
                Ac->Header.Size     = sizeof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS);
                RtlCopyMemory(Ac->MacAddr, Cand.Bssid, 6);
                Ac->uStatus         = Ok ? DOT11_ASSOC_STATUS_SUCCESS : DOT11_ASSOC_STATUS_UNREACHABLE;

                if (Ok) {
                    if (AssocLen > 24) {
                        ULONG BodyLen = AssocLen - 24;
                        RtlCopyMemory(Abuf + Used, Assoc + 24, BodyLen);
                        Ac->uAssocReqOffset = Used;
                        Ac->uAssocReqSize   = BodyLen;
                        Used += BodyLen;
                    }
                    if (A->AssocRespBodyLen > 0) {
                        RtlCopyMemory(Abuf + Used, A->AssocRespBody, A->AssocRespBodyLen);
                        Ac->uAssocRespOffset = Used;
                        Ac->uAssocRespSize   = A->AssocRespBodyLen;
                        Used += A->AssocRespBodyLen;
                    }
                    // Beacon body: Timestamp(8) + BeaconPeriod(2) + CapInfo(2) + IEs
                    {
                        PUCHAR F = Abuf + Used;
                        ULONG N = 0;
                        RtlCopyMemory(F, &Cand.Timestamp, 8); N = 8;
                        F[N++] = (UCHAR)(Cand.BeaconPeriod & 0xFF); F[N++] = (UCHAR)(Cand.BeaconPeriod >> 8);
                        F[N++] = (UCHAR)(Cand.CapInfo & 0xFF);      F[N++] = (UCHAR)(Cand.CapInfo >> 8);
                        if (Cand.IeLen > 0) {
                            RtlCopyMemory(F + N, Cand.Ie, Cand.IeLen);
                            N += Cand.IeLen;
                        }
                        Ac->uBeaconOffset = Used;
                        Ac->uBeaconSize   = N;
                        Used += N;
                    }
                    Used = (Used + 3UL) & ~3UL;
                    *(ULONG *)(Abuf + Used) = 0; // PhyId 0
                    Ac->uActivePhyListOffset = Used;
                    Ac->uActivePhyListSize   = sizeof(ULONG);
                    Used += sizeof(ULONG);

                    Ac->AuthAlgo        = A->AuthAlgo;
                    Ac->UnicastCipher   = NegUcast;
                    Ac->MulticastCipher = NegMcast;
                    Ac->bPortAuthorized = (A->AuthAlgo == DOT11_AUTH_ALGO_80211_OPEN) ? TRUE : FALSE;
                    Ac->DSInfo          = DOT11_DS_CHANGED;
                }

                NDIS_STATUS_INDICATION Ind;
                NdisZeroMemory(&Ind, sizeof(Ind));
                Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
                Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
                Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
                Ind.SourceHandle     = A->MiniportHandle;
                Ind.StatusCode       = NDIS_STATUS_DOT11_ASSOCIATION_COMPLETION;
                Ind.StatusBuffer     = Abuf;
                Ind.StatusBufferSize = Used;
                NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
                ExFreePoolWithTag(Abuf, SANTONI_WIFI_TAG);
            }
        }
    }

    // 4. CONNECTION_COMPLETION
    {
        DOT11_CONNECTION_COMPLETION_PARAMETERS Cc;
        NDIS_STATUS_INDICATION Ind;
        RtlZeroMemory(&Cc, sizeof(Cc));
        Cc.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
        Cc.Header.Revision = DOT11_CONNECTION_COMPLETION_PARAMETERS_REVISION_1;
        Cc.Header.Size     = sizeof(Cc);
        Cc.uStatus         = Ok ? DOT11_CONNECTION_STATUS_SUCCESS : DOT11_CONNECTION_STATUS_CANDIDATE_LIST_EXHAUSTED;
        RtlZeroMemory(&Ind, sizeof(Ind));
        Ind.Header.Type      = NDIS_OBJECT_TYPE_STATUS_INDICATION;
        Ind.Header.Revision  = NDIS_STATUS_INDICATION_REVISION_1;
        Ind.Header.Size      = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
        Ind.SourceHandle     = A->MiniportHandle;
        Ind.StatusCode       = NDIS_STATUS_DOT11_CONNECTION_COMPLETION;
        Ind.StatusBuffer     = &Cc;
        Ind.StatusBufferSize = sizeof(Cc);
        NdisMIndicateStatusEx(A->MiniportHandle, &Ind);
    }

    if (Ok) {
        IndicateNdisLinkState(A, TRUE);
        IndicateLinkQuality(A);
    }

    // Release RX Data hold & immediately deliver any early EAPOL M1 that arrived during Assoc
    InterlockedExchange(&A->HoldRxData, 0);
    if (Ok) {
        FlushHeldRxQueue(A);
    }

    WriteRegDword(L"DbgConnResult",  Ok ? 1UL : 0UL);
    WriteRegDword(L"DbgAuthStatus",  (ULONG)LastAuthSt);
    WriteRegDword(L"DbgAssocStatus", (ULONG)LastAssocSt);
}

static const UCHAR *ExtractCcmpKey(const UCHAR *Buf, USHORT Len)
{
    if (Len == 16) return Buf;
    if (Len >= FIELD_OFFSET(DOT11_KEY_ALGO_CCMP, ucCCMPKey) + 16) {
        const DOT11_KEY_ALGO_CCMP *C = (const DOT11_KEY_ALGO_CCMP *)Buf;
        if (C->ulCCMPKeyLength == 16) return C->ucCCMPKey;
    }
    return NULL;
}

static const UCHAR *ExtractTkipKey(const UCHAR *Buf, USHORT Len)
{
    if (Len == 32) return Buf;
    if (Len >= FIELD_OFFSET(DOT11_KEY_ALGO_TKIP_MIC, ucTKIPMICKeys) + 32) {
        const DOT11_KEY_ALGO_TKIP_MIC *T = (const DOT11_KEY_ALGO_TKIP_MIC *)Buf;
        if (T->ulTKIPKeyLength == 16 && T->ulMICKeyLength == 16) return T->ucTKIPMICKeys;
    }
    return NULL;
}

static VOID WifiApplyUnicastKey(PSANTONI_WIFI_ADAPTER A, ULONG EncType, const UCHAR *Key, UCHAR KeyLen)
{
    if (A->Stage < 4 || !A->Connected) return;

    ExAcquireFastMutex(&A->OpMutex);
    A->EncryptType = EncType;

    // Exact wcn36xx_set_key sequence: re-config BSS & STA with EncryptType, then SET_STAKEY
    WcnHalConfigBss(A, A->CurBssid, A->CurSsid, A->CurSsidLen, A->CurChannel, A->AssocId, TRUE);
    WcnHalConfigSta(A, A->CurBssid, A->AssocId);
    BOOLEAN Ok = WcnHalSetStaKey(A, EncType, Key, KeyLen);
    if (Ok) {
        A->PtkInstalled  = TRUE;
        A->DataEncrypted = TRUE;
        if (A->GtkSaved) {
            WcnHalSetBssKey(A, A->SavedGtkKeyId, A->SavedGtkEncType, A->SavedGtk, A->SavedGtkLen);
        }
    }
    ExReleaseFastMutex(&A->OpMutex);

    WriteRegDword(L"DbgPtkSet", Ok ? 1UL : 0x80000001UL);
}

static VOID WifiApplyDefaultKey(PSANTONI_WIFI_ADAPTER A, UCHAR KeyId, ULONG EncType, const UCHAR *Key, UCHAR KeyLen)
{
    if (A->Stage < 4 || !A->Connected || KeyLen > 32) return;

    ExAcquireFastMutex(&A->OpMutex);
    A->GtkSaved        = TRUE;
    A->SavedGtkKeyId   = KeyId;
    A->SavedGtkEncType = EncType;
    A->SavedGtkLen     = KeyLen;
    RtlCopyMemory(A->SavedGtk, Key, KeyLen);

    BOOLEAN Ok = WcnHalSetBssKey(A, KeyId, EncType, Key, KeyLen);
    ExReleaseFastMutex(&A->OpMutex);

    WriteRegDword(L"DbgGtkSet", Ok ? 1UL : 0x80000001UL);
}

// ============================================================================
// NDIS 6.30 Native 802.11 Miniport Handlers
// ============================================================================

static NDIS_STATUS HandleEnumBssList(PSANTONI_WIFI_ADAPTER A, PVOID Buf, ULONG BufLen, PULONG Written, PULONG Needed)
{
    ULONG ArrHdr = FIELD_OFFSET(DOT11_BYTE_ARRAY, ucBuffer);
    ULONG EntHdr = FIELD_OFFSET(DOT11_BSS_ENTRY, ucBuffer);

    KIRQL OldIrql;
    KeAcquireSpinLock(&A->BssLock, &OldIrql);

    ULONG Total = ArrHdr;
    for (ULONG i = 0; i < A->BssCount; i++) {
        if (!A->BssList[i].Valid) continue;
        Total += EntHdr + A->BssList[i].IeLen;
    }
    *Needed = Total;
    if (BufLen < Total) {
        KeReleaseSpinLock(&A->BssLock, OldIrql);
        return NDIS_STATUS_BUFFER_OVERFLOW;
    }

    PDOT11_BYTE_ARRAY Arr = (PDOT11_BYTE_ARRAY)Buf;
    RtlZeroMemory(Arr, Total);
    Arr->Header.Type      = NDIS_OBJECT_TYPE_DEFAULT;
    Arr->Header.Revision  = DOT11_BSS_ENTRY_BYTE_ARRAY_REVISION_1;
    Arr->Header.Size      = sizeof(DOT11_BYTE_ARRAY);
    Arr->uNumOfBytes      = Total - ArrHdr;
    Arr->uTotalNumOfBytes = Arr->uNumOfBytes;

    UCHAR *P = Arr->ucBuffer;
    for (ULONG i = 0; i < A->BssCount; i++) {
        BSS_ENTRY *S = &A->BssList[i];
        if (!S->Valid) continue;
        DOT11_BSS_ENTRY D;
        RtlZeroMemory(&D, sizeof(D));
        D.uPhyId                            = 0;
        D.PhySpecificInfo.uChCenterFrequency = ChannelToFreqMhz(S->Channel);
        RtlCopyMemory(D.dot11BSSID, S->Bssid, 6);
        D.dot11BSSType                      = dot11_BSS_type_infrastructure;
        D.lRSSI                             = S->Rssi;
        D.uLinkQuality                      = RssiToLinkQuality(S->Rssi);
        D.bInRegDomain                      = TRUE;
        D.usBeaconPeriod                    = S->BeaconPeriod ? S->BeaconPeriod : 100;
        D.ullTimestamp                      = S->Timestamp;
        D.ullHostTimestamp                  = S->Timestamp;
        D.usCapabilityInformation           = S->CapInfo;
        D.uBufferLength                     = S->IeLen;
        RtlCopyMemory(P, &D, EntHdr);
        if (S->IeLen > 0) RtlCopyMemory(P + EntHdr, S->Ie, S->IeLen);
        P += EntHdr + S->IeLen;
    }

    KeReleaseSpinLock(&A->BssLock, OldIrql);
    *Written = Total;
    return NDIS_STATUS_SUCCESS;
}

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

    A->MiniportHandle     = MiniportAdapterHandle;
    A->BssIndex           = WCN36XX_HAL_BSS_INVALID_IDX;
    A->BssStaIndex        = WCN36XX_HAL_STA_INVALID_IDX;
    A->StaIndex           = WCN36XX_HAL_STA_INVALID_IDX;
    A->SelfMac[0] = 0x64; A->SelfMac[1] = 0xCC; A->SelfMac[2] = 0x2E;
    A->SelfMac[3] = 0x89; A->SelfMac[4] = 0x40; A->SelfMac[5] = 0x02;

    A->OpMode             = DOT11_OPERATION_MODE_EXTENSIBLE_STATION;
    A->RadioOn            = TRUE;
    A->CurPhyId           = 0;
    A->AutoConfig         = DOT11_PHY_AUTO_CONFIG_ENABLED_FLAG | DOT11_MAC_AUTO_CONFIG_ENABLED_FLAG;
    A->DesiredBssType     = dot11_BSS_type_infrastructure;
    A->AuthAlgo           = DOT11_AUTH_ALGO_RSNA_PSK;
    A->UcastCipher        = DOT11_CIPHER_ALGO_CCMP;
    A->McastCipher        = DOT11_CIPHER_ALGO_CCMP;
    A->McastCiphers[0]    = DOT11_CIPHER_ALGO_CCMP;
    A->McastCiphers[1]    = DOT11_CIPHER_ALGO_TKIP;
    A->McastCipherCount   = 2;
    A->CurRssi            = -55;
    A->Lookahead          = SANTONI_MTU;

    ExInitializeFastMutex(&A->OpMutex);
    KeInitializeSpinLock(&A->TxLock);
    KeInitializeSpinLock(&A->BssLock);
    KeInitializeSpinLock(&A->HeldRxLock);
    KeInitializeEvent(&A->AuthEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&A->AssocEvent, NotificationEvent, FALSE);

    WriteRegDword(L"DbgVersion", SANTONI_WIFI_VERSION);
    WriteRegDword(L"DbgInitStep", 1);

    // 1. NDIS Registration Attributes
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES RegAttr;
    NdisZeroMemory(&RegAttr, sizeof(RegAttr));
    RegAttr.Header.Type               = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;
    RegAttr.Header.Revision           = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    RegAttr.Header.Size               = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    RegAttr.MiniportAdapterContext    = (NDIS_HANDLE)A;
    RegAttr.AttributeFlags            = NDIS_MINIPORT_ATTRIBUTES_NDIS_WDM;
    RegAttr.CheckForHangTimeInSeconds = 8;
    RegAttr.InterfaceType             = NdisInterfaceInternal;

    NDIS_STATUS Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&RegAttr);
    WriteRegDword(L"DbgRegAttrSt", (ULONG)Status);
    if (Status != NDIS_STATUS_SUCCESS) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return Status; }

    // 2. NDIS General Attributes (Native 802.11!)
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
    GenAttr.MediaType          = NdisMediumNative802_11;
    GenAttr.PhysicalMediumType = NdisPhysicalMediumNative802_11;
    GenAttr.MtuSize            = SANTONI_MTU;
    GenAttr.MaxXmitLinkSpeed   = SANTONI_LINK_SPEED;
    GenAttr.MaxRcvLinkSpeed    = SANTONI_LINK_SPEED;
    GenAttr.XmitLinkSpeed      = NDIS_LINK_SPEED_UNKNOWN;
    GenAttr.RcvLinkSpeed       = NDIS_LINK_SPEED_UNKNOWN;
    GenAttr.MediaConnectState  = MediaConnectStateDisconnected;
    GenAttr.MediaDuplexState   = MediaDuplexStateHalf;
    GenAttr.LookaheadSize      = SANTONI_MTU;
    GenAttr.PowerManagementCapabilitiesEx = &PmCaps;
    GenAttr.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK;
    GenAttr.SupportedPacketFilters = NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_MULTICAST |
                                     NDIS_PACKET_TYPE_ALL_MULTICAST | NDIS_PACKET_TYPE_BROADCAST |
                                     NDIS_PACKET_TYPE_802_11_DIRECTED_DATA | NDIS_PACKET_TYPE_802_11_BROADCAST_DATA |
                                     NDIS_PACKET_TYPE_802_11_MULTICAST_DATA | NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_DATA;
    GenAttr.MaxMulticastListSize = 32;
    GenAttr.MacAddressLength     = 6;
    RtlCopyMemory(GenAttr.PermanentMacAddress, A->SelfMac, 6);
    RtlCopyMemory(GenAttr.CurrentMacAddress,   A->SelfMac, 6);
    GenAttr.AccessType         = NET_IF_ACCESS_BROADCAST;
    GenAttr.DirectionType      = NET_IF_DIRECTION_SENDRECEIVE;
    GenAttr.ConnectionType     = NET_IF_CONNECTION_DEDICATED;
    GenAttr.IfType             = IF_TYPE_IEEE80211;
    GenAttr.IfConnectorPresent = TRUE;
    GenAttr.SupportedStatistics = NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV |
                                  NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT |
                                  NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV |
                                  NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT;
    GenAttr.SupportedOidList       = (PNDIS_OID)gSupportedOids;
    GenAttr.SupportedOidListLength = sizeof(gSupportedOids);

    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&GenAttr);
    WriteRegDword(L"DbgGenAttrSt", (ULONG)Status);
    if (Status != NDIS_STATUS_SUCCESS) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return Status; }

    // 3. NDIS Native 802.11 ExtSTA Attributes
    DOT11_EXTSTA_ATTRIBUTES Ext;
    DOT11_AUTH_CIPHER_PAIR  UcastPairs[7];
    DOT11_AUTH_CIPHER_PAIR  McastPairs[9];
    DOT11_AUTH_CIPHER_PAIR  AdhocPairs[1];
    DOT11_PHY_ATTRIBUTES    Phy;
    NDIS_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES N11;

    RtlZeroMemory(&Ext, sizeof(Ext));
    Ext.Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
    Ext.Header.Revision = DOT11_EXTSTA_ATTRIBUTES_REVISION_2;
    Ext.Header.Size     = RTL_SIZEOF_THROUGH_FIELD(DOT11_EXTSTA_ATTRIBUTES, pAdhocSupportedMcastAlgoPairs);
    Ext.uScanSSIDListSize             = 4;
    Ext.uDesiredBSSIDListSize         = 8;
    Ext.uDesiredSSIDListSize          = 1;
    Ext.uExcludedMacAddressListSize   = 4;
    Ext.uPrivacyExemptionListSize     = 32;
    Ext.uKeyMappingTableSize          = 4;
    Ext.uDefaultKeyTableSize          = 4;
    Ext.uWEPKeyValueMaxLength         = 13;
    Ext.uPMKIDCacheSize               = 3;
    Ext.uMaxNumPerSTADefaultKeyTables = 0;
    Ext.bStrictlyOrderedServiceClassImplemented = FALSE;
    Ext.ucSupportedQoSProtocolFlags   = 0;
    Ext.bSafeModeImplemented          = FALSE;

    UcastPairs[0].AuthAlgoId = DOT11_AUTH_ALGO_80211_OPEN; UcastPairs[0].CipherAlgoId = DOT11_CIPHER_ALGO_NONE;
    UcastPairs[1].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;   UcastPairs[1].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
    UcastPairs[2].AuthAlgoId = DOT11_AUTH_ALGO_RSNA;       UcastPairs[2].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
    UcastPairs[3].AuthAlgoId = DOT11_AUTH_ALGO_WPA_PSK;    UcastPairs[3].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
    UcastPairs[4].AuthAlgoId = DOT11_AUTH_ALGO_WPA_PSK;    UcastPairs[4].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
    UcastPairs[5].AuthAlgoId = DOT11_AUTH_ALGO_WPA;        UcastPairs[5].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
    UcastPairs[6].AuthAlgoId = DOT11_AUTH_ALGO_WPA;        UcastPairs[6].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
    Ext.uInfraNumSupportedUcastAlgoPairs = 7;
    Ext.pInfraSupportedUcastAlgoPairs    = UcastPairs;

    RtlCopyMemory(McastPairs, UcastPairs, sizeof(UcastPairs));
    McastPairs[7].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;   McastPairs[7].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
    McastPairs[8].AuthAlgoId = DOT11_AUTH_ALGO_RSNA;       McastPairs[8].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
    Ext.uInfraNumSupportedMcastAlgoPairs = 9;
    Ext.pInfraSupportedMcastAlgoPairs    = McastPairs;

    AdhocPairs[0].AuthAlgoId = DOT11_AUTH_ALGO_80211_OPEN; AdhocPairs[0].CipherAlgoId = DOT11_CIPHER_ALGO_NONE;
    Ext.uAdhocNumSupportedUcastAlgoPairs = 1;
    Ext.pAdhocSupportedUcastAlgoPairs    = AdhocPairs;
    Ext.uAdhocNumSupportedMcastAlgoPairs = 1;
    Ext.pAdhocSupportedMcastAlgoPairs    = AdhocPairs;

    RtlZeroMemory(&Phy, sizeof(Phy));
    Phy.Header.Type                 = NDIS_OBJECT_TYPE_DEFAULT;
    Phy.Header.Revision             = DOT11_PHY_ATTRIBUTES_REVISION_1;
    Phy.Header.Size                 = sizeof(DOT11_PHY_ATTRIBUTES);
    Phy.PhyType                     = dot11_phy_type_erp;
    Phy.bHardwarePhyState           = TRUE;
    Phy.bSoftwarePhyState           = TRUE;
    Phy.bCFPollable                 = FALSE;
    Phy.uMPDUMaxLength              = 2346;
    Phy.TempType                    = dot11_temp_type_1;
    Phy.DiversitySupport            = dot11_diversity_support_dynamic;
    Phy.uNumberSupportedPowerLevels = 1;
    Phy.TxPowerLevels[0]            = 100;
    {
        static const UCHAR Rates[12] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 };
        Phy.uNumDataRateMappingEntries = 12;
        for (ULONG i = 0; i < 12; i++) {
            Phy.DataRateMappingEntries[i].ucDataRateIndex = Rates[i];
            Phy.DataRateMappingEntries[i].usDataRateValue = Rates[i];
            Phy.SupportedDataRatesValue.ucSupportedTxDataRatesValue[i] = Rates[i];
            Phy.SupportedDataRatesValue.ucSupportedRxDataRatesValue[i] = Rates[i];
        }
    }

    RtlZeroMemory(&N11, sizeof(N11));
    N11.Header.Type     = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES;
    N11.Header.Revision = NDIS_MINIPORT_ADAPTER_802_11_ATTRIBUTES_REVISION_2;
    N11.Header.Size     = NDIS_SIZEOF_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES_REVISION_2;
    N11.OpModeCapability                 = DOT11_OPERATION_MODE_EXTENSIBLE_STATION;
    N11.NumOfTXBuffers                   = TX_LOW_DESC_NUM / 2;
    N11.NumOfRXBuffers                   = RX_LOW_DESC_NUM;
    N11.MultiDomainCapabilityImplemented = FALSE;
    N11.NumSupportedPhys                 = 1;
    N11.SupportedPhyAttributes           = &Phy;
    N11.ExtSTAAttributes                 = &Ext;

    Status = NdisMSetMiniportAttributes(MiniportAdapterHandle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&N11);
    WriteRegDword(L"DbgN11AttrSt", (ULONG)Status);
    if (Status != NDIS_STATUS_SUCCESS) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return Status; }

    // 4. Allocate NBL Pool
    NET_BUFFER_LIST_POOL_PARAMETERS PoolP;
    NdisZeroMemory(&PoolP, sizeof(PoolP));
    PoolP.Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
    PoolP.Header.Revision    = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    PoolP.Header.Size        = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    PoolP.ProtocolId         = NDIS_PROTOCOL_ID_DEFAULT;
    PoolP.fAllocateNetBuffer = TRUE;
    PoolP.PoolTag            = SANTONI_WIFI_TAG;
    A->NblPool = NdisAllocateNetBufferListPool(MiniportAdapterHandle, &PoolP);
    if (!A->NblPool) { ExFreePoolWithTag(A, SANTONI_WIFI_TAG); return NDIS_STATUS_RESOURCES; }

    // 5. WCN3620 Hardware Init
    A->HalBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, WCN36XX_HAL_BUF_SIZE, SANTONI_WIFI_TAG);
    PHYSICAL_ADDRESS Pa;
    Pa.QuadPart = SMEM_PHYS_BASE;     A->SmemBase    = (PUCHAR)MmMapIoSpace(Pa, SMEM_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = APCS_IPC_PHYS_BASE; A->ApcsIpcBase = (PUCHAR)MmMapIoSpace(Pa, APCS_IPC_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = DXE_PHYS_BASE;      A->DxeBase     = (PUCHAR)MmMapIoSpace(Pa, DXE_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = CCU_PHYS_BASE;      A->CcuBase     = (PUCHAR)MmMapIoSpace(Pa, CCU_PHYS_SIZE, MmNonCached);

    if (A->HalBuf && A->SmemBase && A->ApcsIpcBase && A->DxeBase && A->CcuBase) {
        if (SmdLocateChannel(A, "WLAN_CTRL", &A->WlanCtrl)) {
            SmdOpenChannel(A, &A->WlanCtrl);
            A->Stage = 1;
            if (WcnHalLoadNv(A)) {
                A->Stage = 2;
                if (WcnHalStart(A)) {
                    A->Stage = 3;
                    WcnHalFeatureCapsExchange(A);
                    WcnHalUpdateChannelList(A);
                    if (WcnDxeInit(A)) {
                        WcnHalDelStaSelf(A);
                        WcnHalAddStaSelf(A);
                        A->Stage = 4;
                    }
                }
            }
        } else {
            A->LastError = 2;
        }
    }

    WriteRegDword(L"DbgInitStep", 99);
    WriteRegDword(L"DbgStage",    A->Stage);
    WriteRegDword(L"DbgLastError", A->LastError);

    // 6. Start background DXE poll thread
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

    WifiDisconnectInternal(A, FALSE, 0);

    if (A->Stage >= 3) {
        WcnHalDelStaSelf(A);
        WcnHalStop(A);
    }

    if (A->DxeBase && A->Stage >= 4) {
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
    ((PSANTONI_WIFI_ADAPTER)Ctx)->Paused = TRUE;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS MiniportRestart(NDIS_HANDLE Ctx, PNDIS_MINIPORT_RESTART_PARAMETERS Params)
{
    UNREFERENCED_PARAMETER(Params);
    ((PSANTONI_WIFI_ADAPTER)Ctx)->Paused = FALSE;
    return NDIS_STATUS_SUCCESS;
}

static VOID MiniportSendNetBufferLists(NDIS_HANDLE Ctx, PNET_BUFFER_LIST NblList, NDIS_PORT_NUMBER Port, ULONG SendFlags)
{
    UNREFERENCED_PARAMETER(Port);
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    ULONG CompleteFlags = NDIS_TEST_SEND_AT_DISPATCH_LEVEL(SendFlags) ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0;

    for (PNET_BUFFER_LIST Cur = NblList; Cur; ) {
        PNET_BUFFER_LIST Next = NET_BUFFER_LIST_NEXT_NBL(Cur);
        NET_BUFFER_LIST_NEXT_NBL(Cur) = NULL;
        NDIS_STATUS St = NDIS_STATUS_SUCCESS;

        if (A->Paused || !A->Connected || A->Stage < 4) {
            St = NDIS_STATUS_MEDIA_DISCONNECTED;
            A->TxDrop++;
        } else {
            PDOT11_EXTSTA_SEND_CONTEXT SendCtx =
                (PDOT11_EXTSTA_SEND_CONTEXT)NET_BUFFER_LIST_INFO(Cur, MediaSpecificInformation);

            for (PNET_BUFFER Nb = NET_BUFFER_LIST_FIRST_NB(Cur); Nb; Nb = NET_BUFFER_NEXT_NB(Nb)) {
                ULONG D11Len = NET_BUFFER_DATA_LENGTH(Nb);
                if (D11Len < 32 || D11Len > MAX_DOT11_FRAME) { A->TxDrop++; continue; }

                UCHAR Raw[MAX_DOT11_FRAME];
                ULONG Copied = 0, Skip = NET_BUFFER_CURRENT_MDL_OFFSET(Nb);
                for (PMDL M = NET_BUFFER_CURRENT_MDL(Nb); M && Copied < D11Len; M = M->Next) {
                    PUCHAR Va = (PUCHAR)MmGetSystemAddressForMdlSafe(M, LowPagePriority);
                    if (!Va) break;
                    ULONG Avail = MmGetMdlByteCount(M) - Skip;
                    ULONG Take  = (D11Len - Copied < Avail) ? (D11Len - Copied) : Avail;
                    RtlCopyMemory(Raw + Copied, Va + Skip, Take);
                    Copied += Take;
                    Skip = 0;
                }
                if (Copied < 32) { A->TxDrop++; continue; }

                ULONG HdrLen = (Raw[0] & 0x80) ? 26UL : 24UL;
                if (Copied < HdrLen + 8) { A->TxDrop++; continue; }

                // Normalize to clean 24-byte non-QoS 802.11 Data frame for WCN3620 TX BD
                UCHAR Dot11[MAX_DOT11_FRAME];
                ULONG PayLen = Copied - HdrLen;
                ULONG OutLen = 24 + PayLen;
                RtlCopyMemory(Dot11, Raw, 24);
                RtlCopyMemory(Dot11 + 24, Raw + HdrLen, PayLen);

                const UCHAR *Llc = Dot11 + 24;
                BOOLEAN IsEapol = (PayLen >= 8 &&
                                   Llc[0] == 0xAA && Llc[1] == 0xAA && Llc[2] == 0x03 &&
                                   Llc[3] == 0x00 && Llc[4] == 0x00 && Llc[5] == 0x00 &&
                                   Llc[6] == 0x88 && Llc[7] == 0x8E);

                BOOLEAN Encrypt = A->DataEncrypted;
                if (SendCtx) {
                    if (SendCtx->usExemptionActionType == DOT11_EXEMPT_ALWAYS) {
                        Encrypt = FALSE;
                    } else if (SendCtx->usExemptionActionType == DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE && !A->PtkInstalled) {
                        Encrypt = FALSE;
                    }
                }
                if (IsEapol && !A->PtkInstalled) {
                    Encrypt = FALSE;
                }

                Dot11[0] = 0x08; // Data (non-QoS)
                Dot11[1] = Encrypt ? 0x41 : 0x01; // ToDS=1 | Protected if encrypted
                Dot11[2] = 0x3A; Dot11[3] = 0x01;
                RtlCopyMemory(Dot11 + 4,  A->CurBssid, 6); // Addr1 = BSSID
                RtlCopyMemory(Dot11 + 10, A->SelfMac,  6); // Addr2 = Self

                BOOLEAN Sent = FALSE;
                for (ULONG retry = 0; retry < 20; retry++) {
                    if (WcnDxeTx80211(A, Dot11, OutLen, TRUE, Encrypt, FALSE, FALSE)) {
                        Sent = TRUE;
                        break;
                    }
                    ClearTxInt(A, WCN36XX_DXE_TX_LOW_OFFSET + WCN36XX_DXE_CH_STATUS_OFF, WCN36XX_INT_MASK_CHAN_TX_L);
                    KeStallExecutionProcessor(50);
                }
                if (Sent) {
                    A->TxOk++;
                    A->TxBytes += OutLen;
                    if (IsEapol) A->EapolTxCnt++;
                    A->LastTxActivityTime = KeQueryInterruptTime();
                } else {
                    A->TxDrop++;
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
    for (PNET_BUFFER_LIST Cur = NblList; Cur; ) {
        PNET_BUFFER_LIST Next = NET_BUFFER_LIST_NEXT_NBL(Cur);
        PVOID Blk = Cur->MiniportReserved[0];
        PMDL  Mdl = (PMDL)Cur->MiniportReserved[1];
        NdisFreeNetBufferList(Cur);
        if (Mdl) NdisFreeMdl(Mdl);
        if (Blk) ExFreePoolWithTag(Blk, SANTONI_WIFI_TAG);
        InterlockedDecrement(&A->OutstandingRxNbls);
        Cur = Next;
    }
}

static NDIS_STATUS MiniportOidRequest(NDIS_HANDLE Ctx, PNDIS_OID_REQUEST Req)
{
    PSANTONI_WIFI_ADAPTER A = (PSANTONI_WIFI_ADAPTER)Ctx;
    NDIS_STATUS St = NDIS_STATUS_SUCCESS;

    if (Req->RequestType == NdisRequestQueryInformation || Req->RequestType == NdisRequestQueryStatistics) {
        NDIS_OID Oid  = Req->DATA.QUERY_INFORMATION.Oid;
        PVOID    Buf  = Req->DATA.QUERY_INFORMATION.InformationBuffer;
        ULONG    BufL = Req->DATA.QUERY_INFORMATION.InformationBufferLength;
        ULONG    Out  = 0, Need = 0, Val32 = 0;

        switch (Oid) {
        case OID_GEN_SUPPORTED_LIST:
            Need = sizeof(gSupportedOids);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            RtlCopyMemory(Buf, gSupportedOids, Need); Out = Need; break;
        case OID_GEN_HARDWARE_STATUS:
            Val32 = NdisHardwareStatusReady; Out = 4; break;
        case OID_GEN_MEDIA_SUPPORTED:
        case OID_GEN_MEDIA_IN_USE:
            Val32 = NdisMediumNative802_11; Out = 4; break;
        case OID_GEN_MAXIMUM_LOOKAHEAD:
        case OID_GEN_CURRENT_LOOKAHEAD:
        case OID_GEN_MAXIMUM_FRAME_SIZE:
            Val32 = SANTONI_MTU; Out = 4; break;
        case OID_GEN_MAXIMUM_TOTAL_SIZE:
            Val32 = 1514; Out = 4; break;
        case OID_GEN_TRANSMIT_BUFFER_SPACE:
        case OID_GEN_RECEIVE_BUFFER_SPACE:
            Val32 = 65536; Out = 4; break;
        case OID_GEN_TRANSMIT_BLOCK_SIZE:
        case OID_GEN_RECEIVE_BLOCK_SIZE:
            Val32 = 1; Out = 4; break;
        case OID_GEN_LINK_SPEED:
            Val32 = (ULONG)(SANTONI_LINK_SPEED / 100ULL); Out = 4; break;
        case OID_GEN_VENDOR_ID:
            Val32 = 0x00005143UL; Out = 4; break;
        case OID_GEN_VENDOR_DESCRIPTION: {
            static const CHAR Desc[] = "Qualcomm WCN3620 Native Wi-Fi (Santoni)";
            Need = sizeof(Desc);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            RtlCopyMemory(Buf, Desc, Need); Out = Need; break;
        }
        case OID_GEN_VENDOR_DRIVER_VERSION:
            Val32 = SANTONI_WIFI_VERSION; Out = 4; break;
        case OID_GEN_DRIVER_VERSION:
            Val32 = 0x061EUL; Out = 2; break;
        case OID_GEN_CURRENT_PACKET_FILTER:
            Val32 = A->PacketFilter; Out = 4; break;
        case OID_GEN_MAC_OPTIONS:
            Val32 = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK;
            Out = 4; break;
        case OID_GEN_MEDIA_CONNECT_STATUS:
            Val32 = A->Connected ? NdisMediaStateConnected : NdisMediaStateDisconnected; Out = 4; break;
        case OID_GEN_MAXIMUM_SEND_PACKETS:
            Val32 = 16; Out = 4; break;
        case OID_GEN_XMIT_OK:
            Val32 = (ULONG)A->TxOk; Out = 4; break;
        case OID_GEN_RCV_OK:
            Val32 = (ULONG)A->RxOk; Out = 4; break;
        case OID_GEN_XMIT_ERROR:
            Val32 = A->TxDrop; Out = 4; break;
        case OID_GEN_RCV_ERROR:
            Val32 = 0; Out = 4; break;
        case OID_802_3_MAXIMUM_LIST_SIZE:
            Val32 = 32; Out = 4; break;
        case OID_802_3_PERMANENT_ADDRESS:
        case OID_802_3_CURRENT_ADDRESS:
        case OID_DOT11_MAC_ADDRESS:
        case OID_DOT11_CURRENT_ADDRESS:
            Need = 6;
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            RtlCopyMemory(Buf, A->SelfMac, 6); Out = 6; break;
        case OID_GEN_LINK_STATE: {
            Need = sizeof(NDIS_LINK_STATE);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PNDIS_LINK_STATE Ls = (PNDIS_LINK_STATE)Buf;
            RtlZeroMemory(Ls, Need);
            Ls->Header.Type       = NDIS_OBJECT_TYPE_DEFAULT;
            Ls->Header.Revision   = NDIS_LINK_STATE_REVISION_1;
            Ls->Header.Size       = NDIS_SIZEOF_LINK_STATE_REVISION_1;
            Ls->MediaConnectState = A->Connected ? MediaConnectStateConnected : MediaConnectStateDisconnected;
            Ls->MediaDuplexState  = MediaDuplexStateHalf;
            Ls->XmitLinkSpeed     = A->Connected ? SANTONI_LINK_SPEED : NDIS_LINK_SPEED_UNKNOWN;
            Ls->RcvLinkSpeed      = Ls->XmitLinkSpeed;
            Out = Need; break;
        }
        case OID_GEN_STATISTICS: {
            Need = sizeof(NDIS_STATISTICS_INFO);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PNDIS_STATISTICS_INFO Si = (PNDIS_STATISTICS_INFO)Buf;
            RtlZeroMemory(Si, Need);
            Si->Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
            Si->Header.Revision = NDIS_STATISTICS_INFO_REVISION_1;
            Si->Header.Size     = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
            Si->SupportedStatistics = NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV |
                                      NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT |
                                      NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV |
                                      NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT;
            Si->ifHCInUcastPkts  = A->RxOk;
            Si->ifHCOutUcastPkts = A->TxOk;
            Si->ifHCInOctets     = A->RxBytes;
            Si->ifHCOutOctets    = A->TxBytes;
            Out = Need; break;
        }
        case OID_DOT11_OPERATION_MODE_CAPABILITY: {
            Need = sizeof(DOT11_OPERATION_MODE_CAPABILITY);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_OPERATION_MODE_CAPABILITY Cap = (PDOT11_OPERATION_MODE_CAPABILITY)Buf;
            RtlZeroMemory(Cap, Need);
            Cap->uOpModeCapability = DOT11_OPERATION_MODE_EXTENSIBLE_STATION;
            Out = Need; break;
        }
        case OID_DOT11_CURRENT_OPERATION_MODE: {
            Need = sizeof(DOT11_CURRENT_OPERATION_MODE);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_CURRENT_OPERATION_MODE M = (PDOT11_CURRENT_OPERATION_MODE)Buf;
            RtlZeroMemory(M, Need);
            M->uCurrentOpMode = A->OpMode;
            Out = Need; break;
        }
        case OID_DOT11_NIC_POWER_STATE:
            Need = sizeof(BOOLEAN);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            *(BOOLEAN *)Buf = A->RadioOn; Out = Need; break;
        case OID_DOT11_HARDWARE_PHY_STATE:
        case OID_DOT11_UNICAST_USE_GROUP_ENABLED:
            Need = sizeof(BOOLEAN);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            *(BOOLEAN *)Buf = TRUE; Out = Need; break;
        case OID_DOT11_WME_IMPLEMENTED:
        case OID_DOT11_HIDDEN_NETWORK_ENABLED:
        case OID_DOT11_SAFE_MODE_ENABLED:
        case OID_DOT11_MEDIA_STREAMING_ENABLED:
            Need = sizeof(BOOLEAN);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            *(BOOLEAN *)Buf = FALSE; Out = Need; break;
        case OID_DOT11_EXCLUDE_UNENCRYPTED:
            Need = sizeof(BOOLEAN);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            *(BOOLEAN *)Buf = A->ExcludeUnencrypted; Out = Need; break;
        case OID_DOT11_CURRENT_PHY_ID:
            Val32 = A->CurPhyId; Out = 4; break;
        case OID_DOT11_CURRENT_CHANNEL:
            Val32 = A->CurChannel ? (ULONG)A->CurChannel : 6UL; Out = 4; break;
        case OID_DOT11_MPDU_MAX_LENGTH:
            Val32 = 2346; Out = 4; break;
        case OID_DOT11_CURRENT_TX_POWER_LEVEL:
            Val32 = 1; Out = 4; break;
        case OID_DOT11_AUTO_CONFIG_ENABLED:
            Val32 = A->AutoConfig; Out = 4; break;
        case OID_DOT11_DESIRED_BSS_TYPE:
            Val32 = (ULONG)A->DesiredBssType; Out = 4; break;
        case OID_DOT11_POWER_MGMT_REQUEST:
            Val32 = DOT11_POWER_SAVING_NO_POWER_SAVING; Out = 4; break;
        case OID_DOT11_CIPHER_DEFAULT_KEY_ID:
            Val32 = A->DefaultKeyId; Out = 4; break;
        case OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD:
            Val32 = 2000; Out = 4; break;
        case OID_DOT11_SUPPORTED_POWER_LEVELS: {
            Need = sizeof(DOT11_SUPPORTED_POWER_LEVELS);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_SUPPORTED_POWER_LEVELS Pl = (PDOT11_SUPPORTED_POWER_LEVELS)Buf;
            RtlZeroMemory(Pl, Need);
            Pl->uNumOfSupportedPowerLevels = 1;
            Pl->uTxPowerLevelValues[0]     = 100;
            Out = Need; break;
        }
        case OID_DOT11_SUPPORTED_PHY_TYPES: {
            Need = sizeof(DOT11_SUPPORTED_PHY_TYPES);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_SUPPORTED_PHY_TYPES Pt = (PDOT11_SUPPORTED_PHY_TYPES)Buf;
            RtlZeroMemory(Pt, Need);
            Pt->uNumOfEntries      = 1;
            Pt->uTotalNumOfEntries = 1;
            Pt->dot11PHYType[0]    = dot11_phy_type_erp;
            Out = Need; break;
        }
        case OID_DOT11_DESIRED_PHY_LIST:
        case OID_DOT11_ACTIVE_PHY_LIST: {
            Need = sizeof(DOT11_PHY_ID_LIST);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_PHY_ID_LIST Pl = (PDOT11_PHY_ID_LIST)Buf;
            RtlZeroMemory(Pl, Need);
            Pl->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Pl->Header.Revision    = DOT11_PHY_ID_LIST_REVISION_1;
            Pl->Header.Size        = sizeof(DOT11_PHY_ID_LIST);
            Pl->uNumOfEntries      = 1;
            Pl->uTotalNumOfEntries = 1;
            Pl->dot11PhyId[0]      = (Oid == OID_DOT11_DESIRED_PHY_LIST) ? DOT11_PHY_ID_ANY : 0;
            Out = Need; break;
        }
        case OID_DOT11_OPERATIONAL_RATE_SET: {
            Need = sizeof(DOT11_RATE_SET);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_RATE_SET Rs = (PDOT11_RATE_SET)Buf;
            RtlZeroMemory(Rs, Need);
            static const UCHAR OpRates[12] = { 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24, 0x30, 0x48, 0x60, 0x6C };
            Rs->uRateSetLength = 12;
            RtlCopyMemory(Rs->ucRateSet, OpRates, 12);
            Out = Need; break;
        }
        case OID_DOT11_DATA_RATE_MAPPING_TABLE: {
            Need = sizeof(DOT11_DATA_RATE_MAPPING_TABLE);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_DATA_RATE_MAPPING_TABLE Tbl = (PDOT11_DATA_RATE_MAPPING_TABLE)Buf;
            RtlZeroMemory(Tbl, Need);
            Tbl->Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
            Tbl->Header.Revision = DOT11_DATA_RATE_MAPPING_TABLE_REVISION_1;
            Tbl->Header.Size     = sizeof(DOT11_DATA_RATE_MAPPING_TABLE);
            static const UCHAR Rates[12] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 };
            Tbl->uDataRateMappingLength = 12;
            for (ULONG i = 0; i < 12; i++) {
                Tbl->DataRateMappingEntries[i].ucDataRateIndex = Rates[i];
                Tbl->DataRateMappingEntries[i].usDataRateValue = Rates[i];
            }
            Out = Need; break;
        }
        case OID_DOT11_RECV_SENSITIVITY_LIST: {
            Need = sizeof(DOT11_RECV_SENSITIVITY_LIST);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_RECV_SENSITIVITY_LIST Rsl = (PDOT11_RECV_SENSITIVITY_LIST)Buf;
            RtlZeroMemory(Rsl, Need);
            Rsl->uNumOfEntries      = 1;
            Rsl->uTotalNumOfEntries = 1;
            Rsl->dot11RecvSensitivity[0].ucDataRate = 108;
            Rsl->dot11RecvSensitivity[0].lRSSIMin   = -95;
            Rsl->dot11RecvSensitivity[0].lRSSIMax   = -20;
            Out = Need; break;
        }
        case OID_DOT11_ENUM_BSS_LIST:
            St = HandleEnumBssList(A, Buf, BufL, &Out, &Need);
            break;
        case OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM: {
            Need = sizeof(DOT11_AUTH_ALGORITHM_LIST);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_AUTH_ALGORITHM_LIST Al = (PDOT11_AUTH_ALGORITHM_LIST)Buf;
            RtlZeroMemory(Al, Need);
            Al->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Al->Header.Revision    = DOT11_AUTH_ALGORITHM_LIST_REVISION_1;
            Al->Header.Size        = sizeof(DOT11_AUTH_ALGORITHM_LIST);
            Al->uNumOfEntries      = 1;
            Al->uTotalNumOfEntries = 1;
            Al->AlgorithmIds[0]    = A->AuthAlgo;
            Out = Need; break;
        }
        case OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM:
        case OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM: {
            Need = sizeof(DOT11_CIPHER_ALGORITHM_LIST);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_CIPHER_ALGORITHM_LIST Cl = (PDOT11_CIPHER_ALGORITHM_LIST)Buf;
            RtlZeroMemory(Cl, Need);
            Cl->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Cl->Header.Revision    = DOT11_CIPHER_ALGORITHM_LIST_REVISION_1;
            Cl->Header.Size        = sizeof(DOT11_CIPHER_ALGORITHM_LIST);
            Cl->uNumOfEntries      = 1;
            Cl->uTotalNumOfEntries = 1;
            Cl->AlgorithmIds[0]    = (Oid == OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM) ? A->UcastCipher : A->McastCipher;
            Out = Need; break;
        }
        case OID_DOT11_SUPPORTED_UNICAST_ALGORITHM_PAIR: {
            Need = sizeof(DOT11_AUTH_CIPHER_PAIR_LIST) + 6 * sizeof(DOT11_AUTH_CIPHER_PAIR);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_AUTH_CIPHER_PAIR_LIST Pl = (PDOT11_AUTH_CIPHER_PAIR_LIST)Buf;
            RtlZeroMemory(Pl, Need);
            Pl->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Pl->Header.Revision    = DOT11_AUTH_CIPHER_PAIR_LIST_REVISION_1;
            Pl->Header.Size        = sizeof(DOT11_AUTH_CIPHER_PAIR_LIST);
            Pl->uNumOfEntries      = 7;
            Pl->uTotalNumOfEntries = 7;
            Pl->AuthCipherPairs[0].AuthAlgoId = DOT11_AUTH_ALGO_80211_OPEN; Pl->AuthCipherPairs[0].CipherAlgoId = DOT11_CIPHER_ALGO_NONE;
            Pl->AuthCipherPairs[1].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;   Pl->AuthCipherPairs[1].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[2].AuthAlgoId = DOT11_AUTH_ALGO_RSNA;       Pl->AuthCipherPairs[2].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[3].AuthAlgoId = DOT11_AUTH_ALGO_WPA_PSK;    Pl->AuthCipherPairs[3].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[4].AuthAlgoId = DOT11_AUTH_ALGO_WPA_PSK;    Pl->AuthCipherPairs[4].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
            Pl->AuthCipherPairs[5].AuthAlgoId = DOT11_AUTH_ALGO_WPA;        Pl->AuthCipherPairs[5].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[6].AuthAlgoId = DOT11_AUTH_ALGO_WPA;        Pl->AuthCipherPairs[6].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
            Out = Need; break;
        }
        case OID_DOT11_SUPPORTED_MULTICAST_ALGORITHM_PAIR: {
            Need = sizeof(DOT11_AUTH_CIPHER_PAIR_LIST) + 8 * sizeof(DOT11_AUTH_CIPHER_PAIR);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_AUTH_CIPHER_PAIR_LIST Pl = (PDOT11_AUTH_CIPHER_PAIR_LIST)Buf;
            RtlZeroMemory(Pl, Need);
            Pl->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Pl->Header.Revision    = DOT11_AUTH_CIPHER_PAIR_LIST_REVISION_1;
            Pl->Header.Size        = sizeof(DOT11_AUTH_CIPHER_PAIR_LIST);
            Pl->uNumOfEntries      = 9;
            Pl->uTotalNumOfEntries = 9;
            Pl->AuthCipherPairs[0].AuthAlgoId = DOT11_AUTH_ALGO_80211_OPEN; Pl->AuthCipherPairs[0].CipherAlgoId = DOT11_CIPHER_ALGO_NONE;
            Pl->AuthCipherPairs[1].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;   Pl->AuthCipherPairs[1].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[2].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;   Pl->AuthCipherPairs[2].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
            Pl->AuthCipherPairs[3].AuthAlgoId = DOT11_AUTH_ALGO_RSNA;       Pl->AuthCipherPairs[3].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[4].AuthAlgoId = DOT11_AUTH_ALGO_RSNA;       Pl->AuthCipherPairs[4].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
            Pl->AuthCipherPairs[5].AuthAlgoId = DOT11_AUTH_ALGO_WPA_PSK;    Pl->AuthCipherPairs[5].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[6].AuthAlgoId = DOT11_AUTH_ALGO_WPA_PSK;    Pl->AuthCipherPairs[6].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
            Pl->AuthCipherPairs[7].AuthAlgoId = DOT11_AUTH_ALGO_WPA;        Pl->AuthCipherPairs[7].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
            Pl->AuthCipherPairs[8].AuthAlgoId = DOT11_AUTH_ALGO_WPA;        Pl->AuthCipherPairs[8].CipherAlgoId = DOT11_CIPHER_ALGO_TKIP;
            Out = Need; break;
        }
        case OID_DOT11_DESIRED_SSID_LIST: {
            Need = sizeof(DOT11_SSID_LIST);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_SSID_LIST Sl = (PDOT11_SSID_LIST)Buf;
            RtlZeroMemory(Sl, Need);
            Sl->Header.Type         = NDIS_OBJECT_TYPE_DEFAULT;
            Sl->Header.Revision     = DOT11_SSID_LIST_REVISION_1;
            Sl->Header.Size         = sizeof(DOT11_SSID_LIST);
            Sl->uNumOfEntries       = 1;
            Sl->uTotalNumOfEntries  = 1;
            Sl->SSIDs[0].uSSIDLength = A->DesiredSsidLen;
            if (A->DesiredSsidLen > 0) RtlCopyMemory(Sl->SSIDs[0].ucSSID, A->DesiredSsid, A->DesiredSsidLen);
            Out = Need; break;
        }
        case OID_DOT11_DESIRED_BSSID_LIST: {
            ULONG Cnt = A->DesiredBssidCount ? A->DesiredBssidCount : 1;
            if (Cnt > 8) Cnt = 8;
            Need = FIELD_OFFSET(DOT11_BSSID_LIST, BSSIDs) + Cnt * sizeof(DOT11_MAC_ADDRESS);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_BSSID_LIST Bl = (PDOT11_BSSID_LIST)Buf;
            RtlZeroMemory(Bl, Need);
            Bl->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Bl->Header.Revision    = DOT11_BSSID_LIST_REVISION_1;
            Bl->Header.Size        = sizeof(DOT11_BSSID_LIST);
            Bl->uNumOfEntries      = Cnt;
            Bl->uTotalNumOfEntries = Cnt;
            if (A->DesiredBssidCount > 0) {
                for (ULONG i = 0; i < Cnt; i++) RtlCopyMemory(Bl->BSSIDs[i], A->DesiredBssids[i], 6);
            } else {
                RtlFillMemory(Bl->BSSIDs[0], 6, 0xFF);
            }
            Out = Need; break;
        }
        case OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST: {
            ULONG Cnt = (A->ExcludedMacCount <= 4) ? A->ExcludedMacCount : 4;
            Need = FIELD_OFFSET(DOT11_MAC_ADDRESS_LIST, MacAddrs) + (Cnt ? Cnt : 1) * sizeof(DOT11_MAC_ADDRESS);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_MAC_ADDRESS_LIST Ml = (PDOT11_MAC_ADDRESS_LIST)Buf;
            RtlZeroMemory(Ml, Need);
            Ml->Header.Type        = NDIS_OBJECT_TYPE_DEFAULT;
            Ml->Header.Revision    = DOT11_MAC_ADDRESS_LIST_REVISION_1;
            Ml->Header.Size        = sizeof(DOT11_MAC_ADDRESS_LIST);
            Ml->uNumOfEntries      = Cnt;
            Ml->uTotalNumOfEntries = Cnt;
            for (ULONG i = 0; i < Cnt; i++) RtlCopyMemory(Ml->MacAddrs[i], A->ExcludedMacs[i], 6);
            Out = Need; break;
        }
        case OID_DOT11_EXTSTA_CAPABILITY: {
            Need = sizeof(DOT11_EXTSTA_CAPABILITY);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_EXTSTA_CAPABILITY Cap = (PDOT11_EXTSTA_CAPABILITY)Buf;
            RtlZeroMemory(Cap, Need);
            Cap->Header.Type                 = NDIS_OBJECT_TYPE_DEFAULT;
            Cap->Header.Revision             = DOT11_EXTSTA_CAPABILITY_REVISION_1;
            Cap->Header.Size                 = sizeof(DOT11_EXTSTA_CAPABILITY);
            Cap->uScanSSIDListSize           = 4;
            Cap->uDesiredBSSIDListSize       = 8;
            Cap->uDesiredSSIDListSize        = 1;
            Cap->uExcludedMacAddressListSize = 4;
            Cap->uPrivacyExemptionListSize   = 32;
            Cap->uKeyMappingTableSize        = 4;
            Cap->uDefaultKeyTableSize        = 4;
            Cap->uWEPKeyValueMaxLength       = 13;
            Cap->uPMKIDCacheSize             = 3;
            Cap->uMaxNumPerSTADefaultKeyTables = 0;
            Out = Need; break;
        }
        case OID_DOT11_ENUM_ASSOCIATION_INFO: {
            Need = sizeof(DOT11_ASSOCIATION_INFO_LIST);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_ASSOCIATION_INFO_LIST Ail = (PDOT11_ASSOCIATION_INFO_LIST)Buf;
            RtlZeroMemory(Ail, Need);
            Ail->Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
            Ail->Header.Revision = DOT11_ASSOCIATION_INFO_LIST_REVISION_1;
            Ail->Header.Size     = sizeof(DOT11_ASSOCIATION_INFO_LIST);
            if (A->Connected) {
                Ail->uNumOfEntries      = 1;
                Ail->uTotalNumOfEntries = 1;
                RtlCopyMemory(Ail->dot11AssocInfo[0].PeerMacAddress, A->CurBssid, 6);
                RtlCopyMemory(Ail->dot11AssocInfo[0].BSSID, A->CurBssid, 6);
                Ail->dot11AssocInfo[0].dot11AssociationState = dot11_assoc_state_auth_assoc;
                Ail->dot11AssocInfo[0].usAssociationID       = A->AssocId;
                Ail->dot11AssocInfo[0].usListenInterval      = 10;
            }
            Out = Need; break;
        }
        case OID_DOT11_STATISTICS: {
            Need = sizeof(DOT11_STATISTICS);
            if (BufL < Need) { St = NDIS_STATUS_BUFFER_TOO_SHORT; break; }
            PDOT11_STATISTICS Ds = (PDOT11_STATISTICS)Buf;
            RtlZeroMemory(Ds, Need);
            Ds->Header.Type     = NDIS_OBJECT_TYPE_DEFAULT;
            Ds->Header.Revision = DOT11_STATISTICS_REVISION_1;
            Ds->Header.Size     = sizeof(DOT11_STATISTICS);
            Ds->ullFourWayHandshakeFailures = 0;
            Out = Need; break;
        }
        default:
            St = NDIS_STATUS_NOT_SUPPORTED;
            break;
        }

        if (St == NDIS_STATUS_SUCCESS && Out > 0 && Need == 0) {
            if (BufL < Out) { Need = Out; St = NDIS_STATUS_BUFFER_TOO_SHORT; }
            else RtlCopyMemory(Buf, &Val32, Out);
        }
        Req->DATA.QUERY_INFORMATION.BytesWritten = (St == NDIS_STATUS_SUCCESS) ? Out : 0;
        Req->DATA.QUERY_INFORMATION.BytesNeeded  = Need;
        return St;
    }

    if (Req->RequestType == NdisRequestSetInformation) {
        NDIS_OID Oid  = Req->DATA.SET_INFORMATION.Oid;
        PVOID    Buf  = Req->DATA.SET_INFORMATION.InformationBuffer;
        ULONG    BufL = Req->DATA.SET_INFORMATION.InformationBufferLength;
        Req->DATA.SET_INFORMATION.BytesRead = BufL;

        switch (Oid) {
        case OID_GEN_CURRENT_PACKET_FILTER:
            if (BufL >= 4) A->PacketFilter = *(PULONG)Buf;
            break;
        case OID_GEN_CURRENT_LOOKAHEAD:
            if (BufL >= 4) A->Lookahead = *(PULONG)Buf;
            break;
        case OID_DOT11_CURRENT_OPERATION_MODE:
            if (BufL >= sizeof(DOT11_CURRENT_OPERATION_MODE))
                A->OpMode = ((PDOT11_CURRENT_OPERATION_MODE)Buf)->uCurrentOpMode;
            break;
        case OID_DOT11_NIC_POWER_STATE:
            if (BufL >= sizeof(BOOLEAN)) {
                BOOLEAN NewState = *(BOOLEAN *)Buf;
                A->RadioOn = NewState;
                if (!NewState && A->Connected) {
                    ExAcquireFastMutex(&A->OpMutex);
                    WifiDisconnectInternal(A, TRUE, DOT11_DISASSOC_REASON_OS);
                    ExReleaseFastMutex(&A->OpMutex);
                }
            }
            break;
        case OID_DOT11_CURRENT_PHY_ID:
            if (BufL >= 4) A->CurPhyId = *(PULONG)Buf;
            break;
        case OID_DOT11_AUTO_CONFIG_ENABLED:
            if (BufL >= 4) A->AutoConfig = *(PULONG)Buf;
            break;
        case OID_DOT11_EXCLUDE_UNENCRYPTED:
            if (BufL >= sizeof(BOOLEAN)) A->ExcludeUnencrypted = *(BOOLEAN *)Buf;
            break;
        case OID_DOT11_DESIRED_BSS_TYPE:
            if (BufL >= 4) A->DesiredBssType = *(DOT11_BSS_TYPE *)Buf;
            break;
        case OID_DOT11_DESIRED_SSID_LIST:
            if (BufL >= sizeof(DOT11_SSID_LIST)) {
                PDOT11_SSID_LIST Sl = (PDOT11_SSID_LIST)Buf;
                if (Sl->uNumOfEntries > 0 && Sl->SSIDs[0].uSSIDLength <= 32) {
                    A->DesiredSsidLen = Sl->SSIDs[0].uSSIDLength;
                    RtlCopyMemory(A->DesiredSsid, Sl->SSIDs[0].ucSSID, A->DesiredSsidLen);
                } else {
                    A->DesiredSsidLen = 0;
                }
            }
            break;
        case OID_DOT11_DESIRED_BSSID_LIST:
            if (BufL >= (ULONG)FIELD_OFFSET(DOT11_BSSID_LIST, BSSIDs)) {
                PDOT11_BSSID_LIST Bl = (PDOT11_BSSID_LIST)Buf;
                ULONG MaxFit = (BufL - (ULONG)FIELD_OFFSET(DOT11_BSSID_LIST, BSSIDs)) / sizeof(DOT11_MAC_ADDRESS);
                ULONG Cnt = Bl->uNumOfEntries;
                if (Cnt > MaxFit) Cnt = MaxFit;
                if (Cnt > 8) Cnt = 8;
                A->DesiredBssidCount = Cnt;
                for (ULONG i = 0; i < Cnt; i++) RtlCopyMemory(A->DesiredBssids[i], Bl->BSSIDs[i], 6);
            }
            break;
        case OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST:
            if (BufL >= (ULONG)FIELD_OFFSET(DOT11_MAC_ADDRESS_LIST, MacAddrs)) {
                PDOT11_MAC_ADDRESS_LIST Ml = (PDOT11_MAC_ADDRESS_LIST)Buf;
                ULONG MaxFit = (BufL - (ULONG)FIELD_OFFSET(DOT11_MAC_ADDRESS_LIST, MacAddrs)) / sizeof(DOT11_MAC_ADDRESS);
                ULONG Cnt = Ml->uNumOfEntries;
                if (Cnt > MaxFit) Cnt = MaxFit;
                if (Cnt > 4) Cnt = 4;
                A->ExcludedMacCount = Cnt;
                for (ULONG i = 0; i < Cnt; i++) RtlCopyMemory(A->ExcludedMacs[i], Ml->MacAddrs[i], 6);
            }
            break;
        case OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM:
            if (BufL >= sizeof(DOT11_AUTH_ALGORITHM_LIST)) {
                PDOT11_AUTH_ALGORITHM_LIST Al = (PDOT11_AUTH_ALGORITHM_LIST)Buf;
                if (Al->uNumOfEntries > 0) A->AuthAlgo = Al->AlgorithmIds[0];
            }
            break;
        case OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM:
            if (BufL >= sizeof(DOT11_CIPHER_ALGORITHM_LIST)) {
                PDOT11_CIPHER_ALGORITHM_LIST Cl = (PDOT11_CIPHER_ALGORITHM_LIST)Buf;
                if (Cl->uNumOfEntries > 0) A->UcastCipher = Cl->AlgorithmIds[0];
            }
            break;
        case OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM:
            if (BufL >= (ULONG)FIELD_OFFSET(DOT11_CIPHER_ALGORITHM_LIST, AlgorithmIds)) {
                PDOT11_CIPHER_ALGORITHM_LIST Cl = (PDOT11_CIPHER_ALGORITHM_LIST)Buf;
                ULONG MaxFit = (BufL - (ULONG)FIELD_OFFSET(DOT11_CIPHER_ALGORITHM_LIST, AlgorithmIds)) / sizeof(DOT11_CIPHER_ALGORITHM);
                ULONG Cnt = Cl->uNumOfEntries;
                if (Cnt > MaxFit) Cnt = MaxFit;
                if (Cnt > 8) Cnt = 8;
                A->McastCipherCount = Cnt;
                for (ULONG i = 0; i < Cnt; i++) A->McastCiphers[i] = Cl->AlgorithmIds[i];
                if (Cnt > 0) A->McastCipher = Cl->AlgorithmIds[0];
            }
            break;
        case OID_DOT11_CIPHER_DEFAULT_KEY_ID:
            if (BufL >= 4) A->DefaultKeyId = *(PULONG)Buf;
            break;
        case OID_DOT11_CIPHER_DEFAULT_KEY:
            if (BufL >= sizeof(DOT11_CIPHER_DEFAULT_KEY_VALUE)) {
                PDOT11_CIPHER_DEFAULT_KEY_VALUE Kv = (PDOT11_CIPHER_DEFAULT_KEY_VALUE)Buf;
                if (Kv->bDelete) {
                    A->GtkSaved = FALSE;
                } else if (BufL >= (ULONG)(FIELD_OFFSET(DOT11_CIPHER_DEFAULT_KEY_VALUE, ucKey) + Kv->usKeyLength)) {
                    if (Kv->AlgorithmId == DOT11_CIPHER_ALGO_CCMP) {
                        const UCHAR *K = ExtractCcmpKey(Kv->ucKey, Kv->usKeyLength);
                        if (K) WifiApplyDefaultKey(A, (UCHAR)Kv->uKeyIndex, WCN36XX_HAL_ED_CCMP, K, 16);
                    } else if (Kv->AlgorithmId == DOT11_CIPHER_ALGO_TKIP) {
                        const UCHAR *K = ExtractTkipKey(Kv->ucKey, Kv->usKeyLength);
                        if (K) WifiApplyDefaultKey(A, (UCHAR)Kv->uKeyIndex, WCN36XX_HAL_ED_TKIP, K, 32);
                    }
                }
            }
            break;
        case OID_DOT11_CIPHER_KEY_MAPPING_KEY:
            if (BufL >= FIELD_OFFSET(DOT11_BYTE_ARRAY, ucBuffer) + sizeof(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE)) {
                PDOT11_BYTE_ARRAY Ba = (PDOT11_BYTE_ARRAY)Buf;
                PDOT11_CIPHER_KEY_MAPPING_KEY_VALUE Kv = (PDOT11_CIPHER_KEY_MAPPING_KEY_VALUE)Ba->ucBuffer;
                if (Kv->bDelete) {
                    A->PtkInstalled  = FALSE;
                    A->DataEncrypted = FALSE;
                } else if (BufL >= (ULONG)(FIELD_OFFSET(DOT11_BYTE_ARRAY, ucBuffer) +
                                           FIELD_OFFSET(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE, ucKey) + Kv->usKeyLength)) {
                    if (Kv->AlgorithmId == DOT11_CIPHER_ALGO_CCMP) {
                        const UCHAR *K = ExtractCcmpKey(Kv->ucKey, Kv->usKeyLength);
                        if (K) WifiApplyUnicastKey(A, WCN36XX_HAL_ED_CCMP, K, 16);
                    } else if (Kv->AlgorithmId == DOT11_CIPHER_ALGO_TKIP) {
                        const UCHAR *K = ExtractTkipKey(Kv->ucKey, Kv->usKeyLength);
                        if (K) WifiApplyUnicastKey(A, WCN36XX_HAL_ED_TKIP, K, 32);
                    }
                }
            }
            break;
        case OID_DOT11_FLUSH_BSS_LIST: {
            KIRQL OldIrql;
            KeAcquireSpinLock(&A->BssLock, &OldIrql);
            A->BssCount = 0;
            KeReleaseSpinLock(&A->BssLock, OldIrql);
            break;
        }
        case OID_DOT11_SCAN_REQUEST:
            WifiDoScanInternal(A, TRUE);
            break;
        case OID_DOT11_CONNECT_REQUEST:
            WifiDoConnect(A);
            break;
        case OID_DOT11_DISCONNECT_REQUEST:
            ExAcquireFastMutex(&A->OpMutex);
            WifiDisconnectInternal(A, TRUE, DOT11_DISASSOC_REASON_OS);
            ExReleaseFastMutex(&A->OpMutex);
            break;
        case OID_DOT11_PMKID_LIST:
        case OID_DOT11_PRIVACY_EXEMPTION_LIST:
        case OID_DOT11_MEDIA_STREAMING_ENABLED:
        case OID_DOT11_SAFE_MODE_ENABLED:
        case OID_DOT11_POWER_MGMT_REQUEST:
        case OID_DOT11_HIDDEN_NETWORK_ENABLED:
        case OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD:
        case OID_DOT11_DESIRED_PHY_LIST:
        case OID_802_3_MULTICAST_LIST:
        case OID_PNP_SET_POWER:
            break;
        default:
            St = NDIS_STATUS_NOT_SUPPORTED;
            break;
        }
        return St;
    }

    if (Req->RequestType == NdisRequestMethod) {
        NDIS_OID Moid = Req->DATA.METHOD_INFORMATION.Oid;
        if (Moid == OID_DOT11_RESET_REQUEST) {
            ExAcquireFastMutex(&A->OpMutex);
            WifiDisconnectInternal(A, TRUE, DOT11_DISASSOC_REASON_OS);
            ExReleaseFastMutex(&A->OpMutex);

            A->DesiredSsidLen    = 0;
            A->DesiredBssidCount = 0;
            A->ExcludedMacCount  = 0;
            A->ExcludeUnencrypted = FALSE;

            Req->DATA.METHOD_INFORMATION.BytesRead = Req->DATA.METHOD_INFORMATION.InputBufferLength;
            if (Req->DATA.METHOD_INFORMATION.OutputBufferLength >= sizeof(DOT11_STATUS_INDICATION)) {
                PDOT11_STATUS_INDICATION Si = (PDOT11_STATUS_INDICATION)Req->DATA.METHOD_INFORMATION.InformationBuffer;
                Si->uStatusType = DOT11_STATUS_RESET_CONFIRM;
                Si->ndisStatus  = NDIS_STATUS_SUCCESS;
                Req->DATA.METHOD_INFORMATION.BytesWritten = sizeof(DOT11_STATUS_INDICATION);
            }
            return NDIS_STATUS_SUCCESS;
        }
        if (Moid == OID_DOT11_RECV_SENSITIVITY_LIST) {
            ULONG Need = sizeof(DOT11_RECV_SENSITIVITY_LIST);
            Req->DATA.METHOD_INFORMATION.BytesRead = Req->DATA.METHOD_INFORMATION.InputBufferLength;
            if (Req->DATA.METHOD_INFORMATION.OutputBufferLength < Need) {
                Req->DATA.METHOD_INFORMATION.BytesNeeded = Need;
                return NDIS_STATUS_BUFFER_TOO_SHORT;
            }
            PDOT11_RECV_SENSITIVITY_LIST Rsl = (PDOT11_RECV_SENSITIVITY_LIST)Req->DATA.METHOD_INFORMATION.InformationBuffer;
            RtlZeroMemory(Rsl, Need);
            Rsl->uNumOfEntries      = 1;
            Rsl->uTotalNumOfEntries = 1;
            Rsl->dot11RecvSensitivity[0].ucDataRate = 108;
            Rsl->dot11RecvSensitivity[0].lRSSIMin   = -95;
            Rsl->dot11RecvSensitivity[0].lRSSIMax   = -20;
            Req->DATA.METHOD_INFORMATION.BytesWritten = Need;
            return NDIS_STATUS_SUCCESS;
        }
        if (Moid == OID_DOT11_ENUM_BSS_LIST) {
            ULONG Out = 0, Need = 0;
            Req->DATA.METHOD_INFORMATION.BytesRead = Req->DATA.METHOD_INFORMATION.InputBufferLength;
            NDIS_STATUS Mst = HandleEnumBssList(
                A,
                Req->DATA.METHOD_INFORMATION.InformationBuffer,
                Req->DATA.METHOD_INFORMATION.OutputBufferLength,
                &Out, &Need);
            Req->DATA.METHOD_INFORMATION.BytesWritten = (Mst == NDIS_STATUS_SUCCESS) ? Out : 0;
            Req->DATA.METHOD_INFORMATION.BytesNeeded  = Need;
            return Mst;
        }
        return NDIS_STATUS_NOT_SUPPORTED;
    }

    return NDIS_STATUS_NOT_SUPPORTED;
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
    Chars.MajorDriverVersion  = 3;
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

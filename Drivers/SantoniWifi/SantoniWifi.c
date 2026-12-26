//
// SantoniWifi.c — Stage 1: WCN3620 (Pronto v3) HAL + DXE DMA Bring-up & 2.4 GHz Wi-Fi Scanner
// for Xiaomi Redmi 4X (santoni / MSM8940) — Windows 11 ARM64
//
// Based on upstream Linux drivers/net/wireless/ath/wcn36xx (hal.h, smd.c, dxe.h, dxe.c, txrx.c).
//

#include <ntddk.h>
#include "SantoniWifi.h"

#define SANTONI_WIFI_TAG            'fWnS'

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

// SMD constants (supports both 40-byte and 88-byte channel info)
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

// WCN36XX HAL constants (from Linux wcn36xx/hal.h)
#define WCN36XX_HAL_START_REQ           0U
#define WCN36XX_HAL_STOP_REQ            2U
#define WCN36XX_HAL_INIT_SCAN_REQ       4U
#define WCN36XX_HAL_START_SCAN_REQ      6U
#define WCN36XX_HAL_END_SCAN_REQ        8U
#define WCN36XX_HAL_FINISH_SCAN_REQ     10U
#define WCN36XX_HAL_DOWNLOAD_NV_REQ     55U

#define HAL_SYS_MODE_SCAN               2UL
#define WCN36XX_NV_FRAGMENT_SIZE        3072UL
#define WCN36XX_HAL_BUF_SIZE            4096UL

// Pronto v3 DXE register offsets & flags (from Linux wcn36xx/dxe.h)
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

#define RX_LOW_DESC_NUM             32UL
#define RX_HIGH_DESC_NUM            32UL
#define TX_LOW_DESC_NUM             16UL
#define TX_HIGH_DESC_NUM            8UL
#define RX_BUF_STRIDE               4096UL // 0xF20 max packet fits easily in 4 KB aligned buffer

#pragma pack(push, 1)
typedef struct _SMEM_PTABLE_ENTRY {
    ULONG  Offset;
    ULONG  Size;
    ULONG  Flags;
    USHORT Host0;
    USHORT Host1;
    ULONG  Cacheline;
    ULONG  Reserved[7];
} SMEM_PTABLE_ENTRY;

typedef struct _SMEM_PTABLE {
    ULONG             Magic;
    ULONG             Version;
    ULONG             NumEntries;
    ULONG             Reserved[5];
    SMEM_PTABLE_ENTRY Entries[16];
} SMEM_PTABLE;

typedef struct _SMEM_PARTITION_HEADER {
    ULONG  Magic;
    USHORT Host0;
    USHORT Host1;
    ULONG  Size;
    ULONG  OffsetFreeUncached;
    ULONG  OffsetFreeCached;
    ULONG  Reserved[3];
} SMEM_PARTITION_HEADER;

typedef struct _SMEM_PRIVATE_ENTRY {
    USHORT Canary;
    USHORT Item;
    ULONG  Size;
    USHORT PaddingData;
    USHORT PaddingHdr;
    ULONG  Reserved;
} SMEM_PRIVATE_ENTRY;

typedef struct _SMD_ALLOC_ENTRY {
    CHAR  Name[20];
    ULONG Cid;
    ULONG Flags;
    ULONG RefCount;
} SMD_ALLOC_ENTRY;

typedef struct _WCN36XX_DXE_DESC {
    ULONG Ctrl;
    ULONG FrLen;
    ULONG SrcAddrL;
    ULONG DstAddrL;
    ULONG PhyNextL;
    ULONG SrcAddrH;
    ULONG DstAddrH;
    ULONG PhyNextH;
} WCN36XX_DXE_DESC;

typedef struct _HAL_MSG_HDR {
    USHORT MsgType;
    USHORT MsgVersion;
    ULONG  Len;
} HAL_MSG_HDR;

typedef struct _HAL_CFG_TLV {
    USHORT Id;
    USHORT Len;
    USHORT PadBytes;
    USHORT Reserve;
    ULONG  Value;
} HAL_CFG_TLV;

typedef struct _HAL_START_REQ {
    HAL_MSG_HDR Hdr;
    ULONG       DriverType; // 0 = PRODUCTION
    ULONG       CfgLen;
} HAL_START_REQ;

typedef struct _HAL_START_RSP {
    HAL_MSG_HDR Hdr;
    USHORT      Status;
    UCHAR       Stations;
    UCHAR       Bssids;
    UCHAR       Revision;
    UCHAR       Version;
    UCHAR       Minor;
    UCHAR       Major;
    CHAR        CrmVersion[64];
    CHAR        WlanVersion[64];
} HAL_START_RSP;

typedef struct _HAL_DOWNLOAD_NV_REQ {
    HAL_MSG_HDR Hdr;
    USHORT      FragNumber;
    USHORT      LastFragment;
    ULONG       NvImgBufferSize;
} HAL_DOWNLOAD_NV_REQ;

typedef struct _HAL_INIT_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    ULONG       Mode;          // 2 = HAL_SYS_MODE_SCAN
    UCHAR       Bssid[6];
    UCHAR       Notify;
    UCHAR       FrameType;
    UCHAR       FrameLen;
    UCHAR       MacMgmtHdr[24];
    UCHAR       BssIndex[2];
    UCHAR       ActiveBssCount;
} HAL_INIT_SCAN_REQ;

typedef struct _HAL_START_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR       ScanChannel;
} HAL_START_SCAN_REQ;

typedef struct _HAL_END_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    UCHAR       ScanChannel;
} HAL_END_SCAN_REQ;

typedef struct _HAL_FINISH_SCAN_REQ {
    HAL_MSG_HDR Hdr;
    ULONG       Mode;          // 2 = HAL_SYS_MODE_SCAN
    UCHAR       OperChannel;
    ULONG       CbState;       // 0 = PHY_SINGLE_CHANNEL_CENTERED
    UCHAR       Bssid[6];
    UCHAR       Notify;
    UCHAR       FrameType;
    UCHAR       FrameLen;
    UCHAR       MacMgmtHdr[24];
    UCHAR       BssIndex[2];
    UCHAR       ActiveBssCount;
} HAL_FINISH_SCAN_REQ;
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
    ULONG             Count;
    ULONG             Head;
} DXE_RING;

typedef struct _SANTONI_WIFI_EXT {
    PDEVICE_OBJECT LowerDevice;
    PDEVICE_OBJECT Pdo;

    PUCHAR         SmemBase;
    PUCHAR         ApcsIpcBase;
    PUCHAR         DxeBase;
    PUCHAR         CcuBase;

    SMD_CHANNEL    WlanCtrl;

    DXE_RING       TxLow;
    DXE_RING       TxHigh;
    DXE_RING       RxLow;
    DXE_RING       RxHigh;

    PUCHAR         HalBuf;
    FAST_MUTEX     OpMutex;

    SANTONI_WIFI_STATUS Status;
    BOOLEAN             Started;
} SANTONI_WIFI_EXT, *PSANTONI_WIFI_EXT;

static const struct { USHORT Id; ULONG Val; } gWcn3620CfgVals[] = {
    { 1,   1 },      // CURRENT_TX_ANTENNA
    { 2,   1 },      // CURRENT_RX_ANTENNA
    { 3,   0 },      // LOW_GAIN_OVERRIDE
    { 4,   785 },    // POWER_STATE_PER_CHAIN
    { 5,   5 },      // CAL_PERIOD
    { 6,   1 },      // CAL_CONTROL
    { 7,   0 },      // PROXIMITY
    { 8,   3 },      // NETWORK_DENSITY
    { 9,   6000 },   // MAX_MEDIUM_TIME
    { 10,  64 },     // MAX_MPDUS_IN_AMPDU
    { 11,  2347 },   // RTS_THRESHOLD
    { 12,  15 },     // SHORT_RETRY_LIMIT
    { 13,  15 },     // LONG_RETRY_LIMIT
    { 14,  8000 },   // FRAGMENTATION_THRESHOLD
    { 15,  5 },      // DYNAMIC_THRESHOLD_ZERO
    { 16,  10 },     // DYNAMIC_THRESHOLD_ONE
    { 17,  15 },     // DYNAMIC_THRESHOLD_TWO
    { 18,  0 },      // FIXED_RATE
    { 19,  4 },      // RETRYRATE_POLICY
    { 20,  0 },      // RETRYRATE_SECONDARY
    { 21,  0 },      // RETRYRATE_TERTIARY
    { 22,  5 },      // FORCE_POLICY_PROTECTION
    { 23,  1 },      // FIXED_RATE_MULTICAST_24GHZ
    { 24,  5 },      // FIXED_RATE_MULTICAST_5GHZ
    { 26,  5 },      // DEFAULT_RATE_INDEX_5GHZ
    { 27,  40 },     // MAX_BA_SESSIONS
    { 28,  200 },    // PS_DATA_INACTIVITY_TIMEOUT
    { 29,  1 },      // PS_ENABLE_BCN_FILTER
    { 30,  1 },      // PS_ENABLE_RSSI_MONITOR
    { 31,  20 },     // NUM_BEACON_PER_RSSI_AVERAGE
    { 32,  10 },     // STATS_PERIOD
    { 33,  30000 },  // CFP_MAX_DURATION
    { 34,  0 },      // FRAME_TRANS_ENABLED
    { 40,  128 },    // BA_THRESHOLD_HIGH
    { 41,  2560 },   // MAX_BA_BUFFERS
    { 57,  0 },      // DYNAMIC_PS_POLL_VALUE
    { 64,  1 },      // TX_PWR_CTRL_ENABLE
    { 75,  1 },      // ENABLE_CLOSE_LOOP
    { 99,  0 },      // ENABLE_LPWR_IMG_TRANSITION
    { 87,  120000 }, // BTC_STATIC_LEN_LE_BT
    { 91,  30000 },  // BTC_STATIC_LEN_LE_WLAN
    { 98,  10 },     // MAX_ASSOC_LIMIT
    { 100, 0 },      // ENABLE_MCC_ADAPTIVE_SCHEDULER
    { 210, 133 },    // ENABLE_DYNAMIC_RA_START_RATE
    { 215, 1000 }    // LINK_FAIL_TX_CNT
};

// ============================================================================
// Low-level MMIO, SMD & Telemetry Helpers
// ============================================================================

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

static VOID WriteRegDword(PCWSTR Name, ULONG Val)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"SantoniWifi", Name, REG_DWORD, &Val, sizeof(Val));
}

static VOID SleepMs(ULONG Ms)
{
    LARGE_INTEGER Intv;
    Intv.QuadPart = -(LONGLONG)Ms * 10000LL;
    KeDelayExecutionThread(KernelMode, FALSE, &Intv);
}

static __inline VOID RingWcnssDoorbell(PSANTONI_WIFI_EXT Ext)
{
    if (Ext->ApcsIpcBase) {
        KeMemoryBarrier();
        Wr32(Ext->ApcsIpcBase, APCS_IPC_OFFSET, APCS_IPC_WCNSS_SMD_BIT);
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

static BOOLEAN SmdLocateChannel(PSANTONI_WIFI_EXT Ext, PCSTR TargetName, SMD_CHANNEL *OutCh)
{
    RtlZeroMemory(OutCh, sizeof(*OutCh));
    if (!Ext->SmemBase) return FALSE;
    volatile SMEM_PTABLE *Pt = (volatile SMEM_PTABLE *)(Ext->SmemBase + SMEM_PHYS_SIZE - 0x1000UL);
    if (Pt->Magic != 0x434F5424UL) return FALSE;
    ULONG Num = (Pt->NumEntries > 16UL) ? 16UL : Pt->NumEntries;

    static const USHORT AllocIds[2] = { 13, 266 };
    static const USHORT InfoIds[2]  = { 14, 267 };
    static const USHORT FifoIds[2]  = { 338, 268 };

    for (ULONG p = 0; p < Num; p++) {
        ULONG POff = Pt->Entries[p].Offset, PSize = Pt->Entries[p].Size;
        if (POff == 0 || PSize < sizeof(SMEM_PARTITION_HEADER) || (POff + PSize) > SMEM_PHYS_SIZE) continue;
        if (Pt->Entries[p].Host0 != 0 && Pt->Entries[p].Host1 != 0) continue;
        PUCHAR PartBase = Ext->SmemBase + POff;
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

static VOID SmdOpenChannel(PSANTONI_WIFI_EXT Ext, SMD_CHANNEL *Ch)
{
    if (!Ch->Valid) return;
    if (SmdGetState(Ch, Ch->TxInfo) == SMD_STATE_OPENED) return;

    SmdSetHead(Ch, Ch->TxInfo, 0);
    SmdSetTail(Ch, Ch->TxInfo, 0);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FDSR, SMD_B_FDSR, 1);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FCTS, SMD_B_FCTS, 1);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FCD,  SMD_B_FCD,  1);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FRI,  SMD_B_FRI,  0);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FBLOCKREADINTR, SMD_B_FBLOCKREADINTR, 0);
    SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENING);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
    RingWcnssDoorbell(Ext);

    for (ULONG i = 0; i < 200; i++) {
        ULONG st = SmdGetState(Ch, Ch->RxInfo);
        if (st == SMD_STATE_OPENING || st == SMD_STATE_OPENED) break;
        SleepMs(1);
    }

    SmdSetTail(Ch, Ch->RxInfo, SmdGetHead(Ch, Ch->RxInfo));
    SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENED);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
    RingWcnssDoorbell(Ext);

    for (ULONG i = 0; i < 200; i++) {
        if (SmdGetState(Ch, Ch->RxInfo) == SMD_STATE_OPENED) break;
        SleepMs(1);
    }
}

static BOOLEAN SmdWritePacket(PSANTONI_WIFI_EXT Ext, SMD_CHANNEL *Ch, const UCHAR *Data, ULONG Len)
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
    RingWcnssDoorbell(Ext);
    return TRUE;
}

static BOOLEAN SmdReadPacket(PSANTONI_WIFI_EXT Ext, SMD_CHANNEL *Ch, UCHAR *OutBuf, ULONG MaxLen, PULONG OutLen)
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
        RingWcnssDoorbell(Ext);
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
    RingWcnssDoorbell(Ext);
    *OutLen = CopyLen;
    return TRUE;
}

static BOOLEAN HalSendAndWait(PSANTONI_WIFI_EXT Ext, ULONG SendLen, PULONG OutRspLen)
{
    USHORT ReqType = ((HAL_MSG_HDR *)Ext->HalBuf)->MsgType;
    USHORT ExpRsp  = ReqType + 1;

    // Drain stale packets first
    ULONG DummyLen = 0;
    UCHAR Trash[256];
    while (SmdReadPacket(Ext, &Ext->WlanCtrl, Trash, sizeof(Trash), &DummyLen)) {}

    BOOLEAN Sent = FALSE;
    for (ULONG r = 0; r < 200; r++) {
        if (SmdWritePacket(Ext, &Ext->WlanCtrl, Ext->HalBuf, SendLen)) {
            Sent = TRUE;
            break;
        }
        SleepMs(2);
    }
    if (!Sent) return FALSE;

    for (ULONG w = 0; w < 1000; w++) {
        ULONG RspLen = 0;
        if (SmdReadPacket(Ext, &Ext->WlanCtrl, Ext->HalBuf, WCN36XX_HAL_BUF_SIZE, &RspLen)) {
            if (RspLen >= sizeof(HAL_MSG_HDR)) {
                USHORT RspType = ((HAL_MSG_HDR *)Ext->HalBuf)->MsgType;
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
// WCN3620 HAL NV Load & MAC Start
// ============================================================================

static BOOLEAN WcnHalLoadNv(PSANTONI_WIFI_EXT Ext)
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
    if (!NT_SUCCESS(St)) {
        Ext->Status.LastError = 101; // NV file missing
        return FALSE;
    }

    St = ZwQueryInformationFile(FileHandle, &IoStatus, &FileInfo, sizeof(FileInfo), FileStandardInformation);
    ULONG FileSize = (NT_SUCCESS(St) && FileInfo.EndOfFile.QuadPart > 4 && FileInfo.EndOfFile.QuadPart <= 131072)
                       ? FileInfo.EndOfFile.LowPart : 0;
    if (FileSize == 0) {
        ZwClose(FileHandle);
        Ext->Status.LastError = 102;
        return FALSE;
    }

    PUCHAR NvBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, FileSize, SANTONI_WIFI_TAG);
    if (!NvBuf) {
        ZwClose(FileHandle);
        Ext->Status.LastError = 103;
        return FALSE;
    }

    St = ZwReadFile(FileHandle, NULL, NULL, NULL, &IoStatus, NvBuf, FileSize, NULL, NULL);
    ZwClose(FileHandle);
    if (!NT_SUCCESS(St) || IoStatus.Information < 8) {
        ExFreePoolWithTag(NvBuf, SANTONI_WIFI_TAG);
        Ext->Status.LastError = 104;
        return FALSE;
    }

    PUCHAR Data = NvBuf + 4;
    ULONG  Left = (ULONG)IoStatus.Information - 4;
    USHORT FragNum = 0;
    BOOLEAN Ok = TRUE;

    while (Left > 0) {
        ULONG Frag = (Left > WCN36XX_NV_FRAGMENT_SIZE) ? WCN36XX_NV_FRAGMENT_SIZE : Left;
        HAL_DOWNLOAD_NV_REQ *Req = (HAL_DOWNLOAD_NV_REQ *)Ext->HalBuf;
        RtlZeroMemory(Req, sizeof(*Req));
        Req->Hdr.MsgType      = WCN36XX_HAL_DOWNLOAD_NV_REQ;
        Req->Hdr.MsgVersion   = 0;
        Req->Hdr.Len          = (ULONG)sizeof(*Req) + Frag;
        Req->FragNumber       = FragNum;
        Req->LastFragment     = (Left <= WCN36XX_NV_FRAGMENT_SIZE) ? 1 : 0;
        Req->NvImgBufferSize  = Frag;
        RtlCopyMemory(Ext->HalBuf + sizeof(*Req), Data, Frag);

        ULONG RspLen = 0;
        if (!HalSendAndWait(Ext, Req->Hdr.Len, &RspLen) || RspLen < sizeof(HAL_MSG_HDR) + 4) {
            Ext->Status.LastError = 105;
            Ok = FALSE;
            break;
        }
        ULONG RspSt = *(ULONG *)(Ext->HalBuf + sizeof(HAL_MSG_HDR));
        if (RspSt != 0) {
            Ext->Status.LastError = 106;
            Ok = FALSE;
            break;
        }

        Ext->Status.NvChunks++;
        Data += Frag;
        Left -= Frag;
        FragNum++;
    }

    ExFreePoolWithTag(NvBuf, SANTONI_WIFI_TAG);
    return Ok;
}

static BOOLEAN WcnHalStart(PSANTONI_WIFI_EXT Ext)
{
    HAL_START_REQ *Req = (HAL_START_REQ *)Ext->HalBuf;
    RtlZeroMemory(Req, sizeof(*Req));
    Req->Hdr.MsgType    = WCN36XX_HAL_START_REQ;
    Req->Hdr.MsgVersion = 0;
    Req->DriverType     = 0; // DRIVER_TYPE_PRODUCTION

    ULONG Pos = sizeof(*Req);
    for (ULONG i = 0; i < RTL_NUMBER_OF(gWcn3620CfgVals); i++) {
        HAL_CFG_TLV *Tlv = (HAL_CFG_TLV *)(Ext->HalBuf + Pos);
        Tlv->Id       = gWcn3620CfgVals[i].Id;
        Tlv->Len      = sizeof(ULONG);
        Tlv->PadBytes = 0;
        Tlv->Reserve  = 0;
        Tlv->Value    = gWcn3620CfgVals[i].Val;
        Pos += sizeof(*Tlv);
    }
    Req->Hdr.Len = Pos;
    Req->CfgLen  = Pos - sizeof(*Req);

    ULONG RspLen = 0;
    if (!HalSendAndWait(Ext, Pos, &RspLen) || RspLen < sizeof(HAL_START_RSP)) {
        Ext->Status.LastError = 201;
        return FALSE;
    }

    HAL_START_RSP *Rsp = (HAL_START_RSP *)Ext->HalBuf;
    Ext->Status.HalStartStatus = Rsp->Status;
    if (Rsp->Status != 0) {
        Ext->Status.LastError = 202;
        return FALSE;
    }

    Ext->Status.FwMajor    = Rsp->Major;
    Ext->Status.FwMinor    = Rsp->Minor;
    Ext->Status.FwVersion  = Rsp->Version;
    Ext->Status.FwRevision = Rsp->Revision;
    RtlCopyMemory(Ext->Status.WlanVersion, Rsp->WlanVersion, 64);
    Ext->Status.WlanVersion[64] = '\0';
    RtlCopyMemory(Ext->Status.CrmVersion, Rsp->CrmVersion, 64);
    Ext->Status.CrmVersion[64] = '\0';
    return TRUE;
}

// ============================================================================
// Pronto v3 DXE DMA Initialization & RX Frame Parsing
// ============================================================================

static PVOID AllocDma32(SIZE_T Bytes, PULONG OutPhys32)
{
    PHYSICAL_ADDRESS Low, High, Boundary;
    Low.QuadPart      = 0;
    High.QuadPart     = 0xFFFFFFFFULL; // DXE descriptors use 32-bit physical addresses
    Boundary.QuadPart = 0;
    PVOID Va = MmAllocateContiguousMemorySpecifyCache(Bytes, Low, High, Boundary, MmNonCached);
    if (Va) {
        RtlZeroMemory(Va, Bytes);
        PHYSICAL_ADDRESS Pa = MmGetPhysicalAddress(Va);
        *OutPhys32 = Pa.LowPart;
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
        if (!Ring->Bufs) {
            MmFreeContiguousMemory(Ring->Descs);
            Ring->Descs = NULL;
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
        ULONG NextIdx = (i + 1) % Count;
        d->PhyNextL = Ring->DescsPhys + NextIdx * sizeof(WCN36XX_DXE_DESC);
    }
    KeMemoryBarrier();
    return TRUE;
}

static VOID FreeDxeRing(DXE_RING *Ring)
{
    if (Ring->Bufs)  { MmFreeContiguousMemory(Ring->Bufs);  Ring->Bufs  = NULL; }
    if (Ring->Descs) { MmFreeContiguousMemory(Ring->Descs); Ring->Descs = NULL; }
}

static BOOLEAN WcnDxeInit(PSANTONI_WIFI_EXT Ext)
{
    if (!Ext->DxeBase || !Ext->CcuBase) return FALSE;

    Ext->Status.DxeCsrRaw = Rd32(Ext->DxeBase, WCN36XX_DXE_REG_CSR_RESET);
    Ext->Status.CcuIntRaw = Rd32(Ext->CcuBase, WCN36XX_CCU_DXE_INT_SELECT_PRONTO);
    WriteRegDword(L"DbgDxeCsrRaw", Ext->Status.DxeCsrRaw);
    WriteRegDword(L"DbgCcuIntRaw", Ext->Status.CcuIntRaw);

    if (Ext->Status.DxeCsrRaw == 0xBAADBAADUL || Ext->Status.CcuIntRaw == 0xBAADBAADUL) {
        Ext->Status.LastError = 301; // XPU blocked!
        return FALSE;
    }

    if (!InitDxeRing(&Ext->TxLow,  TX_LOW_DESC_NUM,  FALSE, WCN36XX_DXE_CTRL_TX_L, WCN36XX_DXE_WQ_TX_PRONTO_V3) ||
        !InitDxeRing(&Ext->TxHigh, TX_HIGH_DESC_NUM, FALSE, WCN36XX_DXE_CTRL_TX_H, WCN36XX_DXE_WQ_TX_PRONTO_V3) ||
        !InitDxeRing(&Ext->RxLow,  RX_LOW_DESC_NUM,  TRUE,  WCN36XX_DXE_CTRL_RX_L, WCN36XX_DXE_WQ_RX_L) ||
        !InitDxeRing(&Ext->RxHigh, RX_HIGH_DESC_NUM, TRUE,  WCN36XX_DXE_CTRL_RX_H, WCN36XX_DXE_WQ_RX_H))
    {
        Ext->Status.LastError = 302;
        return FALSE;
    }

    // Reset DXE
    Wr32(Ext->DxeBase, WCN36XX_DXE_REG_CSR_RESET, WCN36XX_DXE_REG_RESET);

    // Select channels for Pronto CCU interrupts
    ULONG IntSel = ((WCN36XX_INT_MASK_CHAN_RX_H | WCN36XX_INT_MASK_CHAN_RX_L) << 16) |
                   WCN36XX_INT_MASK_CHAN_TX_L | WCN36XX_INT_MASK_CHAN_TX_H;
    Wr32(Ext->CcuBase, WCN36XX_CCU_DXE_INT_SELECT_PRONTO, IntSel);

    // TX_L
    Wr32(Ext->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, Ext->TxLow.DescsPhys);
    Wr32(Ext->DxeBase, WCN36XX_DXE_TX_LOW_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, WCN36XX_DXE_WQ_TX_PRONTO_V3);
    (void)Rd32(Ext->DxeBase, WCN36XX_DXE_REG_CH_EN);

    // TX_H
    Wr32(Ext->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, Ext->TxHigh.DescsPhys);
    Wr32(Ext->DxeBase, WCN36XX_DXE_TX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, WCN36XX_DXE_WQ_TX_PRONTO_V3);
    (void)Rd32(Ext->DxeBase, WCN36XX_DXE_REG_CH_EN);

    // RX_L
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, Ext->RxLow.DescsPhys);
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET + WCN36XX_DXE_CH_SRC_ADDR_OFF,  WCN36XX_DXE_WQ_RX_L);
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, Ext->RxLow.Descs[0].PhyNextL);
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_LOW_OFFSET, WCN36XX_DXE_CH_DEFAULT_CTL_RX_L);

    // RX_H
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_NEXT_DESC_OFF, Ext->RxHigh.DescsPhys);
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_SRC_ADDR_OFF,  WCN36XX_DXE_WQ_RX_H);
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_DEST_ADDR_OFF, Ext->RxHigh.Descs[0].PhyNextL);
    Wr32(Ext->DxeBase, WCN36XX_DXE_RX_HIGH_OFFSET, WCN36XX_DXE_CH_DEFAULT_CTL_RX_H);

    // Enable channel interrupt masks so raw status bits latch
    ULONG Mask = Rd32(Ext->DxeBase, WCN36XX_DXE_INT_MASK_REG);
    Mask |= WCN36XX_INT_MASK_CHAN_TX_L | WCN36XX_INT_MASK_CHAN_TX_H |
            WCN36XX_INT_MASK_CHAN_RX_L | WCN36XX_INT_MASK_CHAN_RX_H;
    Wr32(Ext->DxeBase, WCN36XX_DXE_INT_MASK_REG, Mask);

    return TRUE;
}

static VOID RecordBeacon(SANTONI_WIFI_SCAN_RESULT *Res, const UCHAR *Frame, ULONG Len, UCHAR DefChan, CHAR Rssi)
{
    if (Len < 38) return;
    USHORT Fc = (USHORT)Frame[0] | ((USHORT)Frame[1] << 8);
    UCHAR  TypeSub = (UCHAR)(Fc & 0xFCU);
    if (TypeSub != 0x80U && TypeSub != 0x50U) return; // Only Beacon (0x80) & ProbeResp (0x50)

    const UCHAR *Bssid = Frame + 16;
    CHAR  Ssid[33];
    UCHAR SsidLen = 0;
    UCHAR Chan = DefChan;
    UCHAR Sec  = 0;

    RtlZeroMemory(Ssid, sizeof(Ssid));

    // Check Privacy bit in Capability Info (offset 34..35, bit 4)
    USHORT Cap = (USHORT)Frame[34] | ((USHORT)Frame[35] << 8);
    if (Cap & 0x0010U) Sec = 1;

    // Walk tagged IEs starting at offset 36
    ULONG Pos = 36;
    while (Pos + 2 <= Len) {
        UCHAR Tag = Frame[Pos];
        UCHAR TLen = Frame[Pos + 1];
        Pos += 2;
        if (Pos + TLen > Len) break;
        if (Tag == 0 && TLen > 0) {
            SsidLen = (TLen > 32) ? 32 : TLen;
            RtlCopyMemory(Ssid, Frame + Pos, SsidLen);
            Ssid[SsidLen] = '\0';
        } else if (Tag == 3 && TLen == 1) {
            Chan = Frame[Pos];
        } else if (Tag == 48) {
            Sec = 1; // RSN (WPA2)
        }
        Pos += TLen;
    }

    // Update existing BSSID or add new entry
    for (ULONG i = 0; i < Res->Count; i++) {
        if (RtlCompareMemory(Res->Aps[i].Bssid, Bssid, 6) == 6) {
            if (Rssi > Res->Aps[i].Rssi) Res->Aps[i].Rssi = Rssi;
            if (SsidLen > 0 && Res->Aps[i].SsidLen == 0) {
                Res->Aps[i].SsidLen = SsidLen;
                RtlCopyMemory(Res->Aps[i].Ssid, Ssid, 33);
            }
            return;
        }
    }

    if (Res->Count < SANTONI_WIFI_MAX_APS) {
        SANTONI_WIFI_AP *Ap = &Res->Aps[Res->Count++];
        RtlCopyMemory(Ap->Bssid, Bssid, 6);
        Ap->Channel = Chan;
        Ap->Security = Sec;
        Ap->Rssi = Rssi;
        Ap->SsidLen = SsidLen;
        RtlCopyMemory(Ap->Ssid, Ssid, 33);
    }
}

static VOID PollDxeRxRing(
    PSANTONI_WIFI_EXT         Ext,
    DXE_RING                 *Ring,
    ULONG                     RearmCtrl,
    ULONG                     ChMask,
    ULONG                     StatusReg,
    UCHAR                     CurChan,
    SANTONI_WIFI_SCAN_RESULT *ScanRes
)
{
    ULONG IntReason = Rd32(Ext->DxeBase, StatusReg);
    Wr32(Ext->DxeBase, WCN36XX_DXE_0_INT_CLR, ChMask);
    if (IntReason & WCN36XX_CH_STAT_INT_ERR_MASK)  Wr32(Ext->DxeBase, WCN36XX_DXE_0_INT_ERR_CLR,  ChMask);
    if (IntReason & WCN36XX_CH_STAT_INT_DONE_MASK) Wr32(Ext->DxeBase, WCN36XX_DXE_0_INT_DONE_CLR, ChMask);
    if (IntReason & WCN36XX_CH_STAT_INT_ED_MASK)   Wr32(Ext->DxeBase, WCN36XX_DXE_0_INT_ED_CLR,   ChMask);

    ULONG Reaped = 0;
    while (Reaped < Ring->Count) {
        WCN36XX_DXE_DESC *d = &Ring->Descs[Ring->Head];
        if ((READ_REGISTER_ULONG((volatile ULONG *)&d->Ctrl) & WCN36xx_DXE_CTRL_VLD) != 0) {
            break;
        }
        KeMemoryBarrier();

        PUCHAR Buf = Ring->Bufs + Ring->Head * RX_BUF_STRIDE;
        ULONG BdWords[19]; // sizeof(wcn36xx_rx_bd) = 76 bytes = 19 dwords
        for (ULONG k = 0; k < 19; k++) {
            BdWords[k] = Bswap32(((volatile ULONG *)Buf)[k]);
        }

        // wcn36xx_pdu is at BdWords[1..4]:
        // BdWords[3]: pdu_count[6:0], mpdu_data_off[15:7], mpdu_header_off[23:16], mpdu_header_len[31:24]
        // BdWords[4]: reserved[7:0], tid[11:8], bd_ssn[13:12], reserved[15:14], mpdu_len[31:16]
        // BdWords[7]: phy_stat0 -> rssi0 = 100 - ((phy_stat0 >> 24) & 0xFF)
        ULONG HdrOff  = (BdWords[3] >> 16) & 0xFFUL;
        ULONG MpduLen = (BdWords[4] >> 16) & 0xFFFFUL;
        LONG  Rssi    = -(100L - (LONG)((BdWords[7] >> 24) & 0xFFUL));
        if (Rssi < -120) Rssi = -120;
        if (Rssi > -10)  Rssi = -10;

        Ext->Status.RxPacketsTotal++;
        if (ScanRes) ScanRes->RxDuringScan++;

        if (HdrOff >= 76 && MpduLen >= 24 && (HdrOff + MpduLen) <= RX_BUF_STRIDE) {
            USHORT Fc = (USHORT)Buf[HdrOff] | ((USHORT)Buf[HdrOff + 1] << 8);
            UCHAR TypeSub = (UCHAR)(Fc & 0xFCU);
            if (TypeSub == 0x80U || TypeSub == 0x50U) {
                Ext->Status.RxBeaconsTotal++;
                if (ScanRes) {
                    RecordBeacon(ScanRes, Buf + HdrOff, MpduLen, CurChan, (CHAR)Rssi);
                }
            }
        }

        // Re-arm descriptor for next DMA packet
        d->DstAddrL = Ring->BufsPhys + Ring->Head * RX_BUF_STRIDE;
        KeMemoryBarrier();
        WRITE_REGISTER_ULONG((volatile ULONG *)&d->Ctrl, RearmCtrl);

        Ring->Head = (Ring->Head + 1UL) % Ring->Count;
        Reaped++;
    }

    if (Reaped > 0 || (IntReason & (WCN36XX_CH_STAT_INT_DONE_MASK | WCN36XX_CH_STAT_INT_ED_MASK))) {
        Wr32(Ext->DxeBase, WCN36XX_DXE_ENCH_ADDR, ChMask);
    }
}

static NTSTATUS PerformWifiScan(PSANTONI_WIFI_EXT Ext, SANTONI_WIFI_SCAN_RESULT *OutRes)
{
    RtlZeroMemory(OutRes, sizeof(*OutRes));
    if (Ext->Status.Stage < 4) {
        return STATUS_DEVICE_NOT_READY;
    }

    ExAcquireFastMutex(&Ext->OpMutex);

    // 1. INIT_SCAN_REQ
    {
        HAL_INIT_SCAN_REQ *Req = (HAL_INIT_SCAN_REQ *)Ext->HalBuf;
        RtlZeroMemory(Req, sizeof(*Req));
        Req->Hdr.MsgType = WCN36XX_HAL_INIT_SCAN_REQ;
        Req->Hdr.Len     = sizeof(*Req);
        Req->Mode        = HAL_SYS_MODE_SCAN;
        ULONG RspLen = 0;
        HalSendAndWait(Ext, sizeof(*Req), &RspLen);
    }

    // 2. Scan 2.4 GHz channels 1..11 (130 ms passive dwell per channel)
    for (UCHAR ch = 1; ch <= 11; ch++) {
        HAL_START_SCAN_REQ *SReq = (HAL_START_SCAN_REQ *)Ext->HalBuf;
        RtlZeroMemory(SReq, sizeof(*SReq));
        SReq->Hdr.MsgType = WCN36XX_HAL_START_SCAN_REQ;
        SReq->Hdr.Len     = sizeof(*SReq);
        SReq->ScanChannel = ch;
        ULONG RspLen = 0;
        if (HalSendAndWait(Ext, sizeof(*SReq), &RspLen)) {
            for (ULONG t = 0; t < 26; t++) { // 26 * 5 ms = 130 ms
                PollDxeRxRing(Ext, &Ext->RxHigh, WCN36XX_DXE_CTRL_RX_H,
                              WCN36XX_INT_MASK_CHAN_RX_H,
                              WCN36XX_DXE_RX_HIGH_OFFSET + WCN36XX_DXE_CH_STATUS_OFF,
                              ch, OutRes);
                PollDxeRxRing(Ext, &Ext->RxLow, WCN36XX_DXE_CTRL_RX_L,
                              WCN36XX_INT_MASK_CHAN_RX_L,
                              WCN36XX_DXE_RX_LOW_OFFSET + WCN36XX_DXE_CH_STATUS_OFF,
                              ch, OutRes);
                SleepMs(5);
            }

            HAL_END_SCAN_REQ *EReq = (HAL_END_SCAN_REQ *)Ext->HalBuf;
            RtlZeroMemory(EReq, sizeof(*EReq));
            EReq->Hdr.MsgType = WCN36XX_HAL_END_SCAN_REQ;
            EReq->Hdr.Len     = sizeof(*EReq);
            EReq->ScanChannel = ch;
            HalSendAndWait(Ext, sizeof(*EReq), &RspLen);
        }
    }

    // 3. FINISH_SCAN_REQ
    {
        HAL_FINISH_SCAN_REQ *FReq = (HAL_FINISH_SCAN_REQ *)Ext->HalBuf;
        RtlZeroMemory(FReq, sizeof(*FReq));
        FReq->Hdr.MsgType = WCN36XX_HAL_FINISH_SCAN_REQ;
        FReq->Hdr.Len     = sizeof(*FReq);
        FReq->Mode        = HAL_SYS_MODE_SCAN;
        FReq->OperChannel = 1;
        ULONG RspLen = 0;
        HalSendAndWait(Ext, sizeof(*FReq), &RspLen);
    }

    WriteRegDword(L"DbgRxPackets", Ext->Status.RxPacketsTotal);
    WriteRegDword(L"DbgRxBeacons", Ext->Status.RxBeaconsTotal);
    WriteRegDword(L"DbgLastScanAps", OutRes->Count);

    ExReleaseFastMutex(&Ext->OpMutex);
    return STATUS_SUCCESS;
}

// ============================================================================
// Hardware Start / Stop & WDM Dispatch
// ============================================================================

static NTSTATUS StartHardware(PSANTONI_WIFI_EXT Ext)
{
    PHYSICAL_ADDRESS Pa;
    RtlZeroMemory(&Ext->Status, sizeof(Ext->Status));

    Ext->HalBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, WCN36XX_HAL_BUF_SIZE, SANTONI_WIFI_TAG);
    if (!Ext->HalBuf) return STATUS_INSUFFICIENT_RESOURCES;

    Pa.QuadPart = SMEM_PHYS_BASE;     Ext->SmemBase    = (PUCHAR)MmMapIoSpace(Pa, SMEM_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = APCS_IPC_PHYS_BASE; Ext->ApcsIpcBase = (PUCHAR)MmMapIoSpace(Pa, APCS_IPC_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = DXE_PHYS_BASE;      Ext->DxeBase     = (PUCHAR)MmMapIoSpace(Pa, DXE_PHYS_SIZE, MmNonCached);
    Pa.QuadPart = CCU_PHYS_BASE;      Ext->CcuBase     = (PUCHAR)MmMapIoSpace(Pa, CCU_PHYS_SIZE, MmNonCached);

    if (!Ext->SmemBase || !Ext->ApcsIpcBase || !Ext->DxeBase || !Ext->CcuBase) {
        Ext->Status.LastError = 1;
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    // 1. Locate & open WLAN_CTRL SMD channel
    if (!SmdLocateChannel(Ext, "WLAN_CTRL", &Ext->WlanCtrl)) {
        Ext->Status.LastError = 2;
        WriteRegDword(L"DbgStage", 0);
        WriteRegDword(L"DbgLastErr", 2);
        return STATUS_SUCCESS; // Still expose device so 4X Wi-Fi.exe can show diagnostic status!
    }
    SmdOpenChannel(Ext, &Ext->WlanCtrl);
    Ext->Status.Stage = 1;

    // 2. Load NV via WLAN_CTRL HAL
    if (WcnHalLoadNv(Ext)) {
        Ext->Status.Stage = 2;
        // 3. HAL_START_REQ
        if (WcnHalStart(Ext)) {
            Ext->Status.Stage = 3;
            // 4. Init Pronto v3 DXE DMA
            if (WcnDxeInit(Ext)) {
                Ext->Status.Stage = 4; // FULLY READY!
            }
        }
    }

    WriteRegDword(L"DbgStage",   Ext->Status.Stage);
    WriteRegDword(L"DbgLastErr", Ext->Status.LastError);
    WriteRegDword(L"DbgNvChunks",Ext->Status.NvChunks);
    Ext->Started = TRUE;
    return STATUS_SUCCESS;
}

static VOID StopHardware(PSANTONI_WIFI_EXT Ext)
{
    Ext->Started = FALSE;
    if (Ext->DxeBase && Ext->Status.Stage >= 4) {
        Wr32(Ext->DxeBase, WCN36XX_DXE_INT_MASK_REG, 0);
        Wr32(Ext->DxeBase, WCN36XX_DXE_REG_CSR_RESET, WCN36XX_DXE_REG_RESET);
    }
    FreeDxeRing(&Ext->TxLow);
    FreeDxeRing(&Ext->TxHigh);
    FreeDxeRing(&Ext->RxLow);
    FreeDxeRing(&Ext->RxHigh);

    Ext->WlanCtrl.Valid = FALSE;
    if (Ext->SmemBase)    { MmUnmapIoSpace(Ext->SmemBase, SMEM_PHYS_SIZE);        Ext->SmemBase = NULL; }
    if (Ext->ApcsIpcBase) { MmUnmapIoSpace(Ext->ApcsIpcBase, APCS_IPC_PHYS_SIZE); Ext->ApcsIpcBase = NULL; }
    if (Ext->DxeBase)     { MmUnmapIoSpace(Ext->DxeBase, DXE_PHYS_SIZE);          Ext->DxeBase = NULL; }
    if (Ext->CcuBase)     { MmUnmapIoSpace(Ext->CcuBase, CCU_PHYS_SIZE);          Ext->CcuBase = NULL; }
    if (Ext->HalBuf)      { ExFreePoolWithTag(Ext->HalBuf, SANTONI_WIFI_TAG);     Ext->HalBuf = NULL; }
}

static NTSTATUS ForwardSyncComp(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Dev); UNREFERENCED_PARAMETER(Irp);
    KeSetEvent((PKEVENT)Ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS ForwardSync(PDEVICE_OBJECT Lower, PIRP Irp)
{
    KEVENT Ev;
    KeInitializeEvent(&Ev, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, ForwardSyncComp, &Ev, TRUE, TRUE, TRUE);
    NTSTATUS St = IoCallDriver(Lower, Irp);
    if (St == STATUS_PENDING) {
        KeWaitForSingleObject(&Ev, Executive, KernelMode, FALSE, NULL);
        St = Irp->IoStatus.Status;
    }
    return St;
}

static NTSTATUS DispatchCreateClose(PDEVICE_OBJECT Dev, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Dev);
    Irp->IoStatus.Status      = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS DispatchIoctl(PDEVICE_OBJECT Dev, PIRP Irp)
{
    PSANTONI_WIFI_EXT  Ext  = (PSANTONI_WIFI_EXT)Dev->DeviceExtension;
    PIO_STACK_LOCATION Sp   = IoGetCurrentIrpStackLocation(Irp);
    ULONG              Code = Sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG              OutL = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID              Buf  = Irp->AssociatedIrp.SystemBuffer;
    NTSTATUS           St   = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR          Info = 0;

    if (Code == IOCTL_SANTONI_WIFI_STATUS) {
        if (Buf && OutL >= sizeof(SANTONI_WIFI_STATUS)) {
            RtlCopyMemory(Buf, &Ext->Status, sizeof(SANTONI_WIFI_STATUS));
            St   = STATUS_SUCCESS;
            Info = sizeof(SANTONI_WIFI_STATUS);
        } else {
            St = STATUS_BUFFER_TOO_SMALL;
        }
    } else if (Code == IOCTL_SANTONI_WIFI_SCAN) {
        if (Buf && OutL >= sizeof(SANTONI_WIFI_SCAN_RESULT)) {
            St = PerformWifiScan(Ext, (SANTONI_WIFI_SCAN_RESULT *)Buf);
            if (NT_SUCCESS(St)) Info = sizeof(SANTONI_WIFI_SCAN_RESULT);
        } else {
            St = STATUS_BUFFER_TOO_SMALL;
        }
    }

    Irp->IoStatus.Status      = St;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return St;
}

static NTSTATUS DispatchPnp(PDEVICE_OBJECT Dev, PIRP Irp)
{
    PSANTONI_WIFI_EXT  Ext = (PSANTONI_WIFI_EXT)Dev->DeviceExtension;
    PIO_STACK_LOCATION Sp  = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS           St;

    switch (Sp->MinorFunction) {
        case IRP_MN_START_DEVICE:
            St = ForwardSync(Ext->LowerDevice, Irp);
            if (NT_SUCCESS(St)) {
                St = StartHardware(Ext);
            }
            Irp->IoStatus.Status = St;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return St;

        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            StopHardware(Ext);
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(Ext->LowerDevice, Irp);

        case IRP_MN_REMOVE_DEVICE: {
            UNICODE_STRING SymLink;
            RtlInitUnicodeString(&SymLink, SANTONI_WIFI_DOS_NAME);
            IoDeleteSymbolicLink(&SymLink);
            StopHardware(Ext);
            IoSkipCurrentIrpStackLocation(Irp);
            St = IoCallDriver(Ext->LowerDevice, Irp);
            IoDetachDevice(Ext->LowerDevice);
            IoDeleteDevice(Dev);
            return St;
        }

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(Ext->LowerDevice, Irp);
    }
}

static NTSTATUS DispatchPower(PDEVICE_OBJECT Dev, PIRP Irp)
{
    PSANTONI_WIFI_EXT Ext = (PSANTONI_WIFI_EXT)Dev->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(Ext->LowerDevice, Irp);
}

static NTSTATUS DispatchPassThrough(PDEVICE_OBJECT Dev, PIRP Irp)
{
    PSANTONI_WIFI_EXT Ext = (PSANTONI_WIFI_EXT)Dev->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(Ext->LowerDevice, Irp);
}

static NTSTATUS AddDevice(PDRIVER_OBJECT Drv, PDEVICE_OBJECT Pdo)
{
    UNICODE_STRING DevName, SymLink;
    PDEVICE_OBJECT Fdo = NULL;
    RtlInitUnicodeString(&DevName, L"\\Device\\SantoniWifi");
    RtlInitUnicodeString(&SymLink, SANTONI_WIFI_DOS_NAME);

    NTSTATUS St = IoCreateDevice(Drv, sizeof(SANTONI_WIFI_EXT), &DevName, FILE_DEVICE_NETWORK, 0, FALSE, &Fdo);
    if (!NT_SUCCESS(St)) return St;

    PSANTONI_WIFI_EXT Ext = (PSANTONI_WIFI_EXT)Fdo->DeviceExtension;
    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->Pdo = Pdo;
    ExInitializeFastMutex(&Ext->OpMutex);

    Ext->LowerDevice = IoAttachDeviceToDeviceStack(Fdo, Pdo);
    if (!Ext->LowerDevice) {
        IoDeleteDevice(Fdo);
        return STATUS_NO_SUCH_DEVICE;
    }

    IoCreateSymbolicLink(&SymLink, &DevName);
    Fdo->Flags |= DO_BUFFERED_IO | (Ext->LowerDevice->Flags & (DO_POWER_PAGABLE | DO_POWER_INRUSH));
    Fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID Unload(PDRIVER_OBJECT Drv) { UNREFERENCED_PARAMETER(Drv); }

NTSTATUS DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING RegPath)
{
    UNREFERENCED_PARAMETER(RegPath);
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) {
        Drv->MajorFunction[i] = DispatchPassThrough;
    }
    Drv->MajorFunction[IRP_MJ_CREATE]         = DispatchCreateClose;
    Drv->MajorFunction[IRP_MJ_CLOSE]          = DispatchCreateClose;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchIoctl;
    Drv->MajorFunction[IRP_MJ_PNP]            = DispatchPnp;
    Drv->MajorFunction[IRP_MJ_POWER]          = DispatchPower;
    Drv->DriverExtension->AddDevice           = AddDevice;
    Drv->DriverUnload                         = Unload;
    return STATUS_SUCCESS;
}

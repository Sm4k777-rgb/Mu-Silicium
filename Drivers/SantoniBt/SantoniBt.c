//
// SantoniBt.c
// Windows 11 ARM64 Bluetooth Extensible Transport (BthX) Lower Filter Driver
// for Xiaomi Redmi 4X (santoni / MSM8940 / WCN3620 Pronto Bluetooth over Qualcomm SMD).
//
// Interfaces Microsoft BthMini.sys (IOCTL_BTHX_*) directly to the running WCNSS
// firmware's SMD channels APPS_RIVA_BT_CMD and APPS_RIVA_BT_ACL in SMEM partition (0,4).
//

#include <ntddk.h>
#include <bthxddi.h>

#define SANTONI_BT_TAG              'tBnS'

// Hardware physical addresses (fallback if ACPI resources are omitted)
#define SMEM_PHYS_BASE              0x86300000ULL
#define SMEM_PHYS_SIZE              0x00100000UL
#define APCS_IPC_PHYS_BASE          0x0B011000ULL
#define APCS_IPC_PHYS_SIZE          0x00001000UL
#define APCS_IPC_OFFSET             0x08UL
#define APCS_IPC_WCNSS_SMD_BIT      (1UL << 17)

// SMD constants:
// - Byte-aligned channel info: 20 bytes per half (40 bytes pair) -> WCNSS / Pronto!
// - Word-aligned channel info: 44 bytes per half (88 bytes pair) -> RPM / newer edges
#define SMD_STATE_CLOSED            0U
#define SMD_STATE_OPENING           1U
#define SMD_STATE_OPENED            2U
#define SMD_STATE_FLUSHING          3U
#define SMD_STATE_CLOSING           4U
#define SMD_STATE_RESET             5U
#define SMD_STATE_RESET_OPENING     6U

#define SMD_B_STATE                 0x00U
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

#define SMD_W_STATE                 0x00U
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

#define MAX_HCI_PACKET_SIZE         1040U
#define MAX_SMD_PACKET_SIZE         4096U
#define RX_QUEUE_CAPACITY           64U

// WCNSS_CTRL protocol (RF Cold Boot Calibration via WCNSS_qcom_wlan_nv.bin)
#define WCNSS_VERSION_REQ           0x01000000UL
#define WCNSS_VERSION_RESP          0x01000001UL
#define WCNSS_DOWNLOAD_NV_REQ       0x01000002UL
#define WCNSS_DOWNLOAD_NV_RESP      0x01000003UL
#define WCNSS_CBC_COMPLETE_IND      0x01000006UL
#define WCNSS_NV_FRAGMENT_SIZE      3072UL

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
    ULONG             Magic;       // "$TOC" = 0x434F5424
    ULONG             Version;
    ULONG             NumEntries;
    ULONG             Reserved[5];
    SMEM_PTABLE_ENTRY Entries[16];
} SMEM_PTABLE;

typedef struct _SMEM_PARTITION_HEADER {
    ULONG  Magic;                  // "$PRT" = 0x54525024
    USHORT Host0;
    USHORT Host1;
    ULONG  Size;
    ULONG  OffsetFreeUncached;
    ULONG  OffsetFreeCached;
    ULONG  Reserved[3];
} SMEM_PARTITION_HEADER;

typedef struct _SMEM_PRIVATE_ENTRY {
    USHORT Canary;                 // 0xA5A5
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

typedef struct _WCNSS_MSG_HDR {
    ULONG Type;
    ULONG Len;
} WCNSS_MSG_HDR;

typedef struct _WCNSS_DOWNLOAD_NV_REQ_HDR {
    WCNSS_MSG_HDR Hdr;
    USHORT        Seq;
    USHORT        Last;
    ULONG         FragSize;
} WCNSS_DOWNLOAD_NV_REQ_HDR;
#pragma pack(pop)

typedef struct _SMD_CHANNEL {
    BOOLEAN         Valid;
    BOOLEAN         WordAligned;   // TRUE = 88B (word-aligned), FALSE = 40B (byte-aligned)
    ULONG           Cid;
    volatile UCHAR *TxInfo;
    volatile UCHAR *RxInfo;
    volatile UCHAR *TxFifo;
    volatile UCHAR *RxFifo;
    ULONG           FifoHalf;
} SMD_CHANNEL;

typedef struct _RX_PACKET {
    UCHAR Type;
    ULONG Length;
    UCHAR Data[MAX_HCI_PACKET_SIZE];
} RX_PACKET;

typedef struct _RX_CHANNEL_QUEUE {
    LIST_ENTRY PendingIrps;
    RX_PACKET  Ring[RX_QUEUE_CAPACITY];
    ULONG      Head;
    ULONG      Tail;
    ULONG      Count;
} RX_CHANNEL_QUEUE, *PRX_CHANNEL_QUEUE;

typedef struct _SANTONI_BT_EXT {
    PDEVICE_OBJECT LowerDevice;
    PDEVICE_OBJECT Pdo;

    PUCHAR         SmemBase;
    ULONG          SmemSize;
    PUCHAR         ApcsIpcBase;
    ULONG          ApcsIpcSize;

    SMD_CHANNEL    CmdCh;          // APPS_RIVA_BT_CMD
    SMD_CHANNEL    AclCh;          // APPS_RIVA_BT_ACL

    KSPIN_LOCK     Lock;
    KSPIN_LOCK     SmdLock;
    RX_CHANNEL_QUEUE EventQ;       // IOCTL_BTHX_READ_HCI (Type == HciPacketEvent)
    RX_CHANNEL_QUEUE AclQ;         // IOCTL_BTHX_READ_HCI (Type == HciPacketAclData)

    KTIMER         PollTimer;
    KDPC           PollDpc;
    BOOLEAN        Started;
    BOOLEAN        Stopping;

    // Telemetry (persisted to HKLM\SYSTEM\CurrentControlSet\Services\SantoniBt\Parameters)
    ULONG          DbgInfoSize;
    ULONG          DbgSwapped;
    ULONG          DbgOpenSt;
    ULONG          DbgIoctlMask;
    ULONG          DbgTxCount;
    ULONG          DbgRxCount;
    ULONG          DbgLastTx;
    ULONG          DbgLastRx;
    ULONG          DbgNvStatus;
    ULONG          DbgNvChunks;
} SANTONI_BT_EXT, *PSANTONI_BT_EXT;

static VOID WriteRegDword(PCWSTR Name, ULONG Value)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return;
    }
    RtlWriteRegistryValue(
        RTL_REGISTRY_SERVICES,
        L"SantoniBt",
        Name,
        REG_DWORD,
        &Value,
        sizeof(Value)
    );
}

static VOID FlushTelemetry(PSANTONI_BT_EXT Ext)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return;
    }
    WriteRegDword(L"DbgInfoSize",  Ext->DbgInfoSize);
    WriteRegDword(L"DbgSwapped",   Ext->DbgSwapped);
    WriteRegDword(L"DbgOpenSt",    Ext->DbgOpenSt);
    WriteRegDword(L"DbgIoctlMask", Ext->DbgIoctlMask);
    WriteRegDword(L"DbgTxCount",   Ext->DbgTxCount);
    WriteRegDword(L"DbgRxCount",   Ext->DbgRxCount);
    WriteRegDword(L"DbgLastTx",    Ext->DbgLastTx);
    WriteRegDword(L"DbgLastRx",    Ext->DbgLastRx);
    WriteRegDword(L"DbgNvStatus",  Ext->DbgNvStatus);
    WriteRegDword(L"DbgNvChunks",  Ext->DbgNvChunks);
    if (Ext->SmemBase != NULL && Ext->CmdCh.Valid) {
        ULONG CurSt = (SmdGetState(&Ext->CmdCh, Ext->CmdCh.TxInfo) << 16) |
                      (SmdGetState(&Ext->CmdCh, Ext->CmdCh.RxInfo) & 0xFFFFUL);
        ULONG TxP   = (SmdGetHead(&Ext->CmdCh, Ext->CmdCh.TxInfo) << 16) |
                      (SmdGetTail(&Ext->CmdCh, Ext->CmdCh.TxInfo) & 0xFFFFUL);
        ULONG RxP   = (SmdGetHead(&Ext->CmdCh, Ext->CmdCh.RxInfo) << 16) |
                      (SmdGetTail(&Ext->CmdCh, Ext->CmdCh.RxInfo) & 0xFFFFUL);
        WriteRegDword(L"DbgCmdSt",     CurSt);
        WriteRegDword(L"DbgCmdTxPtrs", TxP);
        WriteRegDword(L"DbgCmdRxPtrs", RxP);
    }
}

// ============================================================================
// Low-Level MMIO & APCS IPC Doorbell Helpers
// ============================================================================

static __inline ULONG Rd32(volatile VOID *Base, ULONG Off)
{
    return READ_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)Base + Off));
}

static __inline VOID Wr32(volatile VOID *Base, ULONG Off, ULONG Val)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)((volatile UCHAR *)Base + Off), Val);
}

// Unified accessors supporting both 40-byte (byte-aligned) and 88-byte (word-aligned) SMD info
static __inline ULONG SmdGetState(const SMD_CHANNEL *Ch, volatile UCHAR *Info)
{
    UNREFERENCED_PARAMETER(Ch);
    return Rd32(Info, 0x00U);
}

static __inline VOID SmdSetState(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG Val)
{
    UNREFERENCED_PARAMETER(Ch);
    Wr32(Info, 0x00U, Val);
}

static __inline ULONG SmdGetTail(const SMD_CHANNEL *Ch, volatile UCHAR *Info)
{
    return Rd32(Info, Ch->WordAligned ? SMD_W_TAIL : SMD_B_TAIL);
}

static __inline VOID SmdSetTail(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG Val)
{
    Wr32(Info, Ch->WordAligned ? SMD_W_TAIL : SMD_B_TAIL, Val);
}

static __inline ULONG SmdGetHead(const SMD_CHANNEL *Ch, volatile UCHAR *Info)
{
    return Rd32(Info, Ch->WordAligned ? SMD_W_HEAD : SMD_B_HEAD);
}

static __inline VOID SmdSetHead(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG Val)
{
    Wr32(Info, Ch->WordAligned ? SMD_W_HEAD : SMD_B_HEAD, Val);
}

static __inline ULONG SmdGetFlag(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG WordOff, ULONG ByteOff)
{
    if (Ch->WordAligned) {
        return Rd32(Info, WordOff);
    }
    return (ULONG)READ_REGISTER_UCHAR((volatile UCHAR *)(Info + ByteOff));
}

static __inline VOID SmdSetFlag(const SMD_CHANNEL *Ch, volatile UCHAR *Info, ULONG WordOff, ULONG ByteOff, ULONG Val)
{
    if (Ch->WordAligned) {
        Wr32(Info, WordOff, Val);
    } else {
        WRITE_REGISTER_UCHAR((volatile UCHAR *)(Info + ByteOff), (UCHAR)Val);
    }
}

static __inline VOID RingWcnssDoorbell(PSANTONI_BT_EXT Ext)
{
    if (Ext->ApcsIpcBase != NULL) {
        KeMemoryBarrier();
        Wr32(Ext->ApcsIpcBase, APCS_IPC_OFFSET, APCS_IPC_WCNSS_SMD_BIT);
    }
}

// ============================================================================
// SMEM Private Partition (0, 4) & SMD Channel Discovery / Open
// ============================================================================

static PUCHAR SmemFindPrivateItem(
    PUCHAR PartBase,
    ULONG  PartSize,
    USHORT ItemId,
    PULONG OutSize
)
{
    volatile SMEM_PARTITION_HEADER *Hdr = (volatile SMEM_PARTITION_HEADER *)PartBase;
    if (Hdr->Magic != 0x54525024UL) { // "$PRT"
        return NULL;
    }

    ULONG FreeUncached = Hdr->OffsetFreeUncached;
    if (FreeUncached > PartSize) {
        FreeUncached = PartSize;
    }

    ULONG Off = sizeof(SMEM_PARTITION_HEADER);
    while (Off + sizeof(SMEM_PRIVATE_ENTRY) <= FreeUncached) {
        volatile SMEM_PRIVATE_ENTRY *Ent = (volatile SMEM_PRIVATE_ENTRY *)(PartBase + Off);
        if (Ent->Canary != 0xA5A5U) {
            break;
        }
        ULONG DataOff = Off + sizeof(SMEM_PRIVATE_ENTRY) + (ULONG)Ent->PaddingHdr;
        ULONG NextOff = DataOff + Ent->Size;
        if (NextOff <= Off || NextOff > PartSize) {
            break;
        }
        if (Ent->Item == ItemId) {
            if (OutSize != NULL) {
                *OutSize = (Ent->Size >= Ent->PaddingData) ? (Ent->Size - Ent->PaddingData) : Ent->Size;
            }
            return PartBase + DataOff;
        }
        Off = NextOff;
    }
    return NULL;
}

static BOOLEAN SmdLocateChannel(
    PSANTONI_BT_EXT Ext,
    PCSTR           TargetName,
    SMD_CHANNEL    *OutCh
)
{
    RtlZeroMemory(OutCh, sizeof(*OutCh));
    if (Ext->SmemBase == NULL || Ext->SmemSize < 0x10000UL) {
        return FALSE;
    }

    volatile SMEM_PTABLE *Ptable = (volatile SMEM_PTABLE *)(Ext->SmemBase + Ext->SmemSize - 0x1000UL);
    if (Ptable->Magic != 0x434F5424UL) { // "$TOC"
        return FALSE;
    }

    ULONG Num = Ptable->NumEntries;
    if (Num > 16UL) Num = 16UL;

    static const USHORT AllocTblIds[2] = { 13, 266 };
    static const USHORT InfoBaseIds[2] = { 14, 267 };
    static const USHORT FifoBaseIds[2] = { 338, 268 };

    for (ULONG p = 0; p < Num; p++) {
        ULONG  POff  = Ptable->Entries[p].Offset;
        ULONG  PSize = Ptable->Entries[p].Size;
        USHORT H0    = Ptable->Entries[p].Host0;
        USHORT H1    = Ptable->Entries[p].Host1;
        if (POff == 0 || PSize < sizeof(SMEM_PARTITION_HEADER) || (POff + PSize) > Ext->SmemSize) {
            continue;
        }
        if (H0 != 0 && H1 != 0) {
            continue;
        }

        PUCHAR PartBase = Ext->SmemBase + POff;
        for (ULONG t = 0; t < 2; t++) {
            ULONG  TblSize = 0;
            PUCHAR TblPtr  = SmemFindPrivateItem(PartBase, PSize, AllocTblIds[t], &TblSize);
            if (TblPtr == NULL || TblSize < sizeof(SMD_ALLOC_ENTRY)) {
                continue;
            }
            ULONG Count = TblSize / sizeof(SMD_ALLOC_ENTRY);
            if (Count > 64UL) Count = 64UL;

            for (ULONG i = 0; i < Count; i++) {
                volatile SMD_ALLOC_ENTRY *Ent = (volatile SMD_ALLOC_ENTRY *)(TblPtr + i * sizeof(SMD_ALLOC_ENTRY));
                if (Ent->RefCount == 0) {
                    continue;
                }
                CHAR NameBuf[21];
                for (ULONG k = 0; k < 20; k++) NameBuf[k] = Ent->Name[k];
                NameBuf[20] = '\0';

                if (strcmp(NameBuf, TargetName) == 0) {
                    ULONG  Cid      = Ent->Cid;
                    ULONG  InfoSize = 0;
                    ULONG  FifoSize = 0;
                    PUCHAR InfoPtr  = SmemFindPrivateItem(PartBase, PSize, (USHORT)(InfoBaseIds[t] + Cid), &InfoSize);
                    PUCHAR FifoPtr  = SmemFindPrivateItem(PartBase, PSize, (USHORT)(FifoBaseIds[t] + Cid), &FifoSize);
                    if (InfoPtr != NULL && FifoPtr != NULL &&
                        (InfoSize == (2UL * SMD_B_HALF_SIZE) || InfoSize == (2UL * SMD_W_HALF_SIZE)) &&
                        FifoSize >= 512UL)
                    {
                        BOOLEAN WordAligned = (InfoSize == (2UL * SMD_W_HALF_SIZE));
                        ULONG   HalfSize    = WordAligned ? SMD_W_HALF_SIZE : SMD_B_HALF_SIZE;
                        ULONG   St0         = Rd32(InfoPtr, 0);
                        ULONG   St1         = Rd32(InfoPtr + HalfSize, 0);
                        BOOLEAN SwapSides   = (St0 != 0 && St1 == 0);

                        OutCh->Valid       = TRUE;
                        OutCh->WordAligned = WordAligned;
                        OutCh->Cid         = Cid;
                        OutCh->FifoHalf    = FifoSize / 2UL;
                        if (SwapSides) {
                            OutCh->TxInfo = InfoPtr + HalfSize;
                            OutCh->RxInfo = InfoPtr;
                            OutCh->TxFifo = FifoPtr + OutCh->FifoHalf;
                            OutCh->RxFifo = FifoPtr;
                        } else {
                            OutCh->TxInfo = InfoPtr;
                            OutCh->RxInfo = InfoPtr + HalfSize;
                            OutCh->TxFifo = FifoPtr;
                            OutCh->RxFifo = FifoPtr + OutCh->FifoHalf;
                        }
                        Ext->DbgInfoSize = InfoSize;
                        Ext->DbgSwapped  = SwapSides ? 1UL : 0UL;
                        return TRUE;
                    }
                }
            }
        }
    }

    return FALSE;
}

static VOID SmdOpenChannel(PSANTONI_BT_EXT Ext, SMD_CHANNEL *Ch)
{
    if (!Ch->Valid) {
        return;
    }

    ULONG TxState = SmdGetState(Ch, Ch->TxInfo);
    if (TxState == SMD_STATE_OPENED) {
        return;
    }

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

    // Wait up to 200 ms for WCNSS to be OPENING or OPENED
    for (ULONG i = 0; i < 200; i++) {
        ULONG RxSt = SmdGetState(Ch, Ch->RxInfo);
        if (RxSt == SMD_STATE_OPENING || RxSt == SMD_STATE_OPENED) {
            break;
        }
        KeStallExecutionProcessor(1000);
    }

    // Drain any stale RX bytes and advance to OPENED
    SmdSetTail(Ch, Ch->RxInfo, SmdGetHead(Ch, Ch->RxInfo));
    SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENED);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
    RingWcnssDoorbell(Ext);

    for (ULONG i = 0; i < 200; i++) {
        if (SmdGetState(Ch, Ch->RxInfo) == SMD_STATE_OPENED) {
            break;
        }
        KeStallExecutionProcessor(1000);
    }
}

static BOOLEAN SmdWritePacket(
    PSANTONI_BT_EXT Ext,
    SMD_CHANNEL    *Ch,
    const UCHAR    *Payload,
    ULONG           PayloadLen
)
{
    if (!Ch->Valid || PayloadLen == 0 || PayloadLen > MAX_SMD_PACKET_SIZE) {
        return FALSE;
    }

    KIRQL OldIrql;
    KeAcquireSpinLock(&Ext->SmdLock, &OldIrql);

    // Keep handshake alive if WCNSS transitioned state
    ULONG RxSt = SmdGetState(Ch, Ch->RxInfo);
    if (SmdGetState(Ch, Ch->TxInfo) != SMD_STATE_OPENED &&
        (RxSt == SMD_STATE_OPENING || RxSt == SMD_STATE_OPENED))
    {
        SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENED);
        SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
        RingWcnssDoorbell(Ext);
    }

    ULONG Mask      = Ch->FifoHalf - 1UL;
    ULONG TotalNeed = SMD_PKT_HDR_SIZE + PayloadLen;
    ULONG Head      = SmdGetHead(Ch, Ch->TxInfo);
    ULONG Tail      = SmdGetTail(Ch, Ch->TxInfo);
    ULONG Avail     = (Head == Tail) ? (Ch->FifoHalf - 4UL) : ((Tail - Head - 4UL) & Mask);

    if (Avail < TotalNeed) {
        KeReleaseSpinLock(&Ext->SmdLock, OldIrql);
        return FALSE;
    }

    // Write 20-byte SMD packet header: [PayloadLen, 0, 0, 0, 0]
    UCHAR Hdr[SMD_PKT_HDR_SIZE];
    RtlZeroMemory(Hdr, sizeof(Hdr));
    Hdr[0] = (UCHAR)(PayloadLen & 0xFF);
    Hdr[1] = (UCHAR)((PayloadLen >> 8) & 0xFF);
    Hdr[2] = (UCHAR)((PayloadLen >> 16) & 0xFF);
    Hdr[3] = (UCHAR)((PayloadLen >> 24) & 0xFF);

    ULONG Pos = Head;
    for (ULONG i = 0; i < SMD_PKT_HDR_SIZE; i++) {
        WRITE_REGISTER_UCHAR((volatile UCHAR *)(Ch->TxFifo + Pos), Hdr[i]);
        Pos = (Pos + 1UL) & Mask;
    }
    for (ULONG i = 0; i < PayloadLen; i++) {
        WRITE_REGISTER_UCHAR((volatile UCHAR *)(Ch->TxFifo + Pos), Payload[i]);
        Pos = (Pos + 1UL) & Mask;
    }

    KeMemoryBarrier();
    SmdSetHead(Ch, Ch->TxInfo, Pos);
    SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FHEAD, SMD_B_FHEAD, 1);
    RingWcnssDoorbell(Ext);
    KeReleaseSpinLock(&Ext->SmdLock, OldIrql);
    return TRUE;
}

static BOOLEAN SmdReadPacket(
    PSANTONI_BT_EXT Ext,
    SMD_CHANNEL    *Ch,
    UCHAR          *OutBuf,
    ULONG           MaxLen,
    PULONG          OutLen
)
{
    if (!Ch->Valid) {
        return FALSE;
    }

    KIRQL OldIrql;
    KeAcquireSpinLock(&Ext->SmdLock, &OldIrql);

    // Handle remote SMD state notifications cleanly
    if (SmdGetFlag(Ch, Ch->RxInfo, SMD_W_FSTATE, SMD_B_FSTATE) != 0) {
        SmdSetFlag(Ch, Ch->RxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 0);
        ULONG RxSt = SmdGetState(Ch, Ch->RxInfo);
        if (RxSt == SMD_STATE_OPENING || RxSt == SMD_STATE_OPENED) {
            if (SmdGetState(Ch, Ch->TxInfo) != SMD_STATE_OPENED) {
                SmdSetState(Ch, Ch->TxInfo, SMD_STATE_OPENED);
                SmdSetFlag(Ch, Ch->TxInfo, SMD_W_FSTATE, SMD_B_FSTATE, 1);
                RingWcnssDoorbell(Ext);
            }
        }
    }

    ULONG Mask = Ch->FifoHalf - 1UL;
    ULONG Head = SmdGetHead(Ch, Ch->RxInfo);
    ULONG Tail = SmdGetTail(Ch, Ch->RxInfo);
    ULONG Have = (Head - Tail) & Mask;

    if (Have < SMD_PKT_HDR_SIZE) {
        KeReleaseSpinLock(&Ext->SmdLock, OldIrql);
        return FALSE;
    }

    KeMemoryBarrier();
    UCHAR Hdr[SMD_PKT_HDR_SIZE];
    ULONG Pos = Tail;
    for (ULONG i = 0; i < SMD_PKT_HDR_SIZE; i++) {
        Hdr[i] = READ_REGISTER_UCHAR((volatile UCHAR *)(Ch->RxFifo + Pos));
        Pos = (Pos + 1UL) & Mask;
    }

    ULONG PktLen = (ULONG)Hdr[0] | ((ULONG)Hdr[1] << 8) | ((ULONG)Hdr[2] << 16) | ((ULONG)Hdr[3] << 24);
    if (PktLen == 0 || PktLen > Ch->FifoHalf - SMD_PKT_HDR_SIZE) {
        // Desync recovery: flush RX FIFO
        SmdSetTail(Ch, Ch->RxInfo, Head);
        SmdSetFlag(Ch, Ch->RxInfo, SMD_W_FTAIL, SMD_B_FTAIL, 1);
        RingWcnssDoorbell(Ext);
        KeReleaseSpinLock(&Ext->SmdLock, OldIrql);
        return FALSE;
    }

    if (Have < (SMD_PKT_HDR_SIZE + PktLen)) {
        KeReleaseSpinLock(&Ext->SmdLock, OldIrql);
        return FALSE; // Wait for full packet
    }

    ULONG CopyLen = (PktLen <= MaxLen) ? PktLen : MaxLen;
    for (ULONG i = 0; i < PktLen; i++) {
        UCHAR b = READ_REGISTER_UCHAR((volatile UCHAR *)(Ch->RxFifo + Pos));
        if (i < CopyLen) {
            OutBuf[i] = b;
        }
        Pos = (Pos + 1UL) & Mask;
    }

    KeMemoryBarrier();
    SmdSetTail(Ch, Ch->RxInfo, Pos);
    SmdSetFlag(Ch, Ch->RxInfo, SMD_W_FTAIL, SMD_B_FTAIL, 1);
    RingWcnssDoorbell(Ext);
    KeReleaseSpinLock(&Ext->SmdLock, OldIrql);

    // Patch all-zero BD_ADDR in HCI Command Complete for Read_BD_ADDR (0x1009)
    // Event: [0x0E, len>=10, ncmd, 0x09, 0x10, 0x00, bd0..bd5]
    if (CopyLen >= 12 &&
        OutBuf[0] == 0x0E && OutBuf[3] == 0x09 && OutBuf[4] == 0x10 && OutBuf[5] == 0x00)
    {
        BOOLEAN AllZero = TRUE;
        for (ULONG k = 6; k < 12; k++) {
            if (OutBuf[k] != 0) {
                AllZero = FALSE;
                break;
            }
        }
        if (AllZero) {
            // Deterministic valid Xiaomi OUI MAC: 64:CC:2E:89:40:01 (LSB first)
            OutBuf[6]  = 0x01;
            OutBuf[7]  = 0x40;
            OutBuf[8]  = 0x89;
            OutBuf[9]  = 0x2E;
            OutBuf[10] = 0xCC;
            OutBuf[11] = 0x64;
        }
    }

    *OutLen = CopyLen;
    return TRUE;
}

// ============================================================================
// Pending READ_HCI IRP Queue & 2 ms Polling DPC
// ============================================================================

static VOID SantoniBtReadCancelRoutine(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PSANTONI_BT_EXT Ext = (PSANTONI_BT_EXT)DeviceObject->DeviceExtension;
    KIRQL OldIrql;

    IoReleaseCancelSpinLock(Irp->CancelIrql);

    KeAcquireSpinLock(&Ext->Lock, &OldIrql);
    RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
    KeReleaseSpinLock(&Ext->Lock, OldIrql);

    Irp->IoStatus.Status      = STATUS_CANCELLED;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static PIRP DequeuePendingReadIrpLocked(PRX_CHANNEL_QUEUE Q)
{
    while (!IsListEmpty(&Q->PendingIrps)) {
        PLIST_ENTRY Entry = RemoveHeadList(&Q->PendingIrps);
        PIRP Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(Irp, NULL) != NULL) {
            return Irp;
        }
        // Cancel routine already running; re-initialize link safely so it can unlink cleanly
        InitializeListHead(&Irp->Tail.Overlay.ListEntry);
    }
    return NULL;
}

static VOID CompleteReadIrpWithPacket(PIRP Irp, UCHAR Type, const UCHAR *Data, ULONG Len)
{
    PIO_STACK_LOCATION Sp = IoGetCurrentIrpStackLocation(Irp);
    ULONG OutLen = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PBTHX_HCI_READ_WRITE_CONTEXT Ctx = (PBTHX_HCI_READ_WRITE_CONTEXT)(
        (Irp->UserBuffer != NULL) ? Irp->UserBuffer : Irp->AssociatedIrp.SystemBuffer
    );
    ULONG Needed = FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + Len;

    if (Ctx == NULL || OutLen < Needed) {
        Irp->IoStatus.Status      = STATUS_BUFFER_TOO_SMALL;
        Irp->IoStatus.Information = 0;
    } else {
        Ctx->DataLen = Len;
        Ctx->Type    = Type;
        RtlCopyMemory(Ctx->Data, Data, Len);
        Irp->IoStatus.Status      = STATUS_SUCCESS;
        Irp->IoStatus.Information = Needed;
    }

    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static VOID DeliverOrQueueRxPacket(PSANTONI_BT_EXT Ext, UCHAR Type, const UCHAR *Data, ULONG Len)
{
    KIRQL OldIrql;
    PIRP  Irp = NULL;
    PRX_CHANNEL_QUEUE Q = (Type == (UCHAR)HciPacketAclData) ? &Ext->AclQ : &Ext->EventQ;

    KeAcquireSpinLock(&Ext->Lock, &OldIrql);
    Irp = DequeuePendingReadIrpLocked(Q);
    if (Irp == NULL && Q->Count < RX_QUEUE_CAPACITY) {
        RX_PACKET *Slot = &Q->Ring[Q->Head];
        Slot->Type   = Type;
        Slot->Length = Len;
        RtlCopyMemory(Slot->Data, Data, Len);
        Q->Head = (Q->Head + 1UL) % RX_QUEUE_CAPACITY;
        Q->Count++;
    }
    KeReleaseSpinLock(&Ext->Lock, OldIrql);

    if (Irp != NULL) {
        CompleteReadIrpWithPacket(Irp, Type, Data, Len);
    }
}

static VOID SantoniBtPollDpc(
    PKDPC Dpc,
    PVOID DeferredContext,
    PVOID SystemArgument1,
    PVOID SystemArgument2
)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    PSANTONI_BT_EXT Ext = (PSANTONI_BT_EXT)DeferredContext;
    if (!Ext->Started || Ext->Stopping) {
        return;
    }

    UCHAR Buf[MAX_HCI_PACKET_SIZE];
    ULONG Len = 0;

    // Drain up to 32 HCI Event packets from APPS_RIVA_BT_CMD
    for (ULONG n = 0; n < 32; n++) {
        if (!SmdReadPacket(Ext, &Ext->CmdCh, Buf, sizeof(Buf), &Len)) {
            break;
        }
        Ext->DbgRxCount++;
        if (Len >= 4) {
            Ext->DbgLastRx = (ULONG)Buf[0] | ((ULONG)Buf[1] << 8) | ((ULONG)Buf[2] << 16) | ((ULONG)Buf[3] << 24);
        }
        DeliverOrQueueRxPacket(Ext, (UCHAR)HciPacketEvent, Buf, Len);
    }

    // Drain up to 32 HCI ACL packets from APPS_RIVA_BT_ACL
    for (ULONG n = 0; n < 32; n++) {
        if (!SmdReadPacket(Ext, &Ext->AclCh, Buf, sizeof(Buf), &Len)) {
            break;
        }
        Ext->DbgRxCount++;
        DeliverOrQueueRxPacket(Ext, (UCHAR)HciPacketAclData, Buf, Len);
    }
}

// ============================================================================
// BthX IOCTL Dispatcher
// ============================================================================

static NTSTATUS HandleBthxIoctl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PSANTONI_BT_EXT    Ext = (PSANTONI_BT_EXT)DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION Sp  = IoGetCurrentIrpStackLocation(Irp);
    ULONG              Code = Sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG              InLen  = Sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG              OutLen = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID              InBuf  = (Sp->Parameters.DeviceIoControl.Type3InputBuffer != NULL)
                                  ? Sp->Parameters.DeviceIoControl.Type3InputBuffer
                                  : Irp->AssociatedIrp.SystemBuffer;
    PVOID              OutBuf = (Irp->UserBuffer != NULL)
                                  ? Irp->UserBuffer
                                  : Irp->AssociatedIrp.SystemBuffer;

    switch (Code) {
        case IOCTL_BTHX_GET_VERSION: {
            Ext->DbgIoctlMask |= 0x01UL;
            if (OutBuf == NULL || OutLen < sizeof(BTHX_VERSION)) {
                Irp->IoStatus.Status      = STATUS_BUFFER_TOO_SMALL;
                Irp->IoStatus.Information = 0;
            } else {
                PBTHX_VERSION Ver = (PBTHX_VERSION)OutBuf;
                Ver->Version = BTHX_DDI_VERSION_1;
                Irp->IoStatus.Status      = STATUS_SUCCESS;
                Irp->IoStatus.Information = sizeof(BTHX_VERSION);
            }
            FlushTelemetry(Ext);
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Irp->IoStatus.Status;
        }

        case IOCTL_BTHX_SET_VERSION: {
            Ext->DbgIoctlMask |= 0x02UL;
            Irp->IoStatus.Status      = STATUS_SUCCESS;
            Irp->IoStatus.Information = 0;
            FlushTelemetry(Ext);
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_SUCCESS;
        }

        case IOCTL_BTHX_QUERY_CAPABILITIES: {
            Ext->DbgIoctlMask |= 0x04UL;
            if (OutBuf == NULL || OutLen < sizeof(BTHX_CAPABILITIES)) {
                Irp->IoStatus.Status      = STATUS_BUFFER_TOO_SMALL;
                Irp->IoStatus.Information = 0;
            } else {
                PBTHX_CAPABILITIES Caps = (PBTHX_CAPABILITIES)OutBuf;
                RtlZeroMemory(Caps, sizeof(*Caps));
                Caps->MaxAclTransferInSize = 1024;
                Caps->ScoSupport           = ScoSupportHCIBypass;
                Caps->MaxScoChannels       = 1;
                Caps->IsDeviceIdleCapable  = FALSE;
                Caps->IsDeviceWakeCapable  = FALSE;
                Irp->IoStatus.Status      = STATUS_SUCCESS;
                Irp->IoStatus.Information = sizeof(BTHX_CAPABILITIES);
            }
            FlushTelemetry(Ext);
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Irp->IoStatus.Status;
        }

        case IOCTL_BTHX_WRITE_HCI: {
            Ext->DbgIoctlMask |= 0x08UL;
            if (InBuf == NULL || InLen < FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data)) {
                Irp->IoStatus.Status      = STATUS_INVALID_PARAMETER;
                Irp->IoStatus.Information = 0;
                IoCompleteRequest(Irp, IO_NO_INCREMENT);
                return STATUS_INVALID_PARAMETER;
            }

            PBTHX_HCI_READ_WRITE_CONTEXT Ctx = (PBTHX_HCI_READ_WRITE_CONTEXT)InBuf;
            ULONG PktLen = Ctx->DataLen;
            if (PktLen == 0 || (FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + PktLen) > InLen) {
                Irp->IoStatus.Status      = STATUS_INVALID_PARAMETER;
                Irp->IoStatus.Information = 0;
                IoCompleteRequest(Irp, IO_NO_INCREMENT);
                return STATUS_INVALID_PARAMETER;
            }

            if (PktLen >= 3) {
                Ext->DbgLastTx = (ULONG)Ctx->Data[0] | ((ULONG)Ctx->Data[1] << 8) | ((ULONG)Ctx->Data[2] << 16) | ((ULONG)Ctx->Type << 24);
            }

            BOOLEAN Ok = FALSE;
            SMD_CHANNEL *TxCh = (Ctx->Type == (UCHAR)HciPacketCommand) ? &Ext->CmdCh :
                                ((Ctx->Type == (UCHAR)HciPacketAclData) ? &Ext->AclCh : NULL);
            if (TxCh != NULL) {
                ULONG MaxRetry = (KeGetCurrentIrql() == PASSIVE_LEVEL) ? 40UL : 20UL;
                for (ULONG r = 0; r < MaxRetry; r++) {
                    if (SmdWritePacket(Ext, TxCh, Ctx->Data, PktLen)) {
                        Ok = TRUE;
                        break;
                    }
                    if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
                        LARGE_INTEGER Delay; Delay.QuadPart = -10000LL; // 1 ms
                        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
                    } else {
                        KeStallExecutionProcessor(100);
                    }
                }
            }

            if (Ok) {
                Ext->DbgTxCount++;
                if (OutBuf != NULL && OutLen >= sizeof(ULONG)) {
                    *(PULONG)OutBuf = PktLen;
                    Irp->IoStatus.Information = sizeof(ULONG);
                } else {
                    Irp->IoStatus.Information = PktLen;
                }
                Irp->IoStatus.Status = STATUS_SUCCESS;
            } else {
                Irp->IoStatus.Status      = STATUS_DEVICE_BUSY;
                Irp->IoStatus.Information = 0;
            }
            // Do NOT call FlushTelemetry here! Writing 13 registry keys on every HCI packet causes massive stalls!
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Irp->IoStatus.Status;
        }

        case IOCTL_BTHX_READ_HCI: {
            Ext->DbgIoctlMask |= 0x10UL;
            KIRQL OldIrql;
            BOOLEAN HasPkt = FALSE;
            RX_PACKET LocalPkt;

            // IOCTL_BTHX_READ_HCI input buffer specifies the requested HCI packet type (Event vs ACL)
            UCHAR ReqType = (UCHAR)HciPacketEvent;
            if (InBuf != NULL && InLen >= sizeof(UCHAR)) {
                ReqType = *(PUCHAR)InBuf;
            }
            PRX_CHANNEL_QUEUE Q = (ReqType == (UCHAR)HciPacketAclData) ? &Ext->AclQ : &Ext->EventQ;

            KeAcquireSpinLock(&Ext->Lock, &OldIrql);
            if (Ext->Stopping) {
                KeReleaseSpinLock(&Ext->Lock, OldIrql);
                Irp->IoStatus.Status      = STATUS_CANCELLED;
                Irp->IoStatus.Information = 0;
                IoCompleteRequest(Irp, IO_NO_INCREMENT);
                return STATUS_CANCELLED;
            }

            if (Q->Count > 0) {
                LocalPkt = Q->Ring[Q->Tail];
                Q->Tail = (Q->Tail + 1UL) % RX_QUEUE_CAPACITY;
                Q->Count--;
                HasPkt = TRUE;
            } else {
                IoMarkIrpPending(Irp);
                IoSetCancelRoutine(Irp, SantoniBtReadCancelRoutine);
                if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL) != NULL) {
                    KeReleaseSpinLock(&Ext->Lock, OldIrql);
                    Irp->IoStatus.Status      = STATUS_CANCELLED;
                    Irp->IoStatus.Information = 0;
                    IoCompleteRequest(Irp, IO_NO_INCREMENT);
                    return STATUS_CANCELLED;
                }
                InsertTailList(&Q->PendingIrps, &Irp->Tail.Overlay.ListEntry);
            }
            KeReleaseSpinLock(&Ext->Lock, OldIrql);

            if (HasPkt) {
                CompleteReadIrpWithPacket(Irp, LocalPkt.Type, LocalPkt.Data, LocalPkt.Length);
                return STATUS_SUCCESS;
            }
            return STATUS_PENDING;
        }

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(Ext->LowerDevice, Irp);
    }
}

// ============================================================================
// WCNSS_CTRL NV Download & Cold Boot Calibration (WCNSS_qcom_wlan_nv.bin)
// ============================================================================

static VOID SantoniBtDownloadWcnssNv(PSANTONI_BT_EXT Ext)
{
    SMD_CHANNEL CtrlCh;
    UNICODE_STRING Path;
    OBJECT_ATTRIBUTES ObjAttr;
    IO_STATUS_BLOCK IoStatus;
    HANDLE FileHandle = NULL;
    FILE_STANDARD_INFORMATION FileInfo;
    PUCHAR NvBuf = NULL;
    PUCHAR PktBuf = NULL;
    NTSTATUS Status;

    Ext->DbgNvStatus = 0;
    Ext->DbgNvChunks = 0;

    if (!SmdLocateChannel(Ext, "WCNSS_CTRL", &CtrlCh)) {
        Ext->DbgNvStatus = 1; // WCNSS_CTRL not found
        return;
    }

    // If WCNSS_CTRL is already OPENED (e.g. BT restarted while Wi-Fi is running), skip NV re-download!
    if (SmdGetState(&CtrlCh, CtrlCh.TxInfo) == SMD_STATE_OPENED) {
        Ext->DbgNvStatus = 23; // Already calibrated
        return;
    }

    RtlInitUnicodeString(&Path, L"\\SystemRoot\\System32\\drivers\\WCNSS_qcom_wlan_nv.bin");
    InitializeObjectAttributes(&ObjAttr, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    Status = ZwCreateFile(
        &FileHandle,
        GENERIC_READ | SYNCHRONIZE,
        &ObjAttr,
        &IoStatus,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ,
        FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE,
        NULL,
        0
    );
    if (!NT_SUCCESS(Status)) {
        Ext->DbgNvStatus = 2; // NV file not found
        return;
    }

    Status = ZwQueryInformationFile(FileHandle, &IoStatus, &FileInfo, sizeof(FileInfo), FileStandardInformation);
    ULONG FileSize = (NT_SUCCESS(Status) && FileInfo.EndOfFile.QuadPart > 4 && FileInfo.EndOfFile.QuadPart <= 131072)
                       ? FileInfo.EndOfFile.LowPart
                       : 0;
    if (FileSize == 0) {
        ZwClose(FileHandle);
        Ext->DbgNvStatus = 3; // Invalid NV file size
        return;
    }

    NvBuf  = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, FileSize, SANTONI_BT_TAG);
    PktBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(WCNSS_DOWNLOAD_NV_REQ_HDR) + WCNSS_NV_FRAGMENT_SIZE, SANTONI_BT_TAG);
    if (NvBuf == NULL || PktBuf == NULL) {
        if (NvBuf) ExFreePoolWithTag(NvBuf, SANTONI_BT_TAG);
        if (PktBuf) ExFreePoolWithTag(PktBuf, SANTONI_BT_TAG);
        ZwClose(FileHandle);
        Ext->DbgNvStatus = 4; // OOM
        return;
    }

    Status = ZwReadFile(FileHandle, NULL, NULL, NULL, &IoStatus, NvBuf, FileSize, NULL, NULL);
    ZwClose(FileHandle);
    if (!NT_SUCCESS(Status) || IoStatus.Information < 8) {
        ExFreePoolWithTag(NvBuf, SANTONI_BT_TAG);
        ExFreePoolWithTag(PktBuf, SANTONI_BT_TAG);
        Ext->DbgNvStatus = 5; // Read failed
        return;
    }

    SmdOpenChannel(Ext, &CtrlCh);

    // 1. Send WCNSS_VERSION_REQ
    WCNSS_MSG_HDR VerReq;
    VerReq.Type = WCNSS_VERSION_REQ;
    VerReq.Len  = sizeof(WCNSS_MSG_HDR);
    SmdWritePacket(Ext, &CtrlCh, (const UCHAR *)&VerReq, sizeof(VerReq));

    UCHAR Resp[64];
    ULONG RespLen = 0;
    for (ULONG w = 0; w < 500; w++) {
        if (SmdReadPacket(Ext, &CtrlCh, Resp, sizeof(Resp), &RespLen)) {
            Ext->DbgNvStatus = 10; // Got version resp
            break;
        }
        KeStallExecutionProcessor(1000);
    }

    // 2. Stream WCNSS_qcom_wlan_nv.bin (skip 4-byte header) in 3072-byte fragments
    PUCHAR Data = NvBuf + 4;
    ULONG  Left = (ULONG)IoStatus.Information - 4;
    USHORT Seq  = 0;

    while (Left > 0) {
        ULONG Frag = (Left > WCNSS_NV_FRAGMENT_SIZE) ? WCNSS_NV_FRAGMENT_SIZE : Left;
        WCNSS_DOWNLOAD_NV_REQ_HDR *Req = (WCNSS_DOWNLOAD_NV_REQ_HDR *)PktBuf;
        Req->Hdr.Type = WCNSS_DOWNLOAD_NV_REQ;
        Req->Hdr.Len  = (ULONG)sizeof(WCNSS_DOWNLOAD_NV_REQ_HDR) + Frag;
        Req->Seq      = Seq;
        Req->Last     = (Left <= WCNSS_NV_FRAGMENT_SIZE) ? 1 : 0;
        Req->FragSize = Frag;
        RtlCopyMemory(PktBuf + sizeof(WCNSS_DOWNLOAD_NV_REQ_HDR), Data, Frag);

        // Wait for TX FIFO space if needed
        BOOLEAN Sent = FALSE;
        for (ULONG retry = 0; retry < 500; retry++) {
            if (SmdWritePacket(Ext, &CtrlCh, PktBuf, Req->Hdr.Len)) {
                Sent = TRUE;
                break;
            }
            KeStallExecutionProcessor(1000);
        }
        if (!Sent) {
            Ext->DbgNvStatus = 11; // TX full
            break;
        }

        Ext->DbgNvChunks++;
        Data += Frag;
        Left -= Frag;
        Seq++;
    }

    // 3. Wait up to 1.5s for WCNSS_DOWNLOAD_NV_RESP / WCNSS_CBC_COMPLETE_IND
    if (Left == 0) {
        Ext->DbgNvStatus = 20; // All chunks sent
        for (ULONG w = 0; w < 1500; w++) {
            if (SmdReadPacket(Ext, &CtrlCh, Resp, sizeof(Resp), &RespLen) && RespLen >= 8) {
                ULONG MsgType = *(ULONG *)Resp;
                if (MsgType == WCNSS_DOWNLOAD_NV_RESP) {
                    Ext->DbgNvStatus = 21; // NV_RESP received
                } else if (MsgType == WCNSS_CBC_COMPLETE_IND) {
                    Ext->DbgNvStatus = 22; // CBC COMPLETE!
                    break;
                }
            }
            KeStallExecutionProcessor(1000);
        }
    }

    ExFreePoolWithTag(NvBuf, SANTONI_BT_TAG);
    ExFreePoolWithTag(PktBuf, SANTONI_BT_TAG);
}

// ============================================================================
// Hardware Start / Stop
// ============================================================================

static NTSTATUS SantoniBtStartHardware(PSANTONI_BT_EXT Ext, PCM_RESOURCE_LIST Translated)
{
    PHYSICAL_ADDRESS SmemPhys;
    PHYSICAL_ADDRESS ApcsPhys;
    ULONG SmemLen = SMEM_PHYS_SIZE;
    ULONG ApcsLen = APCS_IPC_PHYS_SIZE;

    SmemPhys.QuadPart = SMEM_PHYS_BASE;
    ApcsPhys.QuadPart = APCS_IPC_PHYS_BASE;

    if (Translated != NULL && Translated->Count > 0) {
        PCM_PARTIAL_RESOURCE_LIST List = &Translated->List[0].PartialResourceList;
        ULONG MemIdx = 0;
        for (ULONG i = 0; i < List->Count; i++) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR Desc = &List->PartialDescriptors[i];
            if (Desc->Type == CmResourceTypeMemory) {
                if (MemIdx == 0) {
                    SmemPhys = Desc->u.Memory.Start;
                    SmemLen  = Desc->u.Memory.Length;
                } else if (MemIdx == 1) {
                    ApcsPhys = Desc->u.Memory.Start;
                    ApcsLen  = Desc->u.Memory.Length;
                }
                MemIdx++;
            }
        }
    }

    Ext->SmemBase = (PUCHAR)MmMapIoSpace(SmemPhys, SmemLen, MmNonCached);
    Ext->SmemSize = SmemLen;
    Ext->ApcsIpcBase = (PUCHAR)MmMapIoSpace(ApcsPhys, ApcsLen, MmNonCached);
    Ext->ApcsIpcSize = ApcsLen;

    if (Ext->SmemBase == NULL || Ext->ApcsIpcBase == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    if (!SmdLocateChannel(Ext, "APPS_RIVA_BT_CMD", &Ext->CmdCh) ||
        !SmdLocateChannel(Ext, "APPS_RIVA_BT_ACL", &Ext->AclCh))
    {
        return STATUS_DEVICE_NOT_READY;
    }

    // Download factory RF calibration (WCNSS_qcom_wlan_nv.bin) over WCNSS_CTRL for Cold Boot Calibration
    SantoniBtDownloadWcnssNv(Ext);

    SmdOpenChannel(Ext, &Ext->CmdCh);
    SmdOpenChannel(Ext, &Ext->AclCh);

    // Program real BD_ADDR into WCN3620 firmware via Qualcomm EDL_NVM_ACCESS_OPCODE (0xFC0B, Tag 2)
    // Matches Linux btqcomsmd / qca_set_bdaddr_rome so the RF baseband has a valid MAC over the air.
    {
        static const UCHAR SetBdAddrCmd[12] = {
            0x0B, 0xFC, 0x09,             // Opcode 0xFC0B, param len = 9
            0x01,                         // EDL_NVM_ACCESS_SET_REQ_CMD
            0x02,                         // TAG_NUM_2 (BD_ADDR)
            0x06,                         // length = 6 bytes
            0x01, 0x40, 0x89, 0x2E, 0xCC, 0x64 // 64:CC:2E:89:40:01 (LSB first)
        };
        if (SmdWritePacket(Ext, &Ext->CmdCh, SetBdAddrCmd, sizeof(SetBdAddrCmd))) {
            UCHAR Dummy[64];
            ULONG DummyLen = 0;
            for (ULONG w = 0; w < 100; w++) {
                if (SmdReadPacket(Ext, &Ext->CmdCh, Dummy, sizeof(Dummy), &DummyLen)) {
                    break;
                }
                KeStallExecutionProcessor(1000);
            }
        }
    }

    Ext->DbgOpenSt = (SmdGetState(&Ext->CmdCh, Ext->CmdCh.TxInfo) << 16) |
                     (SmdGetState(&Ext->CmdCh, Ext->CmdCh.RxInfo) & 0xFFFFUL);
    FlushTelemetry(Ext);

    Ext->Stopping = FALSE;
    Ext->Started  = TRUE;

    LARGE_INTEGER DueTime;
    DueTime.QuadPart = -10000LL; // 1 ms high-responsiveness polling for BT keyboard + mouse + Wi-Fi coex
    KeSetTimerEx(&Ext->PollTimer, DueTime, 1, &Ext->PollDpc);
    return STATUS_SUCCESS;
}

static VOID SantoniBtStopHardware(PSANTONI_BT_EXT Ext)
{
    KIRQL OldIrql;
    LIST_ENTRY CancelList;
    InitializeListHead(&CancelList);

    Ext->Stopping = TRUE;
    Ext->Started  = FALSE;

    KeCancelTimer(&Ext->PollTimer);
    KeFlushQueuedDpcs();
    FlushTelemetry(Ext);

    KeAcquireSpinLock(&Ext->Lock, &OldIrql);
    PIRP Irp;
    while ((Irp = DequeuePendingReadIrpLocked(&Ext->EventQ)) != NULL) {
        InsertTailList(&CancelList, &Irp->Tail.Overlay.ListEntry);
    }
    while ((Irp = DequeuePendingReadIrpLocked(&Ext->AclQ)) != NULL) {
        InsertTailList(&CancelList, &Irp->Tail.Overlay.ListEntry);
    }
    Ext->EventQ.Head = Ext->EventQ.Tail = Ext->EventQ.Count = 0;
    Ext->AclQ.Head   = Ext->AclQ.Tail   = Ext->AclQ.Count   = 0;
    KeReleaseSpinLock(&Ext->Lock, OldIrql);

    while (!IsListEmpty(&CancelList)) {
        PLIST_ENTRY E = RemoveHeadList(&CancelList);
        PIRP P = CONTAINING_RECORD(E, IRP, Tail.Overlay.ListEntry);
        P->IoStatus.Status      = STATUS_CANCELLED;
        P->IoStatus.Information = 0;
        IoCompleteRequest(P, IO_NO_INCREMENT);
    }

    Ext->CmdCh.Valid = FALSE;
    Ext->AclCh.Valid = FALSE;

    if (Ext->SmemBase != NULL) {
        MmUnmapIoSpace(Ext->SmemBase, Ext->SmemSize);
        Ext->SmemBase = NULL;
    }
    if (Ext->ApcsIpcBase != NULL) {
        MmUnmapIoSpace(Ext->ApcsIpcBase, Ext->ApcsIpcSize);
        Ext->ApcsIpcBase = NULL;
    }
}

// ============================================================================
// WDM PnP / Power / Dispatch Boilerplate
// ============================================================================

static NTSTATUS ForwardSyncCompletion(PDEVICE_OBJECT DevObj, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(DevObj);
    UNREFERENCED_PARAMETER(Irp);
    KeSetEvent((PKEVENT)Context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS ForwardIrpSynchronously(PDEVICE_OBJECT LowerDevice, PIRP Irp)
{
    KEVENT Event;
    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, ForwardSyncCompletion, &Event, TRUE, TRUE, TRUE);
    NTSTATUS Status = IoCallDriver(LowerDevice, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Irp->IoStatus.Status;
    }
    return Status;
}

static NTSTATUS SantoniBtDispatchPnp(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PSANTONI_BT_EXT    Ext = (PSANTONI_BT_EXT)DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION Sp  = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS           Status;

    switch (Sp->MinorFunction) {
        case IRP_MN_START_DEVICE:
            Status = ForwardIrpSynchronously(Ext->LowerDevice, Irp);
            if (NT_SUCCESS(Status)) {
                Status = SantoniBtStartHardware(Ext, Sp->Parameters.StartDevice.AllocatedResourcesTranslated);
            }
            Irp->IoStatus.Status = Status;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Status;

        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            SantoniBtStopHardware(Ext);
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(Ext->LowerDevice, Irp);

        case IRP_MN_REMOVE_DEVICE:
            SantoniBtStopHardware(Ext);
            IoSkipCurrentIrpStackLocation(Irp);
            Status = IoCallDriver(Ext->LowerDevice, Irp);
            IoDetachDevice(Ext->LowerDevice);
            IoDeleteDevice(DeviceObject);
            return Status;

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(Ext->LowerDevice, Irp);
    }
}

static NTSTATUS SantoniBtDispatchPower(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PSANTONI_BT_EXT Ext = (PSANTONI_BT_EXT)DeviceObject->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(Ext->LowerDevice, Irp);
}

static NTSTATUS SantoniBtDispatchPassThrough(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PSANTONI_BT_EXT Ext = (PSANTONI_BT_EXT)DeviceObject->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(Ext->LowerDevice, Irp);
}

static NTSTATUS SantoniBtAddDevice(PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT Pdo)
{
    PDEVICE_OBJECT Fdo = NULL;
    NTSTATUS Status = IoCreateDevice(
        DriverObject,
        sizeof(SANTONI_BT_EXT),
        NULL,
        FILE_DEVICE_BLUETOOTH,
        0,
        FALSE,
        &Fdo
    );
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    PSANTONI_BT_EXT Ext = (PSANTONI_BT_EXT)Fdo->DeviceExtension;
    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->Pdo = Pdo;
    KeInitializeSpinLock(&Ext->Lock);
    KeInitializeSpinLock(&Ext->SmdLock);
    InitializeListHead(&Ext->EventQ.PendingIrps);
    InitializeListHead(&Ext->AclQ.PendingIrps);
    KeInitializeTimer(&Ext->PollTimer);
    KeInitializeDpc(&Ext->PollDpc, SantoniBtPollDpc, Ext);

    Ext->LowerDevice = IoAttachDeviceToDeviceStack(Fdo, Pdo);
    if (Ext->LowerDevice == NULL) {
        IoDeleteDevice(Fdo);
        return STATUS_NO_SUCH_DEVICE;
    }

    Fdo->Flags |= (Ext->LowerDevice->Flags & (DO_POWER_PAGABLE | DO_POWER_INRUSH));
    Fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID SantoniBtUnload(PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);

    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) {
        DriverObject->MajorFunction[i] = SantoniBtDispatchPassThrough;
    }

    DriverObject->MajorFunction[IRP_MJ_PNP]                     = SantoniBtDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER]                   = SantoniBtDispatchPower;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL]          = HandleBthxIoctl;
    DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = HandleBthxIoctl;
    DriverObject->DriverExtension->AddDevice                    = SantoniBtAddDevice;
    DriverObject->DriverUnload                                  = SantoniBtUnload;

    return STATUS_SUCCESS;
}

//
// WcnssBootDxe.c
// Boots Qualcomm WCNSS (Pronto / WCN3620) coprocessor on Xiaomi Redmi 4X (santoni / MSM8940)
// via TrustZone PAS (PAS_ID = 6) using /image/wcnss.mdt + wcnss.bXX from eMMC modem partition.
//

#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/SimpleFileSystem.h>

#define WCNSS_PAS_ID                6U
#define WCNSS_FW_BASE               0x8E300000ULL
#define WCNSS_FW_SIZE               0x00700000ULL

// Qualcomm SCM PIL Service (0x02)
#define QCOM_SCM_SVC_PIL            0x02U
#define QCOM_SCM_PIL_PAS_INIT_IMAGE 0x01U
#define QCOM_SCM_PIL_PAS_MEM_SETUP  0x02U
#define QCOM_SCM_PIL_PAS_AUTH_RESET 0x05U
#define QCOM_SCM_PIL_PAS_SUPPORTED  0x07U

#define QCOM_SCM_INTERRUPTED        1LL
#define QCOM_SCM_V2_EBUSY           (-33LL)

// SMEM / RPM-SMD (same verified addresses as QcomSdhciDxe)
#define SMEM_BASE                   0x86300000ULL
#define SMEM_SIZE                   0x00100000ULL
#define RPM_MSG_RAM_BASE            0x00060000ULL
#define RPM_MSG_RAM_SIZE            0x00008000ULL
#define APCS_IPC_RPM_REG            0x0B011008ULL
#define APCS_IPC_RPM_BIT            BIT0
#define SMD_APPS_RPM_EDGE           15U
#define SMD_STATE_OPENING           1U
#define SMD_STATE_OPENED            2U

#define SMD_W_STATE                 0x00
#define SMD_W_FDSR                  0x04
#define SMD_W_FCTS                  0x08
#define SMD_W_FCD                   0x0C
#define SMD_W_FRI                   0x10
#define SMD_W_FHEAD                 0x14
#define SMD_W_FTAIL                 0x18
#define SMD_W_FSTATE                0x1C
#define SMD_W_TAIL                  0x24
#define SMD_W_HEAD                  0x28
#define SMD_W_HALF_SIZE             44U

// GCC Crypto Engine (CE1) clocks required by TrustZone PAS_INIT_IMAGE / PAS_AUTH_RESET
#define GCC_CRYPTO_CMD_RCGR         0x01816004ULL
#define GCC_CRYPTO_CFG_RCGR         0x01816008ULL
#define GCC_CRYPTO_CBCR             0x0181601CULL
#define GCC_CRYPTO_AXI_CBCR         0x01816020ULL
#define GCC_CRYPTO_AHB_CBCR         0x01816024ULL
#define GCC_APCS_CLK_BRANCH_VOTE    0x01845004ULL

// TLMM WCNSS 5-wire GPIOs 39..43 (0x01000000 + 0x1000 * gpio)
#define TLMM_GPIO_CFG(n)                  (0x01000000ULL + ((UINT64)(n) * 0x1000ULL))

// SPMI Observer (read actual PM8937 L5/L7/L9/L19/RF_CLK2 hardware EN_CTL state)
#define SPMI_CORE_BASE                    0x0200F000ULL
#define SPMI_CHNL_TABLE(i)                (SPMI_CORE_BASE + 0x800ULL + 4ULL * (UINT64)(i))
#define SPMI_OBSRVR_BASE                  0x02C00000ULL
#define SPMI_V2_CHNL_STRIDE               0x8000ULL
#define SPMI_REG_CMD                      0x00ULL
#define SPMI_REG_STATUS                   0x08ULL
#define SPMI_REG_RDATA0                   0x18ULL
#define SPMI_CMD_EXT_READL                0x01U

// WCNSS / Pronto PMU IRIS RF Transceiver Configuration (0x0A21B004)
#define WCNSS_PMU_CFG                     0x0A21B004ULL
#define WCNSS_PMU_CFG_IRIS_XO_MODE        0x6U   // 0 = 19.2 MHz (WCN3620)
#define WCNSS_PMU_CFG_IRIS_XO_CFG         BIT3
#define WCNSS_PMU_CFG_IRIS_XO_EN          BIT4
#define WCNSS_PMU_CFG_GC_BUS_MUX_SEL_TOP  BIT5
#define WCNSS_PMU_CFG_IRIS_XO_CFG_STS     BIT6
#define WCNSS_PMU_CFG_IRIS_RESET          BIT7
#define WCNSS_PMU_CFG_IRIS_RESET_STS      BIT8

#define PT_LOAD                     1U
#define MI_PBT_SEGMENT_TYPE_MASK    (7U << 24)
#define MI_PBT_HASH_SEGMENT         (2U << 24)

#pragma pack(1)
typedef struct {
  UINT32 Allocated;
  UINT32 Offset;
  UINT32 Size;
  UINT32 AuxBase;
} SMEM_GLOBAL_ENTRY;

typedef struct {
  UINT32            ProcComm[16];
  UINT32            Version[32];
  UINT32            Initialized;
  UINT32            FreeOffset;
  UINT32            Available;
  UINT32            Reserved;
  SMEM_GLOBAL_ENTRY Toc[512];
} SMEM_HEADER;

typedef struct {
  UINT32 Offset;
  UINT32 Size;
  UINT32 Flags;
  UINT16 Host0;
  UINT16 Host1;
  UINT32 Cacheline;
  UINT32 Reserved[7];
} SMEM_PTABLE_ENTRY;

typedef struct {
  UINT32            Magic; // "$TOC" = 0x434F5424
  UINT32            Version;
  UINT32            NumEntries;
  UINT32            Reserved[5];
  SMEM_PTABLE_ENTRY Entries[16];
} SMEM_PTABLE;

typedef struct {
  UINT32 Magic; // "$PRT" = 0x54525024
  UINT16 Host0;
  UINT16 Host1;
  UINT32 Size;
  UINT32 OffsetFreeUncached;
  UINT32 OffsetFreeCached;
  UINT32 Reserved[3];
} SMEM_PARTITION_HEADER;

typedef struct {
  UINT16 Canary; // 0xA5A5
  UINT16 Item;
  UINT32 Size;
  UINT16 PaddingData;
  UINT16 PaddingHdr;
  UINT32 Reserved;
} SMEM_PRIVATE_ENTRY;

typedef struct {
  CHAR8  Name[20];
  UINT32 Cid;
  UINT32 Flags;
  UINT32 RefCount;
} SMD_ALLOC_ENTRY;

typedef struct {
  UINT8  e_ident[16];
  UINT16 e_type;
  UINT16 e_machine;
  UINT32 e_version;
  UINT32 e_entry;
  UINT32 e_phoff;
  UINT32 e_shoff;
  UINT32 e_flags;
  UINT16 e_ehsize;
  UINT16 e_phentsize;
  UINT16 e_phnum;
  UINT16 e_shentsize;
  UINT16 e_shnum;
  UINT16 e_shstrndx;
} ELF32_EHDR;

typedef struct {
  UINT32 p_type;
  UINT32 p_offset;
  UINT32 p_vaddr;
  UINT32 p_paddr;
  UINT32 p_filesz;
  UINT32 p_memsz;
  UINT32 p_flags;
  UINT32 p_align;
} ELF32_PHDR;
#pragma pack()

STATIC BOOLEAN mWcnssBootAttempted = FALSE;
STATIC VOID   *mFsNotifyReg        = NULL;

// ============================================================================
// Qualcomm SCM (ARM SMCCC SMC64 / SMC32)
// ============================================================================

STATIC
INT64
QcomScmSmcCall (
  IN  BOOLEAN UseSmc64,
  IN  UINT32  Svc,
  IN  UINT32  Cmd,
  IN  UINT32  ArgInfo,
  IN  UINT64  Arg0,
  IN  UINT64  Arg1,
  IN  UINT64  Arg2,
  OUT UINT64 *OutRes0 OPTIONAL
  )
{
  UINT64 FnId = (UseSmc64 ? 0x42000000ULL : 0x02000000ULL) | ((UINT64)Svc << 8) | (UINT64)Cmd;
  UINT64 R0, R1, R2, R3, R4, R5, R6;

  for (UINTN BusyRetry = 0; BusyRetry < 20; BusyRetry++) {
    UINT64 A0 = FnId;
    R6 = 0;
    do {
      register UINT64 x0 __asm__("x0") = A0;
      register UINT64 x1 __asm__("x1") = ArgInfo;
      register UINT64 x2 __asm__("x2") = Arg0;
      register UINT64 x3 __asm__("x3") = Arg1;
      register UINT64 x4 __asm__("x4") = Arg2;
      register UINT64 x5 __asm__("x5") = 0;
      register UINT64 x6 __asm__("x6") = R6;
      __asm__ volatile (
        "smc #0\n"
        : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6)
        :
        : "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory"
      );
      R0 = x0;
      R1 = x1;
      R2 = x2;
      R3 = x3;
      R4 = x4;
      R5 = x5;
      R6 = x6;
      (VOID)R2; (VOID)R3; (VOID)R4; (VOID)R5;
      // On QCOM_SCM_INTERRUPTED, keep A0 = FnId and pass back session token in x6 (R6)
    } while ((INT64)R0 == QCOM_SCM_INTERRUPTED);

    if ((INT64)R0 != QCOM_SCM_V2_EBUSY) {
      if (OutRes0 != NULL) {
        *OutRes0 = R1;
      }
      return (INT64)R0;
    }
    MicroSecondDelay (30000);
  }

  if (OutRes0 != NULL) {
    *OutRes0 = 0;
  }
  return QCOM_SCM_V2_EBUSY;
}

// ============================================================================
// SMEM & RPM-SMD Helpers
// ============================================================================

STATIC
UINTN
SmemGetGlobalItem (
  IN  UINT32  ItemId,
  OUT UINT32 *OutSize OPTIONAL
  )
{
  if (ItemId >= 512) {
    return 0;
  }
  volatile SMEM_HEADER *Hdr = (volatile SMEM_HEADER *)(UINTN)SMEM_BASE;
  if (Hdr->Initialized != 1 || Hdr->Reserved != 0) {
    return 0;
  }
  UINT32 Allocated = Hdr->Toc[ItemId].Allocated;
  UINT32 Offset    = Hdr->Toc[ItemId].Offset;
  UINT32 Size      = Hdr->Toc[ItemId].Size;
  UINT32 AuxBase   = Hdr->Toc[ItemId].AuxBase & 0xFFFFFFFCU;
  if (Allocated == 0 || Size == 0) {
    return 0;
  }

  UINT64 Base, Limit;
  if (AuxBase == 0) {
    Base  = SMEM_BASE;
    Limit = SMEM_SIZE;
  } else if (AuxBase == (UINT32)RPM_MSG_RAM_BASE) {
    Base  = RPM_MSG_RAM_BASE;
    Limit = RPM_MSG_RAM_SIZE;
  } else {
    return 0;
  }
  if ((UINT64)Offset + (UINT64)Size > Limit) {
    return 0;
  }
  if (OutSize != NULL) {
    *OutSize = Size;
  }
  return (UINTN)(Base + Offset);
}

STATIC
VOID
RpmSmdEnableLdo (
  IN UINT32 ResourceId,
  IN UINT32 MicroVolts
  )
{
  STATIC CONST UINT32 AllocTblIds[2] = { 13, 266 };
  STATIC CONST UINT32 InfoBaseIds[2] = { 14, 138 };
  STATIC CONST UINT32 FifoBaseIds[2] = { 338, 202 };

  UINTN  InfoAddr = 0, FifoAddr = 0;
  UINT32 InfoSize = 0, FifoSize = 0;

  for (UINTN Tbl = 0; Tbl < 2 && InfoAddr == 0; Tbl++) {
    UINT32 TblSize = 0;
    UINTN  TblAddr = SmemGetGlobalItem (AllocTblIds[Tbl], &TblSize);
    if (TblAddr == 0 || TblSize < sizeof (SMD_ALLOC_ENTRY)) {
      continue;
    }
    UINT32 EntryCount = TblSize / sizeof (SMD_ALLOC_ENTRY);
    if (EntryCount > 64) EntryCount = 64;

    for (UINT32 i = 0; i < EntryCount; i++) {
      volatile SMD_ALLOC_ENTRY *Ent = (volatile SMD_ALLOC_ENTRY *)(TblAddr + i * sizeof (SMD_ALLOC_ENTRY));
      if (Ent->RefCount == 0 || (Ent->Flags & 0xFFU) != SMD_APPS_RPM_EDGE) {
        continue;
      }
      CHAR8 NameBuf[21];
      for (UINTN k = 0; k < 20; k++) NameBuf[k] = Ent->Name[k];
      NameBuf[20] = '\0';
      if (AsciiStrCmp (NameBuf, "rpm_requests") == 0) {
        UINT32 Cid = Ent->Cid;
        InfoAddr = SmemGetGlobalItem (InfoBaseIds[Tbl] + Cid, &InfoSize);
        FifoAddr = SmemGetGlobalItem (FifoBaseIds[Tbl] + Cid, &FifoSize);
        break;
      }
    }
  }

  if (InfoAddr == 0 || FifoAddr == 0 || InfoSize != (2 * SMD_W_HALF_SIZE) || FifoSize < 256) {
    return;
  }

  UINT32 FifoHalf = FifoSize / 2;
  UINTN  TxInfo   = InfoAddr;
  UINTN  RxInfo   = InfoAddr + SMD_W_HALF_SIZE;
  UINTN  TxFifo   = FifoAddr;

  if (MmioRead32 (TxInfo + SMD_W_STATE) != SMD_STATE_OPENED) {
    return;
  }

  UINT32 RxHead = MmioRead32 (RxInfo + SMD_W_HEAD);
  if (MmioRead32 (RxInfo + SMD_W_TAIL) != RxHead) {
    MmioWrite32 (RxInfo + SMD_W_TAIL, RxHead);
    MmioWrite32 (RxInfo + SMD_W_FTAIL, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);
  }

  UINT32 Packet[18];
  Packet[0]  = 52U;
  Packet[1]  = 0U;
  Packet[2]  = 0U;
  Packet[3]  = 0U;
  Packet[4]  = 0U;
  Packet[5]  = 0x00716572U; // "req\0"
  Packet[6]  = 44U;
  Packet[7]  = 0x57434E00U | (ResourceId & 0xFFU);
  Packet[8]  = 0U;          // ACTIVE_SET
  Packet[9]  = 0x616F646CU; // "ldoa"
  Packet[10] = ResourceId;
  Packet[11] = 24U;
  Packet[12] = 0x00007675U; // "uv\0\0"
  Packet[13] = 4U;
  Packet[14] = MicroVolts;
  Packet[15] = 0x6E657773U; // "swen"
  Packet[16] = 4U;
  Packet[17] = 1U;

  UINT32 Head  = MmioRead32 (TxInfo + SMD_W_HEAD);
  UINT32 Tail  = MmioRead32 (TxInfo + SMD_W_TAIL);
  UINT32 Avail = (Head == Tail) ? (FifoHalf - 4U) : ((Tail - Head - 4U) & (FifoHalf - 1U));
  if (Avail < sizeof (Packet)) {
    return;
  }

  for (UINTN i = 0; i < ARRAY_SIZE (Packet); i++) {
    UINT32 Off = (Head + (UINT32)(i * 4U)) & (FifoHalf - 1U);
    MmioWrite32 (TxFifo + Off, Packet[i]);
  }

  UINT32 NewHead = (Head + (UINT32)sizeof (Packet)) & (FifoHalf - 1U);
  MemoryFence ();
  MmioWrite32 (TxInfo + SMD_W_HEAD, NewHead);
  MmioWrite32 (TxInfo + SMD_W_FHEAD, 1);
  MemoryFence ();
  MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);

  for (UINTN i = 0; i < 5000; i++) {
    if (MmioRead32 (TxInfo + SMD_W_TAIL) == NewHead &&
        MmioRead32 (RxInfo + SMD_W_HEAD) != MmioRead32 (RxInfo + SMD_W_TAIL)) {
      break;
    }
    MicroSecondDelay (10);
  }

  RxHead = MmioRead32 (RxInfo + SMD_W_HEAD);
  if (MmioRead32 (RxInfo + SMD_W_TAIL) != RxHead) {
    MmioWrite32 (RxInfo + SMD_W_TAIL, RxHead);
    MmioWrite32 (RxInfo + SMD_W_FTAIL, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);
  }
  MicroSecondDelay (2000);
}

STATIC
VOID
RpmSmdEnableClkBuf (
  IN UINT32 ResourceId
  )
{
  UINTN  InfoAddr = 0, FifoAddr = 0;
  UINT32 InfoSize = 0, FifoSize = 0;

  STATIC CONST UINT32 AllocTblIds[2] = { 13, 266 };
  STATIC CONST UINT32 InfoBaseIds[2] = { 14, 267 };
  STATIC CONST UINT32 FifoBaseIds[2] = { 338, 268 };

  for (UINTN Tbl = 0; Tbl < 2 && InfoAddr == 0; Tbl++) {
    UINT32 TblSize = 0;
    UINTN  TblAddr = SmemGetGlobalItem (AllocTblIds[Tbl], &TblSize);
    if (TblAddr == 0 || TblSize < sizeof (SMD_ALLOC_ENTRY)) {
      continue;
    }
    UINT32 EntryCount = TblSize / sizeof (SMD_ALLOC_ENTRY);
    if (EntryCount > 64) EntryCount = 64;

    for (UINT32 i = 0; i < EntryCount; i++) {
      volatile SMD_ALLOC_ENTRY *Ent = (volatile SMD_ALLOC_ENTRY *)(TblAddr + i * sizeof (SMD_ALLOC_ENTRY));
      if (Ent->RefCount == 0 || (Ent->Flags & 0xFFU) != SMD_APPS_RPM_EDGE) {
        continue;
      }
      CHAR8 NameBuf[21];
      for (UINTN k = 0; k < 20; k++) NameBuf[k] = Ent->Name[k];
      NameBuf[20] = '\0';
      if (AsciiStrCmp (NameBuf, "rpm_requests") == 0) {
        UINT32 Cid = Ent->Cid;
        InfoAddr = SmemGetGlobalItem (InfoBaseIds[Tbl] + Cid, &InfoSize);
        FifoAddr = SmemGetGlobalItem (FifoBaseIds[Tbl] + Cid, &FifoSize);
        break;
      }
    }
  }

  if (InfoAddr == 0 || FifoAddr == 0 || InfoSize != (2 * SMD_W_HALF_SIZE) || FifoSize < 256) {
    return;
  }

  UINT32 FifoHalf = FifoSize / 2;
  UINTN  TxInfo   = InfoAddr;
  UINTN  RxInfo   = InfoAddr + SMD_W_HALF_SIZE;
  UINTN  TxFifo   = FifoAddr;

  if (MmioRead32 (TxInfo + SMD_W_STATE) != SMD_STATE_OPENED) {
    return;
  }

  UINT32 Packet[15];
  Packet[0]  = 40U;
  Packet[1]  = 0U;
  Packet[2]  = 0U;
  Packet[3]  = 0U;
  Packet[4]  = 0U;
  Packet[5]  = 0x00716572U; // "req\0"
  Packet[6]  = 32U;
  Packet[7]  = 0x434C4B00U | (ResourceId & 0xFFU);
  Packet[8]  = 0U;          // ACTIVE_SET
  Packet[9]  = 0x616B6C63U; // "clka" (QCOM_SMD_RPM_CLK_BUF_A)
  Packet[10] = ResourceId;  // 5 = RPM_SMD_RF_CLK2 (19.2 MHz XO for WCN3620 IRIS)
  Packet[11] = 12U;
  Packet[12] = 0x6E657773U; // "swen"
  Packet[13] = 4U;
  Packet[14] = 1U;

  UINT32 Head  = MmioRead32 (TxInfo + SMD_W_HEAD);
  UINT32 Tail  = MmioRead32 (TxInfo + SMD_W_TAIL);
  UINT32 Avail = (Head == Tail) ? (FifoHalf - 4U) : ((Tail - Head - 4U) & (FifoHalf - 1U));
  if (Avail < sizeof (Packet)) {
    return;
  }

  for (UINTN i = 0; i < ARRAY_SIZE (Packet); i++) {
    UINT32 Off = (Head + (UINT32)(i * 4U)) & (FifoHalf - 1U);
    MmioWrite32 (TxFifo + Off, Packet[i]);
  }

  UINT32 NewHead = (Head + (UINT32)sizeof (Packet)) & (FifoHalf - 1U);
  MemoryFence ();
  MmioWrite32 (TxInfo + SMD_W_HEAD, NewHead);
  MmioWrite32 (TxInfo + SMD_W_FHEAD, 1);
  MemoryFence ();
  MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);

  for (UINTN i = 0; i < 5000; i++) {
    if (MmioRead32 (TxInfo + SMD_W_TAIL) == NewHead &&
        MmioRead32 (RxInfo + SMD_W_HEAD) != MmioRead32 (RxInfo + SMD_W_TAIL)) {
      break;
    }
    MicroSecondDelay (10);
  }

  UINT32 RxHead = MmioRead32 (RxInfo + SMD_W_HEAD);
  if (MmioRead32 (RxInfo + SMD_W_TAIL) != RxHead) {
    MmioWrite32 (RxInfo + SMD_W_TAIL, RxHead);
    MmioWrite32 (RxInfo + SMD_W_FTAIL, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);
  }
  MicroSecondDelay (2000);
}

STATIC
UINTN
SmemGetPrivateItemFromPart (
  IN  UINTN   PartBase,
  IN  UINT32  PartSize,
  IN  UINT16  ItemId,
  OUT UINT32 *OutSize OPTIONAL
  )
{
  volatile SMEM_PARTITION_HEADER *Hdr = (volatile SMEM_PARTITION_HEADER *)PartBase;
  if (Hdr->Magic != 0x54525024U) { // "$PRT"
    return 0;
  }

  UINT32 FreeUncached = Hdr->OffsetFreeUncached;
  if (FreeUncached > PartSize) {
    FreeUncached = PartSize;
  }

  UINT32 Off = sizeof (SMEM_PARTITION_HEADER);
  while (Off + sizeof (SMEM_PRIVATE_ENTRY) <= FreeUncached) {
    volatile SMEM_PRIVATE_ENTRY *Ent = (volatile SMEM_PRIVATE_ENTRY *)(PartBase + Off);
    if (Ent->Canary != 0xA5A5U) {
      break;
    }
    UINT32 DataOff = Off + sizeof (SMEM_PRIVATE_ENTRY) + (UINT32)Ent->PaddingHdr;
    UINT32 NextOff = DataOff + Ent->Size;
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
  return 0;
}

STATIC
INT32
ScanSmdAllocTable (
  IN UINTN       TblAddr,
  IN UINT32      TblSize,
  IN CONST CHAR8 *TargetName
  )
{
  if (TblAddr == 0 || TblSize < sizeof (SMD_ALLOC_ENTRY)) {
    return -1;
  }
  UINT32 EntryCount = TblSize / sizeof (SMD_ALLOC_ENTRY);
  if (EntryCount > 64) EntryCount = 64;

  for (UINT32 i = 0; i < EntryCount; i++) {
    volatile SMD_ALLOC_ENTRY *Ent = (volatile SMD_ALLOC_ENTRY *)(TblAddr + i * sizeof (SMD_ALLOC_ENTRY));
    if (Ent->RefCount == 0) {
      continue;
    }
    CHAR8 NameBuf[21];
    for (UINTN k = 0; k < 20; k++) NameBuf[k] = Ent->Name[k];
    NameBuf[20] = '\0';
    if (AsciiStrCmp (NameBuf, TargetName) == 0) {
      return (INT32)Ent->Cid;
    }
  }
  return -1;
}

STATIC
INT32
FindSmdChannel (
  IN CONST CHAR8 *TargetName
  )
{
  STATIC CONST UINT32 AllocTblIds[2] = { 13, 266 };

  // 1. Search Global SMEM TOC
  for (UINTN Tbl = 0; Tbl < 2; Tbl++) {
    UINT32 TblSize = 0;
    UINTN  TblAddr = SmemGetGlobalItem (AllocTblIds[Tbl], &TblSize);
    INT32  Cid     = ScanSmdAllocTable (TblAddr, TblSize, TargetName);
    if (Cid >= 0) {
      return Cid;
    }
  }

  // 2. Search Private SMEM Partitions ($TOC at end of SMEM - 4 KB)
  volatile SMEM_PTABLE *Ptable = (volatile SMEM_PTABLE *)(UINTN)(SMEM_BASE + SMEM_SIZE - 0x1000ULL);
  if (Ptable->Magic == 0x434F5424U) { // "$TOC"
    UINT32 Num = Ptable->NumEntries;
    if (Num > 16) Num = 16;
    for (UINT32 p = 0; p < Num; p++) {
      UINT32 POff  = Ptable->Entries[p].Offset;
      UINT32 PSize = Ptable->Entries[p].Size;
      UINT16 H0    = Ptable->Entries[p].Host0;
      UINT16 H1    = Ptable->Entries[p].Host1;
      if (POff == 0 || PSize < sizeof (SMEM_PARTITION_HEADER) || (UINT64)POff + PSize > SMEM_SIZE) {
        continue;
      }
      if (H0 != 0 && H1 != 0) {
        continue;
      }
      for (UINTN Tbl = 0; Tbl < 2; Tbl++) {
        UINT32 TblSize = 0;
        UINTN  TblAddr = SmemGetPrivateItemFromPart ((UINTN)SMEM_BASE + POff, PSize, (UINT16)AllocTblIds[Tbl], &TblSize);
        INT32  Cid     = ScanSmdAllocTable (TblAddr, TblSize, TargetName);
        if (Cid >= 0) {
          return Cid;
        }
      }
    }
  }

  return -1;
}

// ============================================================================
// File Reading Helper
// ============================================================================

STATIC
EFI_STATUS
ReadFileToBuffer (
  IN  EFI_FILE_PROTOCOL *Root,
  IN  CHAR16            *Path,
  OUT VOID              *DestBuf OPTIONAL,
  IN  UINTN              DestMaxSize,
  OUT VOID             **AllocPagesBuf OPTIONAL,
  OUT UINTN             *OutFileSize
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL *File = NULL;
  EFI_FILE_INFO     *Info = NULL;
  UINTN              InfoSize = 0;
  UINTN              FileSize;

  Status = Root->Open (Root, &File, Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL) {
    File->Close (File);
    return EFI_DEVICE_ERROR;
  }

  Info = AllocateZeroPool (InfoSize);
  if (Info == NULL) {
    File->Close (File);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, Info);
  if (EFI_ERROR (Status)) {
    FreePool (Info);
    File->Close (File);
    return Status;
  }

  FileSize = (UINTN)Info->FileSize;
  FreePool (Info);

  VOID *Target = DestBuf;
  if (Target == NULL) {
    if (AllocPagesBuf == NULL) {
      File->Close (File);
      return EFI_INVALID_PARAMETER;
    }
    Target = AllocatePages (EFI_SIZE_TO_PAGES (FileSize));
    if (Target == NULL) {
      File->Close (File);
      return EFI_OUT_OF_RESOURCES;
    }
    *AllocPagesBuf = Target;
  } else if (FileSize > DestMaxSize) {
    File->Close (File);
    return EFI_BUFFER_TOO_SMALL;
  }

  UINTN ReadSize = FileSize;
  Status = File->Read (File, &ReadSize, Target);
  File->Close (File);

  if (EFI_ERROR (Status)) {
    return Status;
  }
  *OutFileSize = ReadSize;
  return EFI_SUCCESS;
}

// ============================================================================
// WCNSS PIL Boot Routine
// ============================================================================

STATIC
UINT8
SpmiReadRegByPpid (
  IN UINT16 TargetPpid,
  IN UINT8  RegOff
  )
{
  for (UINT32 Ch = 0; Ch < 256; Ch++) {
    UINT32 Ppid = (MmioRead32 ((UINTN)SPMI_CHNL_TABLE (Ch)) >> 8) & 0xFFFU;
    if (Ppid == TargetPpid) {
      UINTN Obs = (UINTN)(SPMI_OBSRVR_BASE + SPMI_V2_CHNL_STRIDE * (UINT64)Ch);
      MmioWrite32 (Obs + SPMI_REG_CMD, ((UINT32)SPMI_CMD_EXT_READL << 27) | ((UINT32)RegOff << 4));
      for (UINTN t = 0; t < 1000; t++) {
        if ((MmioRead32 (Obs + SPMI_REG_STATUS) & BIT0) != 0) {
          return (UINT8)(MmioRead32 (Obs + SPMI_REG_RDATA0) & 0xFFU);
        }
        MicroSecondDelay (5);
      }
      return 0xFE;
    }
  }
  return 0xFF;
}

STATIC
VOID
TryBootWcnssFromRoot (
  IN EFI_FILE_PROTOCOL *Root
  )
{
  EFI_STATUS Status;
  // Place MDT metadata in uncached reserved RAM (0x8E9E0000, 128 KB) to avoid TZ XPU cache faults
  VOID      *MdtBuf  = (VOID *)(UINTN)(WCNSS_FW_BASE + WCNSS_FW_SIZE - 0x20000ULL);
  UINTN      MdtSize = 0;

  Status = ReadFileToBuffer (Root, L"\\image\\wcnss.mdt", MdtBuf, 0x20000, NULL, &MdtSize);
  if (EFI_ERROR (Status) || MdtSize < sizeof (ELF32_EHDR)) {
    return;
  }

  mWcnssBootAttempted = TRUE;
  DEBUG ((EFI_D_ERROR, "WCNSS: 1.MDT sz=%u -> LDOs\n", (UINT32)MdtSize));

  // 1. Power up WCN3620 IRIS + Pronto PLL LDOs + 19.2 MHz RF_CLK2 via RPM-SMD and mux 5-wire GPIOs 39..43
  RpmSmdEnableLdo (5,  1800000); // iris-vdddig / pronto-vddpx
  RpmSmdEnableLdo (7,  1800000); // iris-vddxo / vdd_pronto_pll
  RpmSmdEnableLdo (9,  3300000); // iris-vddpa
  RpmSmdEnableLdo (19, 1300000); // iris-vddrfa
  RpmSmdEnableClkBuf (4);        // RPM_SMD_RF_CLK1 (just in case)
  RpmSmdEnableClkBuf (5);        // RPM_SMD_RF_CLK2 (19.2 MHz XO clock to WCN3620 RF transceiver!)
  DEBUG ((
    EFI_D_ERROR,
    "WCNSS: SPMI L5=%02x L7=%02x L9=%02x L19=%02x RF1=%02x RF2=%02x\n",
    SpmiReadRegByPpid (0x144, 0x46),
    SpmiReadRegByPpid (0x146, 0x46),
    SpmiReadRegByPpid (0x148, 0x46),
    SpmiReadRegByPpid (0x152, 0x46),
    SpmiReadRegByPpid (0x054, 0x46),
    SpmiReadRegByPpid (0x055, 0x46)
    ));
  for (UINT32 g = 39; g <= 43; g++) {
    MmioWrite32 ((UINTN)TLMM_GPIO_CFG (g), 0x00000087); // func=1, 6mA, pull-up
  }
  MicroSecondDelay (5000);

  // 1.5. Configure WCN3620 IRIS RF transceiver XO (19.2 MHz) and pulse IRIS reset (qcom_wcnss.c)
  {
    UINT32 Val = MmioRead32 ((UINTN)WCNSS_PMU_CFG);
    Val |= WCNSS_PMU_CFG_GC_BUS_MUX_SEL_TOP | WCNSS_PMU_CFG_IRIS_XO_EN;
    MmioWrite32 ((UINTN)WCNSS_PMU_CFG, Val);

    Val &= ~WCNSS_PMU_CFG_IRIS_XO_MODE; // 0 = 19.2 MHz for WCN3620
    Val |= WCNSS_PMU_CFG_IRIS_XO_CFG;
    MmioWrite32 ((UINTN)WCNSS_PMU_CFG, Val);
    for (UINTN i = 0; i < 1000; i++) {
      if ((MmioRead32 ((UINTN)WCNSS_PMU_CFG) & WCNSS_PMU_CFG_IRIS_XO_CFG_STS) == 0) {
        break;
      }
      MicroSecondDelay (100);
    }

    Val = MmioRead32 ((UINTN)WCNSS_PMU_CFG);
    Val &= ~(WCNSS_PMU_CFG_GC_BUS_MUX_SEL_TOP | WCNSS_PMU_CFG_IRIS_XO_CFG);
    MmioWrite32 ((UINTN)WCNSS_PMU_CFG, Val);

    Val |= WCNSS_PMU_CFG_IRIS_RESET;
    MmioWrite32 ((UINTN)WCNSS_PMU_CFG, Val);
    for (UINTN i = 0; i < 1000; i++) {
      if ((MmioRead32 ((UINTN)WCNSS_PMU_CFG) & WCNSS_PMU_CFG_IRIS_RESET_STS) == 0) {
        break;
      }
      MicroSecondDelay (100);
    }

    Val = MmioRead32 ((UINTN)WCNSS_PMU_CFG);
    Val &= ~WCNSS_PMU_CFG_IRIS_RESET;
    MmioWrite32 ((UINTN)WCNSS_PMU_CFG, Val);
    DEBUG ((EFI_D_ERROR, "WCNSS: 1.5 IRIS pmu=0x%x\n", MmioRead32 ((UINTN)WCNSS_PMU_CFG)));
  }

  // 2. Detect SMC64 vs SMC32 via PAS_IS_SUPPORTED (pas_id = 6)
  DEBUG ((EFI_D_ERROR, "WCNSS: 2.PAS_SUP\n"));
  BOOLEAN UseSmc64 = TRUE;
  UINT64  SupRes   = 0;
  INT64   SupRet   = QcomScmSmcCall (TRUE, QCOM_SCM_SVC_PIL, QCOM_SCM_PIL_PAS_SUPPORTED, 0x01, WCNSS_PAS_ID, 0, 0, &SupRes);
  if (SupRet != 0) {
    UseSmc64 = FALSE;
    SupRet = QcomScmSmcCall (FALSE, QCOM_SCM_SVC_PIL, QCOM_SCM_PIL_PAS_SUPPORTED, 0x01, WCNSS_PAS_ID, 0, 0, &SupRes);
  }
  // 2.5. Enable GCC Crypto Engine (CE1) clocks required by TrustZone PAS_INIT_IMAGE / AUTH
  MmioOr32 (GCC_APCS_CLK_BRANCH_VOTE, BIT0 | BIT1 | BIT2 | BIT8); // crypto_ahb, crypto_axi, crypto, prng_ahb
  if ((MmioRead32 (GCC_CRYPTO_CMD_RCGR) & BIT31) != 0) {
    MmioOr32 (GCC_CRYPTO_CMD_RCGR, BIT0);
    for (UINTN i = 0; i < 1000; i++) {
      if ((MmioRead32 (GCC_CRYPTO_CMD_RCGR) & BIT0) == 0) {
        break;
      }
      MicroSecondDelay (10);
    }
  }
  for (UINTN i = 0; i < 1000; i++) {
    if (((MmioRead32 (GCC_CRYPTO_CBCR) | MmioRead32 (GCC_CRYPTO_AXI_CBCR) | MmioRead32 (GCC_CRYPTO_AHB_CBCR)) & BIT31) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }
  DEBUG ((
    EFI_D_ERROR,
    "WCNSS: 3.PAS_INIT s64=%d sup=%ld/%lu ce=%x/%x/%x\n",
    UseSmc64, SupRet, SupRes,
    MmioRead32 (GCC_CRYPTO_CBCR),
    MmioRead32 (GCC_CRYPTO_AXI_CBCR),
    MmioRead32 (GCC_CRYPTO_AHB_CBCR)
    ));

  // 3. PAS_INIT_IMAGE (arginfo = 2 args: arg0=VAL, arg1=RW -> 0x82)
  MemoryFence ();
  UINT64 InitRes = 0;
  INT64  InitRet = QcomScmSmcCall (
                     UseSmc64,
                     QCOM_SCM_SVC_PIL,
                     QCOM_SCM_PIL_PAS_INIT_IMAGE,
                     0x82,
                     WCNSS_PAS_ID,
                     (UINT64)(UINTN)MdtBuf,
                     0,
                     &InitRes
                     );

  // 4. Parse ELF32 program headers to compute MinAddr, MemSize and load segments
  ELF32_EHDR *Ehdr    = (ELF32_EHDR *)MdtBuf;
  ELF32_PHDR *Phdrs   = (ELF32_PHDR *)((UINT8 *)MdtBuf + Ehdr->e_phoff);
  UINT32      MinAddr = 0xFFFFFFFFU;
  UINT32      MaxAddr = 0;

  if (Ehdr->e_phoff + (UINTN)Ehdr->e_phnum * sizeof (ELF32_PHDR) <= MdtSize) {
    for (UINT16 i = 0; i < Ehdr->e_phnum; i++) {
      if (Phdrs[i].p_type != PT_LOAD ||
          (Phdrs[i].p_flags & MI_PBT_SEGMENT_TYPE_MASK) == MI_PBT_HASH_SEGMENT ||
          Phdrs[i].p_memsz == 0) {
        continue;
      }
      if (Phdrs[i].p_paddr < MinAddr) {
        MinAddr = Phdrs[i].p_paddr;
      }
      if (Phdrs[i].p_paddr + Phdrs[i].p_memsz > MaxAddr) {
        MaxAddr = Phdrs[i].p_paddr + Phdrs[i].p_memsz;
      }
    }
  }

  MinAddr &= ~0xFFFU;
  MaxAddr  = (MaxAddr + 0xFFFU) & ~0xFFFU;
  UINT64 MemSize = (MaxAddr > MinAddr) ? (UINT64)(MaxAddr - MinAddr) : (WCNSS_FW_SIZE - 0x20000ULL);
  if (MemSize > (WCNSS_FW_SIZE - 0x20000ULL)) {
    MemSize = WCNSS_FW_SIZE - 0x20000ULL;
  }

  DEBUG ((EFI_D_ERROR, "WCNSS: 4.PAS_MEM init=%ld/%lu sz=0x%lx\n", InitRet, InitRes, MemSize));

  // 5. PAS_MEM_SETUP (arginfo = 3 VAL args -> 0x03)
  UINT64 MemRes = 0;
  INT64  MemRet = -1;
  if (InitRet == 0 && InitRes == 0) {
    MemRet = QcomScmSmcCall (
               UseSmc64,
               QCOM_SCM_SVC_PIL,
               QCOM_SCM_PIL_PAS_MEM_SETUP,
               0x03,
               WCNSS_PAS_ID,
               WCNSS_FW_BASE,
               MemSize,
               &MemRes
               );
  }

  DEBUG ((EFI_D_ERROR, "WCNSS: 5.LOAD mem=%ld/%lu\n", MemRet, MemRes));

  // 6. Copy loadable segments into 0x8E300000
  UINTN LoadedSegs = 0;
  if (InitRet == 0 && InitRes == 0 && MemRet == 0 && MemRes == 0) {
    SetMem ((VOID *)(UINTN)WCNSS_FW_BASE, (UINTN)MemSize, 0);

    for (UINT16 i = 0; i < Ehdr->e_phnum; i++) {
      if (Phdrs[i].p_type != PT_LOAD ||
          (Phdrs[i].p_flags & MI_PBT_SEGMENT_TYPE_MASK) == MI_PBT_HASH_SEGMENT ||
          Phdrs[i].p_memsz == 0) {
        continue;
      }
      UINT64 Off = (UINT64)(Phdrs[i].p_paddr - MinAddr);
      if (Off + Phdrs[i].p_memsz > MemSize) {
        continue;
      }
      if (Phdrs[i].p_filesz > 0) {
        CHAR16 SegPath[32];
        UINTN  ReadSz = 0;
        UnicodeSPrint (SegPath, sizeof (SegPath), L"\\image\\wcnss.b%02u", (UINT32)i);
        Status = ReadFileToBuffer (
                   Root,
                   SegPath,
                   (VOID *)(UINTN)(WCNSS_FW_BASE + Off),
                   (UINTN)Phdrs[i].p_memsz,
                   NULL,
                   &ReadSz
                   );
        if (!EFI_ERROR (Status)) {
          LoadedSegs++;
        }
      }
    }

    MemoryFence ();
  }

  DEBUG ((EFI_D_ERROR, "WCNSS: 6.AUTH segs=%u\n", (UINT32)LoadedSegs));

  // 7. PAS_AUTH_AND_RESET (arginfo = 1 VAL arg -> 0x01)
  UINT64 AuthRes = 0;
  INT64  AuthRet = -1;
  if (InitRet == 0 && InitRes == 0 && MemRet == 0 && MemRes == 0 && LoadedSegs > 0) {
    AuthRet = QcomScmSmcCall (
                UseSmc64,
                QCOM_SCM_SVC_PIL,
                QCOM_SCM_PIL_PAS_AUTH_RESET,
                0x01,
                WCNSS_PAS_ID,
                0,
                0,
                &AuthRes
                );
  }

  // 8. Poll SMEM for WCNSS SMD Bluetooth channels (up to 2.5 s)
  INT32 BtCmdCh = -1;
  INT32 BtAclCh = -1;
  INT32 CtrlCh  = -1;
  if (AuthRet == 0 && AuthRes == 0) {
    for (UINTN t = 0; t < 250; t++) {
      BtCmdCh = FindSmdChannel ("APPS_RIVA_BT_CMD");
      BtAclCh = FindSmdChannel ("APPS_RIVA_BT_ACL");
      CtrlCh  = FindSmdChannel ("WCNSS_CTRL");
      if (BtCmdCh >= 0 && BtAclCh >= 0) {
        break;
      }
      MicroSecondDelay (10000);
    }
  }

  // Dump WCNSS SMEM partition state (host 6 or 4) for diagnostics
  UINT32 WcnPartU = 0, WcnPartC = 0, WcnHost = 0;
  volatile SMEM_PTABLE *Pt = (volatile SMEM_PTABLE *)(UINTN)(SMEM_BASE + SMEM_SIZE - 0x1000ULL);
  if (Pt->Magic == 0x434F5424U) {
    UINT32 Num = (Pt->NumEntries > 16) ? 16 : Pt->NumEntries;
    for (UINT32 p = 0; p < Num; p++) {
      UINT16 H0 = Pt->Entries[p].Host0, H1 = Pt->Entries[p].Host1;
      if ((H0 == 0 && (H1 == 6 || H1 == 4)) || (H1 == 0 && (H0 == 6 || H0 == 4))) {
        volatile SMEM_PARTITION_HEADER *Ph = (volatile SMEM_PARTITION_HEADER *)((UINTN)SMEM_BASE + Pt->Entries[p].Offset);
        if (Ph->Magic == 0x54525024U) {
          WcnHost  = (H0 == 0) ? H1 : H0;
          WcnPartU = Ph->OffsetFreeUncached;
          WcnPartC = Ph->OffsetFreeCached;
          break;
        }
      }
    }
  }

  DEBUG ((
    EFI_D_ERROR,
    "WCNSS: 7.DONE auth=%ld/%lu BT=%d/%d C=%d p%u=%x/%x\n",
    AuthRet, AuthRes, BtCmdCh, BtAclCh, CtrlCh, WcnHost, WcnPartU, WcnPartC
    ));
  MicroSecondDelay (3000000);
}

STATIC
VOID
EFIAPI
OnSimpleFileSystemInstalled (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE *Handles = NULL;
  UINTN       Count   = 0;

  if (mWcnssBootAttempted) {
    return;
  }

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid,
                  NULL,
                  &Count,
                  &Handles
                  );
  if (EFI_ERROR (Status) || Handles == NULL) {
    return;
  }

  for (UINTN i = 0; i < Count && !mWcnssBootAttempted; i++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs   = NULL;
    EFI_FILE_PROTOCOL               *Root = NULL;
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) &&
        Fs != NULL &&
        !EFI_ERROR (Fs->OpenVolume (Fs, &Root)) &&
        Root != NULL) {
      TryBootWcnssFromRoot (Root);
      Root->Close (Root);
    }
  }

  FreePool (Handles);
}

EFI_STATUS
EFIAPI
WcnssBootDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EfiCreateProtocolNotifyEvent (
    &gEfiSimpleFileSystemProtocolGuid,
    TPL_CALLBACK,
    OnSimpleFileSystemInstalled,
    NULL,
    &mFsNotifyReg
    );
  return EFI_SUCCESS;
}

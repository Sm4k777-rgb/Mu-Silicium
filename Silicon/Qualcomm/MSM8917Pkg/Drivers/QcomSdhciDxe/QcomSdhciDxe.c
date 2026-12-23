#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/MemoryMapHelperLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Protocol/DevicePath.h>
#include <Protocol/SdMmcPassThru.h>

//
// MSM8917 SPMI v2 & PM8937 L8 (eMMC VCC 2.9V, SID=1 Periph=0x47 => PPID=0x147)
//
#define SPMI_CORE_BASE              0x0200F000
#define SPMI_CHNL_TABLE(i)          (SPMI_CORE_BASE + 0x800 + 4 * (i))
#define SPMI_CHNLS_BASE             0x02400000
#define SPMI_OBSRVR_BASE            0x02C00000
#define SPMI_V2_CHNL_STRIDE         0x8000
#define SPMI_REG_CMD                0x00
#define SPMI_REG_STATUS             0x08
#define SPMI_REG_WDATA0             0x10
#define SPMI_REG_RDATA0             0x18
#define SPMI_CMD_EXT_WRITEL         0x00
#define SPMI_CMD_EXT_READL          0x01
#define PM8937_L5_PPID              0x144
#define PM8937_L8_PPID              0x147
#define PM8937_L10_PPID             0x149
#define PM8937_L11_PPID             0x14A
#define PM8937_L12_PPID             0x14B
#define TLMM_SDC1_HDRV_PULL_CTL     0x0110A000
#define TLMM_SDC2_HDRV_PULL_CTL     0x01109000
#define TLMM_GPIO67_CFG             0x01043000

//
// MSM8917/MSM8940 GCC SDCC1 & SDCC2 Clock Registers (GCC_BASE = 0x01800000)
//
#define GCC_BASE                    0x01800000
#define GCC_SDCC1_OFFSET            0x42000
#define GCC_SDCC2_OFFSET            0x43000
#define GCC_SDCC_APPS_CMD_RCGR(Off) (GCC_BASE + (Off) + 0x04)
#define GCC_SDCC_APPS_CFG_RCGR(Off) (GCC_BASE + (Off) + 0x08)
#define GCC_SDCC_APPS_M(Off)        (GCC_BASE + (Off) + 0x0C)
#define GCC_SDCC_APPS_N(Off)        (GCC_BASE + (Off) + 0x10)
#define GCC_SDCC_APPS_D(Off)        (GCC_BASE + (Off) + 0x14)
#define GCC_SDCC_APPS_CBCR(Off)     (GCC_BASE + (Off) + 0x18)
#define GCC_SDCC_AHB_CBCR(Off)      (GCC_BASE + (Off) + 0x1C)

//
// Qualcomm SDCC Core Vendor Registers (core_mem = 0x07824000)
//
#define MCI_POWER                   0x000
#define MCI_POWER_SW_RST            BIT7
#define MCI_HC_MODE                 0x078
#define MCI_HC_MODE_EN              BIT0
#define MCI_HC_FF_CLK_SW_RST_DIS    BIT13
#define CORE_PWRCTL_STATUS          0x0DC
#define CORE_PWRCTL_MASK            0x0E0
#define CORE_PWRCTL_CLEAR           0x0E4
#define CORE_PWRCTL_CTL             0x0E8
#define CORE_PWRCTL_BUS_OFF         BIT0
#define CORE_PWRCTL_BUS_ON          BIT1
#define CORE_PWRCTL_IO_LOW          BIT2
#define CORE_PWRCTL_IO_HIGH         BIT3
#define CORE_PWRCTL_BUS_SUCCESS     BIT0
#define CORE_PWRCTL_IO_SUCCESS      BIT2
#define SDHCI_REG_VENDOR_SPEC       0x10C
#define CORE_VENDOR_SPEC_POR_VAL    0x00000A9C
#define SDHCI_VENDOR_IO_PAD_SW_EN   BIT15
#define SDHCI_VENDOR_IO_PAD_SW_1P8V BIT16
#define SDHCI_HC2_1P8V_SIG_EN       BIT3
#define SDHCI_SW_RST_ALL            BIT0

//
// Standard SDHCI Registers (hc_mem = core_mem + 0x900)
//
#define SDHCI_REG_BLOCK_SIZE        0x04
#define SDHCI_REG_BLOCK_COUNT       0x06
#define SDHCI_REG_ARGUMENT          0x08
#define SDHCI_REG_TRANSFER_MODE     0x0C
#define SDHCI_REG_COMMAND           0x0E
#define SDHCI_REG_RESPONSE0         0x10
#define SDHCI_REG_RESPONSE1         0x14
#define SDHCI_REG_RESPONSE2         0x18
#define SDHCI_REG_RESPONSE3         0x1C
#define SDHCI_REG_BUFFER_DATA_PORT  0x20
#define SDHCI_REG_PRESENT_STATE     0x24
#define SDHCI_REG_HOST_CONTROL      0x28
#define SDHCI_REG_POWER_CONTROL     0x29
#define SDHCI_REG_CLOCK_CONTROL     0x2C
#define SDHCI_REG_TIMEOUT_CONTROL   0x2E
#define SDHCI_REG_SOFTWARE_RESET    0x2F
#define SDHCI_REG_INT_STATUS        0x30
#define SDHCI_REG_ERR_INT_STATUS    0x32
#define SDHCI_REG_INT_STATUS_EN     0x34
#define SDHCI_REG_ERR_INT_STATUS_EN 0x36
#define SDHCI_REG_INT_SIGNAL_EN     0x38
#define SDHCI_REG_HOST_CONTROL2     0x3E

//
// Present State Bits
//
#define SDHCI_CMD_INHIBIT           BIT0
#define SDHCI_DAT_INHIBIT           BIT1

//
// Transfer Mode Bits
//
#define SDHCI_TM_BLK_CNT_EN         BIT1
#define SDHCI_TM_DATA_DIR_READ      BIT4
#define SDHCI_TM_MULTI_BLK_SEL      BIT5

//
// Command Bits
//
#define SDHCI_CMD_RESP_NONE         0x00
#define SDHCI_CMD_RESP_136          0x01
#define SDHCI_CMD_RESP_48           0x02
#define SDHCI_CMD_RESP_48_BUSY      0x03
#define SDHCI_CMD_CRC_CHK_EN        BIT3
#define SDHCI_CMD_INDEX_CHK_EN      BIT4
#define SDHCI_CMD_DATA_PRESENT      BIT5

//
// Host Control Bits
//
#define SDHCI_HC_4BIT_WIDTH         BIT1
#define SDHCI_HC_HS_EN              BIT2
#define SDHCI_HC_8BIT_WIDTH         BIT5

//
// Clock Control Bits
//
#define SDHCI_CC_INT_CLK_EN         BIT0
#define SDHCI_CC_INT_CLK_STABLE     BIT1
#define SDHCI_CC_SD_CLK_EN          BIT2

//
// Software Reset Bits
//
#define SDHCI_SW_RST_CMD            BIT1
#define SDHCI_SW_RST_DAT            BIT2

//
// Interrupt Status Bits
//
#define SDHCI_INT_CMD_COMPLETE      BIT0
#define SDHCI_INT_XFER_COMPLETE     BIT1
#define SDHCI_INT_BUF_WR_READY      BIT4
#define SDHCI_INT_BUF_RD_READY      BIT5
#define SDHCI_INT_ERROR             BIT15

#define QCOM_SDHCI_SIGNATURE        SIGNATURE_32 ('Q', 'S', 'D', 'H')

typedef struct {
  UINT32                        Signature;
  EFI_HANDLE                    ControllerHandle;
  EFI_SD_MMC_PASS_THRU_PROTOCOL PassThru;
  UINTN                         CoreBase;
  UINTN                         HcBase;
  UINT16                        LastErrSts;
  BOOLEAN                       IsSd;
  BOOLEAN                       LastWasAppCmd;
} QCOM_SDHCI_PRIVATE;

#define QCOM_SDHCI_FROM_THIS(a) CR (a, QCOM_SDHCI_PRIVATE, PassThru, QCOM_SDHCI_SIGNATURE)

typedef struct {
  VENDOR_DEVICE_PATH Mmc;
  EFI_DEVICE_PATH    End;
} QCOM_SDHCI_DEVICE_PATH;

STATIC QCOM_SDHCI_DEVICE_PATH mQcomSdhciDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      {
        (UINT8)(sizeof (VENDOR_DEVICE_PATH)),
        (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
      }
    },
    { 0x8924A110, 0x7824, 0x4900, { 0x89, 0x17, 0x52, 0x49, 0x56, 0x41, 0x00, 0x01 } }
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    {
      sizeof (EFI_DEVICE_PATH_PROTOCOL),
      0
    }
  }
};

STATIC QCOM_SDHCI_DEVICE_PATH mQcomSdhci2DevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      {
        (UINT8)(sizeof (VENDOR_DEVICE_PATH)),
        (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
      }
    },
    { 0x8924A110, 0x7864, 0x4900, { 0x89, 0x17, 0x53, 0x41, 0x4E, 0x54, 0x00, 0x02 } }
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    {
      sizeof (EFI_DEVICE_PATH_PROTOCOL),
      0
    }
  }
};

STATIC EMMC_DEVICE_PATH mEmmcDevicePathTemplate = {
  {
    MESSAGING_DEVICE_PATH,
    MSG_EMMC_DP,
    {
      (UINT8)(sizeof (EMMC_DEVICE_PATH)),
      (UINT8)((sizeof (EMMC_DEVICE_PATH)) >> 8)
    }
  },
  0
};

STATIC SD_DEVICE_PATH mSdDevicePathTemplate = {
  {
    MESSAGING_DEVICE_PATH,
    MSG_SD_DP,
    {
      (UINT8)(sizeof (SD_DEVICE_PATH)),
      (UINT8)((sizeof (SD_DEVICE_PATH)) >> 8)
    }
  },
  0
};

STATIC
VOID
SdhciResetCmdDat (
  IN UINTN HcBase
  )
{
  MmioWrite8 (HcBase + SDHCI_REG_SOFTWARE_RESET, SDHCI_SW_RST_CMD | SDHCI_SW_RST_DAT);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead8 (HcBase + SDHCI_REG_SOFTWARE_RESET) & (SDHCI_SW_RST_CMD | SDHCI_SW_RST_DAT)) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
EFI_STATUS
SdhciWaitInhibit (
  IN UINTN   HcBase,
  IN BOOLEAN NeedDat
  )
{
  UINT32 Mask = SDHCI_CMD_INHIBIT | (NeedDat ? SDHCI_DAT_INHIBIT : 0);
  for (UINTN i = 0; i < 500000; i++) {
    if ((MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE) & Mask) == 0) {
      return EFI_SUCCESS;
    }
    MicroSecondDelay (1);
  }
  return EFI_TIMEOUT;
}

STATIC
EFI_STATUS
SdhciTransferPio (
  IN     UINTN   HcBase,
  IN     BOOLEAN IsRead,
  IN OUT VOID    *Buffer,
  IN     UINT16  BlockSize,
  IN     UINT16  BlockCount
  )
{
  UINT32 *Buf32    = (UINT32 *)Buffer;
  UINT32  Words    = BlockSize / 4;
  UINT16  ReadyBit = IsRead ? SDHCI_INT_BUF_RD_READY : SDHCI_INT_BUF_WR_READY;

  for (UINT16 Blk = 0; Blk < BlockCount; Blk++) {
    BOOLEAN Ready = FALSE;
    for (UINTN Retry = 0; Retry < 1000000; Retry++) {
      UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
      if (IntSts & SDHCI_INT_ERROR) {
        MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
        MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);
        SdhciResetCmdDat (HcBase);
        return EFI_DEVICE_ERROR;
      }
      if (IntSts & ReadyBit) {
        MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, ReadyBit);
        Ready = TRUE;
        break;
      }
      MicroSecondDelay (1);
    }

    if (!Ready) {
      SdhciResetCmdDat (HcBase);
      return EFI_TIMEOUT;
    }

    for (UINT32 w = 0; w < Words; w++) {
      if (IsRead) {
        *Buf32++ = MmioRead32 (HcBase + SDHCI_REG_BUFFER_DATA_PORT);
      } else {
        MmioWrite32 (HcBase + SDHCI_REG_BUFFER_DATA_PORT, *Buf32++);
      }
    }
  }

  for (UINTN Retry = 0; Retry < 1000000; Retry++) {
    UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
    if (IntSts & SDHCI_INT_ERROR) {
      MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);
      SdhciResetCmdDat (HcBase);
      return EFI_DEVICE_ERROR;
    }
    if (IntSts & SDHCI_INT_XFER_COMPLETE) {
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, SDHCI_INT_XFER_COMPLETE);
      return EFI_SUCCESS;
    }
    MicroSecondDelay (1);
  }

  SdhciResetCmdDat (HcBase);
  return EFI_TIMEOUT;
}

STATIC
VOID
SdhciMsmSetAppsClockXo (
  IN UINTN  GccOffset,
  IN UINT32 CfgRcgr
  );

STATIC
VOID
SdhciMsmSetAppsClock400k (
  IN UINTN GccOffset
  );

EFI_STATUS
EFIAPI
QcomSdhciPassThru (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL       *This,
  IN     UINT8                                Slot,
  IN OUT EFI_SD_MMC_PASS_THRU_COMMAND_PACKET *Packet,
  IN     EFI_EVENT                            Event OPTIONAL
  )
{
  QCOM_SDHCI_PRIVATE *Private;
  UINTN               HcBase;
  UINT16              CmdIndex;
  UINT32              CmdArg;
  UINT16              CmdReg;
  UINT16              XferMode;
  UINT32              TransferLen;
  BOOLEAN             IsRead;
  BOOLEAN             HasData;
  UINT16              BlockSize;
  UINT16              BlockCount;
  EFI_STATUS          Status;

  if (This == NULL || Packet == NULL || Slot != 0) {
    return EFI_INVALID_PARAMETER;
  }

  if (Packet->SdMmcCmdBlk == NULL || Packet->SdMmcStatusBlk == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if ((Packet->OutDataBuffer == NULL && Packet->OutTransferLength != 0) ||
      (Packet->InDataBuffer  == NULL && Packet->InTransferLength  != 0)) {
    return EFI_INVALID_PARAMETER;
  }

  Private     = QCOM_SDHCI_FROM_THIS (This);
  HcBase      = Private->HcBase;
  CmdIndex    = Packet->SdMmcCmdBlk->CommandIndex;
  CmdArg      = Packet->SdMmcCmdBlk->CommandArgument;
  IsRead      = (Packet->InTransferLength > 0);
  TransferLen = IsRead ? Packet->InTransferLength : Packet->OutTransferLength;
  HasData     = (TransferLen > 0);

  // Reset host bus width on CMD0 (keep GCC/LK clock intact on sdhci-msm)
  if (CmdIndex == 0) {
    UINT8 Hc = MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL);
    Hc &= ~(SDHCI_HC_4BIT_WIDTH | SDHCI_HC_8BIT_WIDTH | SDHCI_HC_HS_EN);
    MmioWrite8 (HcBase + SDHCI_REG_HOST_CONTROL, Hc);
    if (Private->IsSd) {
      SdhciMsmSetAppsClock400k (GCC_SDCC2_OFFSET);
    }
  }

  Status = SdhciWaitInhibit (HcBase, HasData || (Packet->SdMmcCmdBlk->ResponseType == SdMmcResponseTypeR1b));
  if (EFI_ERROR (Status)) {
    Packet->TransactionStatus = Status;
    return Status;
  }

  // Clear pending interrupts
  UINT32 PrsBefore = MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE);
  MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
  MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);

  XferMode = 0;
  if (HasData) {
    if (TransferLen <= 512) {
      BlockSize  = (UINT16)TransferLen;
      BlockCount = 1;
    } else {
      BlockSize  = 512;
      BlockCount = (UINT16)(TransferLen / 512);
    }

    MmioWrite16 (HcBase + SDHCI_REG_BLOCK_SIZE, BlockSize);
    MmioWrite16 (HcBase + SDHCI_REG_BLOCK_COUNT, BlockCount);

    if (IsRead) {
      XferMode |= SDHCI_TM_DATA_DIR_READ;
    }
    if (BlockCount > 1) {
      XferMode |= SDHCI_TM_BLK_CNT_EN | SDHCI_TM_MULTI_BLK_SEL;
    }
  } else {
    BlockSize  = 0;
    BlockCount = 0;
  }

  MmioWrite16 (HcBase + SDHCI_REG_TRANSFER_MODE, XferMode);
  MmioWrite32 (HcBase + SDHCI_REG_ARGUMENT, CmdArg);

  CmdReg = (CmdIndex << 8);
  if (HasData) {
    CmdReg |= SDHCI_CMD_DATA_PRESENT;
  }

  if (Packet->SdMmcCmdBlk->CommandType == SdMmcCommandTypeBc) {
    CmdReg |= SDHCI_CMD_RESP_NONE;
  } else {
    switch (Packet->SdMmcCmdBlk->ResponseType) {
      case SdMmcResponseTypeR2:
        CmdReg |= SDHCI_CMD_RESP_136 | SDHCI_CMD_CRC_CHK_EN;
        break;
      case SdMmcResponseTypeR3:
      case SdMmcResponseTypeR4:
        CmdReg |= SDHCI_CMD_RESP_48;
        break;
      case SdMmcResponseTypeR1b:
      case SdMmcResponseTypeR5b:
        CmdReg |= SDHCI_CMD_RESP_48_BUSY | SDHCI_CMD_CRC_CHK_EN | SDHCI_CMD_INDEX_CHK_EN;
        break;
      default:
        CmdReg |= SDHCI_CMD_RESP_48 | SDHCI_CMD_CRC_CHK_EN | SDHCI_CMD_INDEX_CHK_EN;
        break;
    }
  }

  MmioWrite16 (HcBase + SDHCI_REG_COMMAND, CmdReg);

  // Wait for Command Complete (50 ms max)
  BOOLEAN CmdDone = FALSE;
  for (UINTN Retry = 0; Retry < 50000; Retry++) {
    UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
    if (IntSts & SDHCI_INT_ERROR) {
      Private->LastErrSts = MmioRead16 (HcBase + SDHCI_REG_ERR_INT_STATUS);
      DEBUG ((
        EFI_D_ERROR,
        "QcomSdhci: SD=%d CMD%d Arg=0x%x Err=0x%04x PrsB=0x%08x PrsA=0x%08x\n",
        Private->IsSd,
        CmdIndex,
        CmdArg,
        Private->LastErrSts,
        PrsBefore,
        MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE)
        ));
      if (Private->IsSd && (CmdIndex == 17 || CmdIndex == 18)) {
        DEBUG ((
          EFI_D_ERROR,
          "QcomSdhci: SD2 Clk=0x%04x Pwr=0x%02x Hc=0x%02x Cbcr=0x%x\n",
          MmioRead16 (HcBase + SDHCI_REG_CLOCK_CONTROL),
          MmioRead8 (HcBase + SDHCI_REG_POWER_CONTROL),
          MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL),
          MmioRead32 (GCC_SDCC_APPS_CBCR (GCC_SDCC2_OFFSET))
          ));
      }
      MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);
      SdhciResetCmdDat (HcBase);
      Packet->TransactionStatus = EFI_DEVICE_ERROR;
      return EFI_DEVICE_ERROR;
    }
    if (IntSts & SDHCI_INT_CMD_COMPLETE) {
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, SDHCI_INT_CMD_COMPLETE);
      CmdDone = TRUE;
      break;
    }
    MicroSecondDelay (1);
  }

  if (!CmdDone) {
    DEBUG ((
      EFI_D_ERROR,
      "QcomSdhci: CMD%d timeout Prs=0x%x Int=0x%x Err=0x%x\n",
      CmdIndex,
      MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE),
      MmioRead16 (HcBase + SDHCI_REG_INT_STATUS),
      MmioRead16 (HcBase + SDHCI_REG_ERR_INT_STATUS)
      ));
    SdhciResetCmdDat (HcBase);
    Packet->TransactionStatus = EFI_TIMEOUT;
    return EFI_TIMEOUT;
  }

  // Read Response
  ZeroMem (Packet->SdMmcStatusBlk, sizeof (EFI_SD_MMC_STATUS_BLOCK));
  if (Packet->SdMmcCmdBlk->CommandType != SdMmcCommandTypeBc) {
    Packet->SdMmcStatusBlk->Resp0 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE0);
    if (Packet->SdMmcCmdBlk->ResponseType == SdMmcResponseTypeR2) {
      Packet->SdMmcStatusBlk->Resp1 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE1);
      Packet->SdMmcStatusBlk->Resp2 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE2);
      Packet->SdMmcStatusBlk->Resp3 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE3);
    }
  }

  // Wait busy if R1b
  if (Packet->SdMmcCmdBlk->ResponseType == SdMmcResponseTypeR1b && !HasData) {
    for (UINTN Retry = 0; Retry < 1000000; Retry++) {
      UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
      if (IntSts & SDHCI_INT_XFER_COMPLETE) {
        MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, SDHCI_INT_XFER_COMPLETE);
        break;
      }
      if ((MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE) & SDHCI_DAT_INHIBIT) == 0) {
        break;
      }
      MicroSecondDelay (1);
    }
  }

  // Data Transfer (PIO)
  if (HasData) {
    VOID *Buf = IsRead ? Packet->InDataBuffer : Packet->OutDataBuffer;
    Status    = SdhciTransferPio (HcBase, IsRead, Buf, BlockSize, BlockCount);
    if (EFI_ERROR (Status)) {
      Packet->TransactionStatus = Status;
      return Status;
    }
  }

  if (Private->IsSd) {
    if (CmdIndex == 3 || CmdIndex == 7 || CmdIndex == 13) {
      DEBUG ((
        EFI_D_ERROR,
        "QcomSdhci: SD2 CMD%d Arg=0x%x R0=0x%x Prs=0x%08x\n",
        CmdIndex,
        CmdArg,
        Packet->SdMmcStatusBlk->Resp0,
        MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE)
        ));
    }
    if (Private->LastWasAppCmd && CmdIndex == 6 && (CmdArg & 0x3U) == 2U) {
      // ACMD6: SET_BUS_WIDTH (4-bit)
      MmioOr8 (HcBase + SDHCI_REG_HOST_CONTROL, SDHCI_HC_4BIT_WIDTH);
    } else if (!Private->LastWasAppCmd && CmdIndex == 6 && (CmdArg & BIT31) != 0 && (CmdArg & 0xFU) == 1U) {
      // CMD6: SD Switch Function -> High Speed (keep stable 19.2 MHz XO clock)
      MmioOr8 (HcBase + SDHCI_REG_HOST_CONTROL, SDHCI_HC_HS_EN);
    } else if (CmdIndex == 3) {
      // Keep 400 kHz for now to verify CMD17 block reads work before raising clock
    }
    Private->LastWasAppCmd = (CmdIndex == 55);
  } else if (CmdIndex == 6) {
    // Track eMMC CMD6 to update host bus width & speed
    UINT8 Access = (CmdArg >> 24) & 0x3;
    UINT8 Index  = (CmdArg >> 16) & 0xFF;
    UINT8 Value  = (CmdArg >> 8)  & 0xFF;
    if (Access == 3 && Index == 183) { // EXT_CSD_BUS_WIDTH
      UINT8 Hc = MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL);
      Hc &= ~(SDHCI_HC_4BIT_WIDTH | SDHCI_HC_8BIT_WIDTH);
      if (Value == 2 || Value == 6) {
        Hc |= SDHCI_HC_8BIT_WIDTH;
      } else if (Value == 1 || Value == 5) {
        Hc |= SDHCI_HC_4BIT_WIDTH;
      }
      MmioWrite8 (HcBase + SDHCI_REG_HOST_CONTROL, Hc);
    } else if (Access == 3 && Index == 185) { // EXT_CSD_HS_TIMING
      UINT8 Hc = MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL);
      if (Value >= 1) {
        Hc |= SDHCI_HC_HS_EN;
      } else {
        Hc &= ~SDHCI_HC_HS_EN;
      }
      MmioWrite8 (HcBase + SDHCI_REG_HOST_CONTROL, Hc);
    }
  }

  Packet->TransactionStatus = EFI_SUCCESS;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
QcomSdhciGetNextSlot (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN OUT UINT8                         *Slot
  )
{
  if (This == NULL || Slot == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (*Slot == 0xFF) {
    *Slot = 0;
    return EFI_SUCCESS;
  }

  return EFI_NOT_FOUND;
}

EFI_STATUS
EFIAPI
QcomSdhciBuildDevicePath (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN     UINT8                          Slot,
  IN OUT EFI_DEVICE_PATH_PROTOCOL     **DevicePath
  )
{
  QCOM_SDHCI_PRIVATE *Private;

  if (This == NULL || DevicePath == NULL || Slot != 0) {
    return EFI_INVALID_PARAMETER;
  }

  Private = QCOM_SDHCI_FROM_THIS (This);
  if (Private->IsSd) {
    SD_DEVICE_PATH *SdNode = AllocateCopyPool (sizeof (SD_DEVICE_PATH), &mSdDevicePathTemplate);
    if (SdNode == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }
    *DevicePath = (EFI_DEVICE_PATH_PROTOCOL *)SdNode;
  } else {
    EMMC_DEVICE_PATH *EmmcNode = AllocateCopyPool (sizeof (EMMC_DEVICE_PATH), &mEmmcDevicePathTemplate);
    if (EmmcNode == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }
    *DevicePath = (EFI_DEVICE_PATH_PROTOCOL *)EmmcNode;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
QcomSdhciGetSlotNumber (
  IN  EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN  EFI_DEVICE_PATH_PROTOCOL      *DevicePath,
  OUT UINT8                         *Slot
  )
{
  QCOM_SDHCI_PRIVATE *Private;

  if (This == NULL || DevicePath == NULL || Slot == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Private = QCOM_SDHCI_FROM_THIS (This);
  if (Private->IsSd) {
    if (DevicePath->Type != MESSAGING_DEVICE_PATH ||
        DevicePath->SubType != MSG_SD_DP ||
        DevicePathNodeLength (DevicePath) != sizeof (SD_DEVICE_PATH)) {
      return EFI_UNSUPPORTED;
    }
  } else {
    if (DevicePath->Type != MESSAGING_DEVICE_PATH ||
        DevicePath->SubType != MSG_EMMC_DP ||
        DevicePathNodeLength (DevicePath) != sizeof (EMMC_DEVICE_PATH)) {
      return EFI_UNSUPPORTED;
    }
  }

  *Slot = 0;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
QcomSdhciResetDevice (
  IN EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN UINT8                          Slot
  )
{
  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
QcomSdhciIdentifyEmmc (
  IN QCOM_SDHCI_PRIVATE *Private
  )
{
  EFI_STATUS                           Status;
  EFI_SD_MMC_COMMAND_BLOCK             CmdBlk;
  EFI_SD_MMC_STATUS_BLOCK              StsBlk;
  EFI_SD_MMC_PASS_THRU_COMMAND_PACKET  Packet;

  // 0. Wake eMMC from LK Sleep state (mmc_put_card_to_sleep uses CMD5 with RCA=2)
  //    In Sleep state, eMMC ignores CMD0/CMD1 until CMD5 awake (BIT15=0) is sent!
  UINT32 WakeRcas[] = { 2, 1 };
  for (UINTN i = 0; i < 2; i++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 5;
    CmdBlk.CommandArgument = (WakeRcas[i] << 16); // BIT15=0 => AWAKE
    CmdBlk.CommandType     = SdMmcCommandTypeAc;
    CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    MicroSecondDelay (2000);
  }

  // 1. CMD0: GO_IDLE_STATE (reset card to Idle state)
  ZeroMem (&CmdBlk, sizeof (CmdBlk));
  ZeroMem (&StsBlk, sizeof (StsBlk));
  ZeroMem (&Packet, sizeof (Packet));
  CmdBlk.CommandIndex    = 0;
  CmdBlk.CommandArgument = 0;
  CmdBlk.CommandType     = SdMmcCommandTypeBc;
  Packet.SdMmcCmdBlk     = &CmdBlk;
  Packet.SdMmcStatusBlk  = &StsBlk;
  Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD0 failed: %r\n", Status));
    return Status;
  }
  MicroSecondDelay (2000);

  // 2. CMD1: SEND_OP_COND (poll until BIT31 ready, max 100 retries)
  BOOLEAN Ready = FALSE;
  UINT32  LastOcr = 0;
  EFI_STATUS LastCmd1Sts = EFI_SUCCESS;
  for (UINTN Retry = 0; Retry < 100; Retry++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 1;
    CmdBlk.CommandArgument = 0x40FF8080;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR3;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    LastCmd1Sts = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    LastOcr = StsBlk.Resp0;
    if (!EFI_ERROR (LastCmd1Sts) && (StsBlk.Resp0 & BIT31)) {
      Ready = TRUE;
      break;
    }
    MicroSecondDelay (5000);
  }
  if (!Ready) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD1 fail sts=%r ocr=0x%08x err=0x%04x\n", LastCmd1Sts, LastOcr, Private->LastErrSts));
    return EFI_TIMEOUT;
  }
  DEBUG ((EFI_D_WARN, "QcomSdhci: CMD1 OK ocr=0x%08x\n", LastOcr));
  MicroSecondDelay (5000);

  // 3. CMD2: ALL_SEND_CID (retry up to 3 times)
  Status = EFI_DEVICE_ERROR;
  for (UINTN Retry = 0; Retry < 3; Retry++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 2;
    CmdBlk.CommandArgument = 0;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR2;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    if (!EFI_ERROR (Status)) {
      break;
    }
    MicroSecondDelay (5000);
  }
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD2 failed: %r err=0x%04x\n", Status, Private->LastErrSts));
    return Status;
  }

  // 4. CMD3: SET_RELATIVE_ADDR (RCA = Slot + 1 = 1, leaves card in Standby for EmmcDxe)
  ZeroMem (&CmdBlk, sizeof (CmdBlk));
  ZeroMem (&StsBlk, sizeof (StsBlk));
  ZeroMem (&Packet, sizeof (Packet));
  CmdBlk.CommandIndex    = 3;
  CmdBlk.CommandArgument = (1 << 16);
  CmdBlk.CommandType     = SdMmcCommandTypeAc;
  CmdBlk.ResponseType    = SdMmcResponseTypeR1;
  Packet.SdMmcCmdBlk     = &CmdBlk;
  Packet.SdMmcStatusBlk  = &StsBlk;
  Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD3 failed: %r\n", Status));
    return Status;
  }

  DEBUG ((EFI_D_WARN, "QcomSdhci: eMMC identified (RCA=1)\n"));
  return EFI_SUCCESS;
}

STATIC
VOID
SdhciMsmSetAppsClockXo (
  IN UINTN  GccOffset,
  IN UINT32 CfgRcgr
  )
{
  // Clear M/N/D for bypass/divider mode on XO (19.2 MHz, source 0)
  MmioWrite32 (GCC_SDCC_APPS_M (GccOffset), 0);
  MmioWrite32 (GCC_SDCC_APPS_N (GccOffset), 0);
  MmioWrite32 (GCC_SDCC_APPS_D (GccOffset), 0);
  MmioWrite32 (GCC_SDCC_APPS_CFG_RCGR (GccOffset), CfgRcgr);
  MmioOr32 (GCC_SDCC_APPS_CMD_RCGR (GccOffset), BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC_APPS_CMD_RCGR (GccOffset)) & BIT0) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
VOID
SdhciMsmSetAppsClock400k (
  IN UINTN GccOffset
  )
{
  // Official gcc-msm8916/8917 F(400000, P_XO, 12, 1, 4): 19.2 MHz / 12 * (1/4) = 400 kHz
  MmioWrite32 (GCC_SDCC_APPS_M (GccOffset), 0x00000001);
  MmioWrite32 (GCC_SDCC_APPS_N (GccOffset), 0x000000FC); // ~(4 - 1) & 0xFF
  MmioWrite32 (GCC_SDCC_APPS_D (GccOffset), 0x000000FB); // ~4 & 0xFF
  MmioWrite32 (GCC_SDCC_APPS_CFG_RCGR (GccOffset), (2 << 12) | 0x17);
  MmioOr32 (GCC_SDCC_APPS_CMD_RCGR (GccOffset), BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC_APPS_CMD_RCGR (GccOffset)) & BIT0) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
VOID
SpmiEnsureLdoOn (
  IN CONST CHAR8 *Name,
  IN UINT32       TargetPpid
  )
{
  INT32 LdoCh = -1;
  for (UINT32 Ch = 0; Ch < 256; Ch++) {
    UINT32 Ppid = (MmioRead32 (SPMI_CHNL_TABLE (Ch)) >> 8) & 0xFFF;
    if (Ppid == TargetPpid) {
      LdoCh = (INT32)Ch;
      break;
    }
  }

  UINT8  EnCtl  = 0;
  UINT8  Sts1   = 0;
  UINT32 WrSts  = 0;
  if (LdoCh >= 0) {
    UINTN ObsBase = SPMI_OBSRVR_BASE + SPMI_V2_CHNL_STRIDE * (UINT32)LdoCh;
    MmioWrite32 (ObsBase + SPMI_REG_CMD, (SPMI_CMD_EXT_READL << 27) | (0x46 << 4));
    for (UINTN i = 0; i < 1000; i++) {
      if (MmioRead32 (ObsBase + SPMI_REG_STATUS) & BIT0) {
        EnCtl = (UINT8)(MmioRead32 (ObsBase + SPMI_REG_RDATA0) & 0xFF);
        break;
      }
      MicroSecondDelay (1);
    }

    MmioWrite32 (ObsBase + SPMI_REG_CMD, (SPMI_CMD_EXT_READL << 27) | (0x08 << 4));
    for (UINTN i = 0; i < 1000; i++) {
      if (MmioRead32 (ObsBase + SPMI_REG_STATUS) & BIT0) {
        Sts1 = (UINT8)(MmioRead32 (ObsBase + SPMI_REG_RDATA0) & 0xFF);
        break;
      }
      MicroSecondDelay (1);
    }

    // If LDO is OFF, attempt enabling via SPMI Chnls
    if ((EnCtl & BIT7) == 0) {
      UINTN ChBase = SPMI_CHNLS_BASE + SPMI_V2_CHNL_STRIDE * (UINT32)LdoCh;
      MmioWrite32 (ChBase + SPMI_REG_WDATA0, 0x80);
      MmioWrite32 (ChBase + SPMI_REG_CMD, (SPMI_CMD_EXT_WRITEL << 27) | (0x46 << 4));
      for (UINTN i = 0; i < 1000; i++) {
        WrSts = MmioRead32 (ChBase + SPMI_REG_STATUS);
        if (WrSts & BIT0) {
          break;
        }
        MicroSecondDelay (1);
      }
      MicroSecondDelay (5000);
    }
  }

  DEBUG ((EFI_D_WARN, "QcomSdhci: %a(0x%x) Ch=%d En=0x%02x Sts=0x%02x WrSts=0x%02x\n",
    Name, TargetPpid, LdoCh, EnCtl, Sts1, WrSts));
}

//
// MSM8917 SMEM & RPM-SMD (for enabling RPM-owned PM8937 L10 2.80V FT5346 VDD)
//
#define SMEM_BASE                   0x86300000ULL
#define SMEM_SIZE                   0x00100000ULL
#define RPM_MSG_RAM_BASE            0x00060000ULL
#define RPM_MSG_RAM_SIZE            0x00008000ULL
#define APCS_IPC_RPM_REG            0x0B011008ULL
#define APCS_IPC_RPM_BIT            BIT0

#define SMD_APPS_RPM_EDGE           15U
#define SMD_STATE_OPENING           1U
#define SMD_STATE_OPENED            2U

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
  CHAR8  Name[20];
  UINT32 Cid;
  UINT32 Flags;
  UINT32 RefCount;
} SMD_ALLOC_ENTRY;
#pragma pack()

// Offsets inside smd_half_channel_word_access (11 * UINT32 = 44 bytes)
#define SMD_W_STATE                 0x00
#define SMD_W_FDSR                  0x04
#define SMD_W_FCTS                  0x08
#define SMD_W_FCD                   0x0C
#define SMD_W_FRI                   0x10
#define SMD_W_FHEAD                 0x14
#define SMD_W_FTAIL                 0x18
#define SMD_W_FSTATE                0x1C
#define SMD_W_FBLOCKREADINTR        0x20
#define SMD_W_TAIL                  0x24
#define SMD_W_HEAD                  0x28
#define SMD_W_HALF_SIZE             44U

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

  UINT64 Base;
  UINT64 Limit;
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
  STATIC CONST UINT32 AllocTblIds[2]  = { 13, 266 };
  STATIC CONST UINT32 InfoBaseIds[2]  = { 14, 138 };
  STATIC CONST UINT32 FifoBaseIds[2]  = { 338, 202 };

  UINTN  InfoAddr = 0;
  UINTN  FifoAddr = 0;
  UINT32 InfoSize = 0;
  UINT32 FifoSize = 0;

  for (UINTN Tbl = 0; Tbl < 2 && InfoAddr == 0; Tbl++) {
    UINT32 TblSize = 0;
    UINTN  TblAddr = SmemGetGlobalItem (AllocTblIds[Tbl], &TblSize);
    if (TblAddr == 0 || TblSize < sizeof (SMD_ALLOC_ENTRY)) {
      continue;
    }

    UINT32 EntryCount = TblSize / sizeof (SMD_ALLOC_ENTRY);
    if (EntryCount > 64) {
      EntryCount = 64;
    }

    for (UINT32 i = 0; i < EntryCount; i++) {
      volatile SMD_ALLOC_ENTRY *Ent = (volatile SMD_ALLOC_ENTRY *)(TblAddr + i * sizeof (SMD_ALLOC_ENTRY));
      if (Ent->RefCount == 0) {
        continue;
      }
      if ((Ent->Flags & 0xFFU) != SMD_APPS_RPM_EDGE) {
        continue;
      }
      CHAR8 NameBuf[21];
      for (UINTN k = 0; k < 20; k++) {
        NameBuf[k] = Ent->Name[k];
      }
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
    DEBUG ((EFI_D_WARN, "RpmSmd: rpm_requests not found (Info=0x%p/%u Fifo=0x%p/%u)\n",
      (VOID *)InfoAddr, InfoSize, (VOID *)FifoAddr, FifoSize));
    return;
  }

  UINT32 FifoHalf = FifoSize / 2;
  if ((FifoHalf & (FifoHalf - 1)) != 0 || FifoHalf < 128) {
    return;
  }

  UINTN TxInfo = InfoAddr;
  UINTN RxInfo = InfoAddr + SMD_W_HALF_SIZE;
  UINTN TxFifo = FifoAddr;
  UINTN RxFifo = FifoAddr + FifoHalf;
  (VOID)RxFifo;

  // Ensure channel is OPENED
  UINT32 TxState = MmioRead32 (TxInfo + SMD_W_STATE);
  UINT32 RxState = MmioRead32 (RxInfo + SMD_W_STATE);
  if (TxState != SMD_STATE_OPENED) {
    MmioWrite32 (TxInfo + SMD_W_STATE, SMD_STATE_OPENING);
    MmioWrite32 (TxInfo + SMD_W_FDSR, 1);
    MmioWrite32 (TxInfo + SMD_W_FCTS, 1);
    MmioWrite32 (TxInfo + SMD_W_FCD,  1);
    MmioWrite32 (TxInfo + SMD_W_FSTATE, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);

    for (UINTN i = 0; i < 5000; i++) {
      RxState = MmioRead32 (RxInfo + SMD_W_STATE);
      if (RxState == SMD_STATE_OPENING || RxState == SMD_STATE_OPENED) {
        break;
      }
      MicroSecondDelay (10);
    }

    MmioWrite32 (TxInfo + SMD_W_STATE, SMD_STATE_OPENED);
    MmioWrite32 (TxInfo + SMD_W_FSTATE, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);

    for (UINTN i = 0; i < 5000; i++) {
      RxState = MmioRead32 (RxInfo + SMD_W_STATE);
      if (RxState == SMD_STATE_OPENED) {
        break;
      }
      MicroSecondDelay (10);
    }
  }

  if (MmioRead32 (RxInfo + SMD_W_STATE) != SMD_STATE_OPENED) {
    DEBUG ((EFI_D_WARN, "RpmSmd: channel not opened (Tx=%u Rx=%u)\n",
      MmioRead32 (TxInfo + SMD_W_STATE), MmioRead32 (RxInfo + SMD_W_STATE)));
    return;
  }

  // Drain any pending RX data first
  UINT32 RxHead = MmioRead32 (RxInfo + SMD_W_HEAD);
  UINT32 RxTail = MmioRead32 (RxInfo + SMD_W_TAIL);
  if (RxTail != RxHead) {
    MmioWrite32 (RxInfo + SMD_W_TAIL, RxHead);
    MmioWrite32 (RxInfo + SMD_W_FTAIL, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);
  }

  // Build 20-byte SMD header + 52-byte RPM v0 request for ldoa #10 (pm8937_l10):
  //   uv   = 2800000 (0x002AB980)
  //   swen = 1
  UINT32 Packet[18];
  Packet[0]  = 52U;          // SMD packet payload length
  Packet[1]  = 0U;
  Packet[2]  = 0U;
  Packet[3]  = 0U;
  Packet[4]  = 0U;
  Packet[5]  = 0x00716572U;  // service_type = "req\0"
  Packet[6]  = 44U;          // request_len = 20 + 24
  Packet[7]  = 0x52495600U | (ResourceId & 0xFFU);  // msg_id
  Packet[8]  = 0U;           // set = ACTIVE_SET
  Packet[9]  = 0x616F646CU;  // resource_type = "ldoa"
  Packet[10] = ResourceId;   // resource_id (pm8937_lX)
  Packet[11] = 24U;          // data_len = 2 KVPs (24 bytes)
  Packet[12] = 0x00007675U;  // KVP 1 key = "uv\0\0"
  Packet[13] = 4U;           // KVP 1 len = 4
  Packet[14] = MicroVolts;   // KVP 1 val in uV
  Packet[15] = 0x6E657773U;  // KVP 2 key = "swen"
  Packet[16] = 4U;           // KVP 2 len = 4
  Packet[17] = 1U;           // KVP 2 val = 1 (ENABLE)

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

  // Wait briefly for RPM to consume request & send ACK
  for (UINTN i = 0; i < 5000; i++) {
    if (MmioRead32 (TxInfo + SMD_W_TAIL) == NewHead &&
        MmioRead32 (RxInfo + SMD_W_HEAD) != MmioRead32 (RxInfo + SMD_W_TAIL)) {
      break;
    }
    MicroSecondDelay (10);
  }

  // Drain ACK from RX FIFO
  RxHead = MmioRead32 (RxInfo + SMD_W_HEAD);
  if (MmioRead32 (RxInfo + SMD_W_TAIL) != RxHead) {
    MmioWrite32 (RxInfo + SMD_W_TAIL, RxHead);
    MmioWrite32 (RxInfo + SMD_W_FTAIL, 1);
    MemoryFence ();
    MmioWrite32 (APCS_IPC_RPM_REG, APCS_IPC_RPM_BIT);
  }

  MicroSecondDelay (5000);
}
#ifndef QCOM_NO_BQ25601

//
// TI BQ25601 OTG 5V Boost via BLSP2_QUP1 (0x07AF5000, I2C slave 0x6B)
//
#define BLSP2_QUP1_BASE             0x07AF5000ULL
#define BQ25601_I2C_ADDR            0x6BU

#define QUP_CONFIG                  0x000
#define QUP_STATE                   0x004
#define QUP_IO_MODES                0x008
#define QUP_SW_RESET                0x00C
#define QUP_OPERATIONAL             0x018
#define QUP_ERROR_FLAGS             0x01C
#define QUP_ERROR_FLAGS_EN          0x020
#define QUP_OPERATIONAL_MASK        0x028
#define QUP_MX_OUTPUT_COUNT         0x100
#define QUP_OUT_FIFO_BASE           0x110
#define QUP_MX_WRITE_COUNT          0x150
#define QUP_MX_INPUT_COUNT          0x200
#define QUP_MX_READ_COUNT           0x208
#define QUP_IN_FIFO_BASE            0x218
#define QUP_I2C_MASTER_CLK_CTL      0x400
#define QUP_I2C_STATUS              0x404
#define QUP_I2C_MASTER_CONFIG       0x408

STATIC
BOOLEAN
Qup2WaitState (
  IN UINTN  Base,
  IN UINT32 State,
  IN BOOLEAN OnlyValid
  )
{
  for (UINTN i = 0; i < 2000; i++) {
    UINT32 Val = MmioRead32 (Base + QUP_STATE);
    if ((Val & BIT2) != 0) {
      if (OnlyValid || ((Val & 3U) == State)) {
        return TRUE;
      }
    }
    MicroSecondDelay (2);
  }
  return FALSE;
}

STATIC
BOOLEAN
Qup2SetState (
  IN UINTN  Base,
  IN UINT32 State
  )
{
  if (!Qup2WaitState (Base, 0, TRUE)) {
    return FALSE;
  }
  MmioWrite32 (Base + QUP_STATE, State);
  MemoryFence ();
  return Qup2WaitState (Base, State, FALSE);
}

STATIC
BOOLEAN
Qup2ReadReg (
  IN  UINTN  Base,
  IN  UINT8  Slave,
  IN  UINT8  Reg,
  OUT UINT8 *OutVal
  )
{
  MmioWrite32 (Base + QUP_SW_RESET, 1);
  MemoryFence ();
  if (!Qup2WaitState (Base, 0, FALSE)) {
    return FALSE;
  }

  MmioWrite32 (Base + QUP_CONFIG, 0x0207U);
  MmioWrite32 (Base + QUP_ERROR_FLAGS_EN, 0x3CU);
  MmioWrite32 (Base + QUP_I2C_MASTER_CONFIG, 1U);
  MmioWrite32 (Base + QUP_MX_INPUT_COUNT, 0);
  MmioWrite32 (Base + QUP_MX_OUTPUT_COUNT, 0);
  MmioWrite32 (Base + QUP_MX_READ_COUNT, 3U);   // 2-byte tag + 1-byte data
  MmioWrite32 (Base + QUP_MX_WRITE_COUNT, 9U);

  UINT32 IoModes = MmioRead32 (Base + QUP_IO_MODES);
  IoModes &= ~0x1FC00U;
  IoModes |= 0x0C000U; // PACK_EN | UNPACK_EN, FIFO mode
  MmioWrite32 (Base + QUP_IO_MODES, IoModes);

  MmioWrite32 (Base + QUP_OPERATIONAL_MASK, 0);
  MmioWrite32 (Base + QUP_I2C_STATUS, 0x0380003CU);
  MmioWrite32 (Base + QUP_ERROR_FLAGS, 0x3CU);
  MmioWrite32 (Base + QUP_OPERATIONAL, 0x300U);
  MemoryFence ();

  if (!Qup2SetState (Base, 1U)) {
    return FALSE;
  }
  MmioWrite32 (Base + QUP_I2C_MASTER_CLK_CTL, (62U << 16) | 124U); // 100 kHz
  MemoryFence ();
  if (!Qup2SetState (Base, 3U)) {
    return FALSE;
  }

  UINT32 W0 = 0x81U | (((UINT32)(Slave << 1)) << 8) | (0x82U << 16) | (1U << 24);
  UINT32 W1 = (UINT32)Reg | (0x81U << 8) | (((UINT32)((Slave << 1) | 1U)) << 16) | (0x87U << 24);
  UINT32 W2 = 1U;
  MmioWrite32 (Base + QUP_OUT_FIFO_BASE, W0);
  MmioWrite32 (Base + QUP_OUT_FIFO_BASE, W1);
  MmioWrite32 (Base + QUP_OUT_FIFO_BASE, W2);
  MemoryFence ();

  if (!Qup2SetState (Base, 1U)) {
    return FALSE;
  }

  BOOLEAN Ok = FALSE;
  for (UINTN i = 0; i < 2500; i++) {
    UINT32 Sts = MmioRead32 (Base + QUP_I2C_STATUS);
    UINT32 Err = MmioRead32 (Base + QUP_ERROR_FLAGS);
    UINT32 Op  = MmioRead32 (Base + QUP_OPERATIONAL);
    if ((Sts & 0x0380003CU) != 0 || (Err & 0x3CU) != 0) {
      break;
    }
    if ((Op & BIT11) != 0) {
      UINT32 RxWord = MmioRead32 (Base + QUP_IN_FIFO_BASE);
      *OutVal = (UINT8)((RxWord >> 16) & 0xFFU);
      Ok = TRUE;
      break;
    }
    MicroSecondDelay (4);
  }

  Qup2SetState (Base, 0U);
  return Ok;
}

STATIC
BOOLEAN
Qup2WriteReg (
  IN UINTN Base,
  IN UINT8 Slave,
  IN UINT8 Reg,
  IN UINT8 Val
  )
{
  MmioWrite32 (Base + QUP_SW_RESET, 1);
  MemoryFence ();
  if (!Qup2WaitState (Base, 0, FALSE)) {
    return FALSE;
  }

  MmioWrite32 (Base + QUP_CONFIG, 0x0287U); // NO_INPUT | I2C | N=7
  MmioWrite32 (Base + QUP_ERROR_FLAGS_EN, 0x3CU);
  MmioWrite32 (Base + QUP_I2C_MASTER_CONFIG, 1U);
  MmioWrite32 (Base + QUP_MX_INPUT_COUNT, 0);
  MmioWrite32 (Base + QUP_MX_OUTPUT_COUNT, 0);
  MmioWrite32 (Base + QUP_MX_READ_COUNT, 0);
  MmioWrite32 (Base + QUP_MX_WRITE_COUNT, 6U);

  UINT32 IoModes = MmioRead32 (Base + QUP_IO_MODES);
  IoModes &= ~0x1FC00U;
  IoModes |= 0x0C000U;
  MmioWrite32 (Base + QUP_IO_MODES, IoModes);

  MmioWrite32 (Base + QUP_OPERATIONAL_MASK, 0);
  MmioWrite32 (Base + QUP_I2C_STATUS, 0x0380003CU);
  MmioWrite32 (Base + QUP_ERROR_FLAGS, 0x3CU);
  MmioWrite32 (Base + QUP_OPERATIONAL, 0x300U);
  MemoryFence ();

  if (!Qup2SetState (Base, 1U)) {
    return FALSE;
  }
  MmioWrite32 (Base + QUP_I2C_MASTER_CLK_CTL, (62U << 16) | 124U); // 100 kHz
  MemoryFence ();
  if (!Qup2SetState (Base, 3U)) {
    return FALSE;
  }

  UINT32 W0 = 0x81U | (((UINT32)(Slave << 1)) << 8) | (0x83U << 16) | (2U << 24);
  UINT32 W1 = (UINT32)Reg | (((UINT32)Val) << 8);
  MmioWrite32 (Base + QUP_OUT_FIFO_BASE, W0);
  MmioWrite32 (Base + QUP_OUT_FIFO_BASE, W1);
  MemoryFence ();

  if (!Qup2SetState (Base, 1U)) {
    return FALSE;
  }

  BOOLEAN Ok = FALSE;
  for (UINTN i = 0; i < 2500; i++) {
    UINT32 Sts = MmioRead32 (Base + QUP_I2C_STATUS);
    UINT32 Err = MmioRead32 (Base + QUP_ERROR_FLAGS);
    UINT32 Op  = MmioRead32 (Base + QUP_OPERATIONAL);
    if ((Sts & 0x0380003CU) != 0 || (Err & 0x3CU) != 0) {
      break;
    }
    if ((Op & (BIT8 | BIT10)) != 0) {
      Ok = TRUE;
      break;
    }
    MicroSecondDelay (4);
  }

  Qup2SetState (Base, 0U);
  return Ok;
}

STATIC
VOID
Bq25601EnableOtg5v (VOID)
{
  UINTN Base = (UINTN)BLSP2_QUP1_BASE;
  UINT8 RegVal = 0;

  // 1. Disable 40s I2C watchdog (REG05 bits[5:4] = 00) so OTG stays ON in Windows
  if (!Qup2ReadReg (Base, BQ25601_I2C_ADDR, 0x05, &RegVal)) {
    DEBUG ((EFI_D_WARN, "BQ25601: I2C probe failed on BLSP2_QUP1\n"));
    return;
  }
  Qup2WriteReg (Base, BQ25601_I2C_ADDR, 0x05, (UINT8)(RegVal & ~0x30U));

  // 2. Set OTG boost current limit to 1.2A (REG02 bit7 = 1)
  if (Qup2ReadReg (Base, BQ25601_I2C_ADDR, 0x02, &RegVal)) {
    Qup2WriteReg (Base, BQ25601_I2C_ADDR, 0x02, (UINT8)(RegVal | 0x80U));
  }

  // 3. Set OTG boost voltage to 5.0V (REG06 bits[5:4] = 01)
  if (Qup2ReadReg (Base, BQ25601_I2C_ADDR, 0x06, &RegVal)) {
    Qup2WriteReg (Base, BQ25601_I2C_ADDR, 0x06, (UINT8)((RegVal & ~0x30U) | 0x10U));
  }

  // 4. Enable OTG 5V Boost (REG01 bit5 = 1)
  if (Qup2ReadReg (Base, BQ25601_I2C_ADDR, 0x01, &RegVal)) {
    Qup2WriteReg (Base, BQ25601_I2C_ADDR, 0x01, (UINT8)(RegVal | 0x20U));
  }
}
#endif

STATIC
VOID
SdhciMsmEnsureLdo8On (VOID)
{
  SpmiEnsureLdoOn ("L8",  PM8937_L8_PPID);
  RpmSmdEnableLdo (10, 2800000);
#ifndef QCOM_NO_BQ25601
  Bq25601EnableOtg5v ();
#endif

  // Ensure SDC1 TLMM pads have active drive/pull (CLK=16mA no-pull, CMD/DATA=10mA pull-up)
  MmioWrite32 (TLMM_SDC1_HDRV_PULL_CTL, 0x00016DB6);
}

STATIC
VOID
SdhciMsmEnableClocks (
  IN UINTN GccOffset
  )
{
  // Enable AHB clock
  MmioOr32 (GCC_SDCC_AHB_CBCR (GccOffset), BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC_AHB_CBCR (GccOffset)) & BIT31) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }

  // Configure APPS clock to 400 kHz (required for initial identification)
  SdhciMsmSetAppsClock400k (GccOffset);

  // Enable APPS clock
  MmioOr32 (GCC_SDCC_APPS_CBCR (GccOffset), BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC_APPS_CBCR (GccOffset)) & BIT31) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
VOID
SdhciMsmAckPwrIrq (
  IN UINTN CoreBase
  )
{
  for (UINTN Retry = 0; Retry < 1000; Retry++) {
    UINT32 PwrSts = MmioRead32 (CoreBase + CORE_PWRCTL_STATUS);
    if (PwrSts != 0) {
      MmioWrite32 (CoreBase + CORE_PWRCTL_CLEAR, PwrSts);
      UINT32 Ack = 0;
      if (PwrSts & (CORE_PWRCTL_BUS_OFF | CORE_PWRCTL_BUS_ON)) {
        Ack |= CORE_PWRCTL_BUS_SUCCESS;
      }
      if (PwrSts & (CORE_PWRCTL_IO_LOW | CORE_PWRCTL_IO_HIGH)) {
        Ack |= CORE_PWRCTL_IO_SUCCESS;
      }
      if (Ack != 0) {
        MmioWrite32 (CoreBase + CORE_PWRCTL_CTL, Ack);
      }
      return;
    }
    MicroSecondDelay (10);
  }
}

STATIC
EFI_STATUS
QcomSdhciIdentifySd (
  IN QCOM_SDHCI_PRIVATE *Private
  )
{
  EFI_SD_MMC_COMMAND_BLOCK            CmdBlk;
  EFI_SD_MMC_STATUS_BLOCK             StsBlk;
  EFI_SD_MMC_PASS_THRU_COMMAND_PACKET Packet;
  EFI_STATUS                          Status;
  UINT32                              Ocr = 0;

  // CMD0: GO_IDLE_STATE
  ZeroMem (&CmdBlk, sizeof (CmdBlk));
  ZeroMem (&StsBlk, sizeof (StsBlk));
  ZeroMem (&Packet, sizeof (Packet));
  CmdBlk.CommandIndex    = 0;
  CmdBlk.CommandArgument = 0;
  CmdBlk.CommandType     = SdMmcCommandTypeBc;
  Packet.SdMmcCmdBlk     = &CmdBlk;
  Packet.SdMmcStatusBlk  = &StsBlk;
  Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: SD CMD0 fail (%r)\n", Status));
    return Status;
  }
  MicroSecondDelay (2000);

  // CMD8: SEND_IF_COND (2.7-3.6V, check pattern 0xAA)
  ZeroMem (&CmdBlk, sizeof (CmdBlk));
  ZeroMem (&StsBlk, sizeof (StsBlk));
  ZeroMem (&Packet, sizeof (Packet));
  CmdBlk.CommandIndex    = 8;
  CmdBlk.CommandArgument = 0x000001AA;
  CmdBlk.CommandType     = SdMmcCommandTypeBcr;
  CmdBlk.ResponseType    = SdMmcResponseTypeR7;
  Packet.SdMmcCmdBlk     = &CmdBlk;
  Packet.SdMmcStatusBlk  = &StsBlk;
  Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD CMD8 %r resp=0x%08x\n", Status, StsBlk.Resp0));

  // CMD55 + ACMD41: SD_SEND_OP_COND (HCS=1, 2.7-3.6V, S18R=0)
  for (UINTN Retry = 0; Retry < 200; Retry++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 55;
    CmdBlk.CommandArgument = 0;
    CmdBlk.CommandType     = SdMmcCommandTypeAc;
    CmdBlk.ResponseType    = SdMmcResponseTypeR1;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    if (EFI_ERROR (Status)) {
      MicroSecondDelay (10000);
      continue;
    }

    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 41;
    CmdBlk.CommandArgument = 0x40FF8000;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR3;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    if (!EFI_ERROR (Status)) {
      Ocr = StsBlk.Resp0;
      if ((Ocr & BIT31) != 0) {
        break;
      }
    }
    MicroSecondDelay (10000);
  }

  if ((Ocr & BIT31) == 0) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: SD ACMD41 timeout ocr=0x%08x\n", Ocr));
    return EFI_TIMEOUT;
  }

  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD ACMD41 OK ocr=0x%08x\n", Ocr));
  MicroSecondDelay (2000);

  // CMD2: ALL_SEND_CID -> puts SD card into IDENT state for SdDxe CMD3
  for (UINTN Retry = 0; Retry < 3; Retry++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 2;
    CmdBlk.CommandArgument = 0;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR2;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    if (!EFI_ERROR (Status)) {
      break;
    }
    MicroSecondDelay (5000);
  }
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: SD CMD2 fail (%r)\n", Status));
    return Status;
  }

  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD identified ocr=0x%08x\n", Ocr));
  return EFI_SUCCESS;
}

STATIC
VOID
QcomSdhciInitSd2 (VOID)
{
  EFI_STATUS                   Status;
  EFI_MEMORY_REGION_DESCRIPTOR Sdhci2Region;
  QCOM_SDHCI_PRIVATE          *SdPrivate;

  Status = LocateMemoryRegionByName ("SDHCI2", &Sdhci2Region);
  if (EFI_ERROR (Status) || Sdhci2Region.Address == 0) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: SDHCI2 not in MemoryMap\n"));
    return;
  }

  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD2 start Base=0x%lx\n", (UINT64)Sdhci2Region.Address));

  SdPrivate = AllocateZeroPool (sizeof (QCOM_SDHCI_PRIVATE));
  if (SdPrivate == NULL) {
    return;
  }

  SdPrivate->Signature                = QCOM_SDHCI_SIGNATURE;
  SdPrivate->CoreBase                 = (UINTN)Sdhci2Region.Address;
  SdPrivate->HcBase                   = SdPrivate->CoreBase + 0x900;
  SdPrivate->IsSd                     = TRUE;
  SdPrivate->PassThru.IoAlign         = sizeof (UINT32);
  SdPrivate->PassThru.PassThru        = QcomSdhciPassThru;
  SdPrivate->PassThru.GetNextSlot     = QcomSdhciGetNextSlot;
  SdPrivate->PassThru.BuildDevicePath = QcomSdhciBuildDevicePath;
  SdPrivate->PassThru.GetSlotNumber   = QcomSdhciGetSlotNumber;
  SdPrivate->PassThru.ResetDevice     = QcomSdhciResetDevice;

  // Enable PM8937 L11 (2.95V VDD) and L12 (2.95V VDD-IO) for MicroSD
  RpmSmdEnableLdo (11, 2950000);
  RpmSmdEnableLdo (12, 2950000);
  SpmiEnsureLdoOn ("L11", PM8937_L11_PPID);
  SpmiEnsureLdoOn ("L12", PM8937_L12_PPID);
  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD2 LDOs ok\n"));

  // Configure SDC2 TLMM pads (CLK/CMD/DATA=10mA, CLK no-pull, CMD/DATA pull-up) and CD GPIO 67
  MmioWrite32 (TLMM_SDC2_HDRV_PULL_CTL, 0x00001F24);
  MmioWrite32 (TLMM_GPIO67_CFG, 0x00000003);
  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD2 TLMM ok\n"));

  // Enable GCC SDCC2 AHB + APPS clocks at 400 kHz
  SdhciMsmEnableClocks (GCC_SDCC2_OFFSET);
  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD2 clks ok\n"));

  // 1. Reset Qualcomm SDCC2 Core
  MmioOr32 (SdPrivate->CoreBase + MCI_POWER, MCI_POWER_SW_RST);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (SdPrivate->CoreBase + MCI_POWER) & MCI_POWER_SW_RST) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }

  // 2. Enable Qualcomm SDHCI Mode
  MmioWrite32 (SdPrivate->CoreBase + MCI_HC_MODE, MCI_HC_MODE_EN | MCI_HC_FF_CLK_SW_RST_DIS);

  // 3. SDHCI SW_RST_ALL
  MmioWrite8 (SdPrivate->HcBase + SDHCI_REG_SOFTWARE_RESET, SDHCI_SW_RST_ALL);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead8 (SdPrivate->HcBase + SDHCI_REG_SOFTWARE_RESET) & SDHCI_SW_RST_ALL) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }
  SdhciMsmAckPwrIrq (SdPrivate->CoreBase);

  // 4. Configure VENDOR_SPEC (POR 0xA9C for 3.0V SD, no 1.8V IO pad override) and 3.3V Bus Power
  MmioWrite32 (SdPrivate->HcBase + SDHCI_REG_VENDOR_SPEC, CORE_VENDOR_SPEC_POR_VAL);
  MmioWrite8 (SdPrivate->HcBase + SDHCI_REG_POWER_CONTROL, 0x0F);
  SdhciMsmAckPwrIrq (SdPrivate->CoreBase);
  MicroSecondDelay (2000);

  // 5. Enable Internal Clock & SD Clock
  MmioWrite16 (SdPrivate->HcBase + SDHCI_REG_CLOCK_CONTROL, SDHCI_CC_INT_CLK_EN);
  for (UINTN i = 0; i < 10000; i++) {
    if (MmioRead16 (SdPrivate->HcBase + SDHCI_REG_CLOCK_CONTROL) & SDHCI_CC_INT_CLK_STABLE) {
      break;
    }
    MicroSecondDelay (1);
  }
  MmioWrite16 (SdPrivate->HcBase + SDHCI_REG_CLOCK_CONTROL, SDHCI_CC_INT_CLK_EN | SDHCI_CC_SD_CLK_EN);

  // 6. Enable status bits (polling mode: Signal Enable = 0)
  MmioWrite16 (SdPrivate->HcBase + SDHCI_REG_INT_STATUS_EN, 0xFFFF);
  MmioWrite16 (SdPrivate->HcBase + SDHCI_REG_ERR_INT_STATUS_EN, 0xFFFF);
  MmioWrite16 (SdPrivate->HcBase + SDHCI_REG_INT_SIGNAL_EN, 0x0000);
  MmioWrite8  (SdPrivate->HcBase + SDHCI_REG_TIMEOUT_CONTROL, 0x0E);

  MicroSecondDelay (10000);
  DEBUG ((EFI_D_ERROR, "QcomSdhci: SD2 Prs=0x%08x\n", MmioRead32 (SdPrivate->HcBase + SDHCI_REG_PRESENT_STATE)));

  // Identify SD card (CMD0 -> CMD8 -> ACMD41 -> CMD2) so SdDxe CMD3 succeeds
  Status = QcomSdhciIdentifySd (SdPrivate);
  if (EFI_ERROR (Status)) {
    FreePool (SdPrivate);
    return;
  }

  // Self-test: CMD3 -> CMD7 -> CMD13 -> CMD17(0) at 400 kHz, then CMD7(0)
  {
    EFI_SD_MMC_COMMAND_BLOCK            CmdBlk;
    EFI_SD_MMC_STATUS_BLOCK             StsBlk;
    EFI_SD_MMC_PASS_THRU_COMMAND_PACKET Packet;
    UINT8                               Buf[512];
    UINT32                              Rca = 0;

    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 3;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR6;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    if (!EFI_ERROR (QcomSdhciPassThru (&SdPrivate->PassThru, 0, &Packet, NULL))) {
      Rca = StsBlk.Resp0 & 0xFFFF0000U;
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 7;
      CmdBlk.CommandArgument = Rca;
      CmdBlk.CommandType     = SdMmcCommandTypeAc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      Status = QcomSdhciPassThru (&SdPrivate->PassThru, 0, &Packet, NULL);
      DEBUG ((EFI_D_ERROR, "QcomSdhci: SD test CMD7(%x) %r Prs=0x%08x\n", Rca, Status, MmioRead32 (SdPrivate->HcBase + SDHCI_REG_PRESENT_STATE)));

      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 13;
      CmdBlk.CommandArgument = Rca;
      CmdBlk.CommandType     = SdMmcCommandTypeAc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      Status = QcomSdhciPassThru (&SdPrivate->PassThru, 0, &Packet, NULL);
      DEBUG ((EFI_D_ERROR, "QcomSdhci: SD test CMD13 %r sts=0x%08x\n", Status, StsBlk.Resp0));

      ZeroMem (Buf, sizeof (Buf));
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 17;
      CmdBlk.CommandArgument = 0;
      CmdBlk.CommandType     = SdMmcCommandTypeAdtc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      Packet.InDataBuffer    = Buf;
      Packet.InTransferLength = 512;
      Status = QcomSdhciPassThru (&SdPrivate->PassThru, 0, &Packet, NULL);
      DEBUG ((EFI_D_ERROR, "QcomSdhci: SD test CMD17(0) %r sig=%02x%02x\n", Status, Buf[510], Buf[511]));

      // Deselect back to STBY for SdDxe
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 7;
      CmdBlk.CommandArgument = 0;
      CmdBlk.CommandType     = SdMmcCommandTypeBc;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      QcomSdhciPassThru (&SdPrivate->PassThru, 0, &Packet, NULL);
    }
  }

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &SdPrivate->ControllerHandle,
                  &gEfiDevicePathProtocolGuid,
                  &mQcomSdhci2DevicePath,
                  &gEfiSdMmcPassThruProtocolGuid,
                  &SdPrivate->PassThru,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: SD2 install failed: %r\n", Status));
    FreePool (SdPrivate);
  } else {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: SDHCI2 ready Prs=0x%08x\n", MmioRead32 (SdPrivate->HcBase + SDHCI_REG_PRESENT_STATE)));
  }
}

EFI_STATUS
EFIAPI
QcomSdhciEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_STATUS                   Status;
  EFI_MEMORY_REGION_DESCRIPTOR Sdhci1Region;
  QCOM_SDHCI_PRIVATE          *Private;

  Status = LocateMemoryRegionByName ("SDHCI1", &Sdhci1Region);
  if (EFI_ERROR (Status) || Sdhci1Region.Address == 0) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: Failed to locate SDHCI1 region!\n"));
    return EFI_NOT_FOUND;
  }

  Private = AllocateZeroPool (sizeof (QCOM_SDHCI_PRIVATE));
  if (Private == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Private->Signature                   = QCOM_SDHCI_SIGNATURE;
  Private->CoreBase                    = (UINTN)Sdhci1Region.Address;
  Private->HcBase                      = Private->CoreBase + 0x900;
  Private->PassThru.IoAlign            = sizeof (UINT32);
  Private->PassThru.PassThru           = QcomSdhciPassThru;
  Private->PassThru.GetNextSlot        = QcomSdhciGetNextSlot;
  Private->PassThru.BuildDevicePath    = QcomSdhciBuildDevicePath;
  Private->PassThru.GetSlotNumber      = QcomSdhciGetSlotNumber;
  Private->PassThru.ResetDevice        = QcomSdhciResetDevice;

  // Ensure PM8937 L8 (eMMC 2.9V VCC) and SDC1 TLMM pads are active
  SdhciMsmEnsureLdo8On ();

  // Enable GCC SDCC1 AHB + APPS clocks (LK disables them in platform_uninit)
  SdhciMsmEnableClocks (GCC_SDCC1_OFFSET);

  // 1. Reset Qualcomm SDCC Core (MCI_POWER_SW_RST)
  MmioOr32 (Private->CoreBase + MCI_POWER, MCI_POWER_SW_RST);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (Private->CoreBase + MCI_POWER) & MCI_POWER_SW_RST) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }

  // 2. Enable Qualcomm SDHCI Mode (HC_MODE_EN | FF_CLK_SW_RST_DIS)
  MmioWrite32 (Private->CoreBase + MCI_HC_MODE, MCI_HC_MODE_EN | MCI_HC_FF_CLK_SW_RST_DIS);

  // 3. SDHCI SW_RST_ALL
  MmioWrite8 (Private->HcBase + SDHCI_REG_SOFTWARE_RESET, SDHCI_SW_RST_ALL);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead8 (Private->HcBase + SDHCI_REG_SOFTWARE_RESET) & SDHCI_SW_RST_ALL) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }
  SdhciMsmAckPwrIrq (Private->CoreBase);

  // 4. Reset VENDOR_SPEC to POR value (0xA9C clears LK HS400/DLL select-in bits!) + 1.8V IO pad
  MmioWrite32 (Private->HcBase + SDHCI_REG_VENDOR_SPEC, CORE_VENDOR_SPEC_POR_VAL | SDHCI_VENDOR_IO_PAD_SW_EN | SDHCI_VENDOR_IO_PAD_SW_1P8V);

  // Enable SD Bus Power + 1.8V Signaling
  MmioWrite8 (Private->HcBase + SDHCI_REG_POWER_CONTROL, 0x0B); // 1.8V + Bus Power ON
  SdhciMsmAckPwrIrq (Private->CoreBase);
  MmioOr16 (Private->HcBase + SDHCI_REG_HOST_CONTROL2, SDHCI_HC2_1P8V_SIG_EN);
  SdhciMsmAckPwrIrq (Private->CoreBase);
  MicroSecondDelay (2000);

  // 5. Enable Internal Clock & SD Clock
  MmioWrite16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL, SDHCI_CC_INT_CLK_EN);
  for (UINTN i = 0; i < 10000; i++) {
    if (MmioRead16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL) & SDHCI_CC_INT_CLK_STABLE) {
      break;
    }
    MicroSecondDelay (1);
  }
  MmioWrite16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL, SDHCI_CC_INT_CLK_EN | SDHCI_CC_SD_CLK_EN);

  // 6. Enable status bits (polling mode: Signal Enable = 0)
  MmioWrite16 (Private->HcBase + SDHCI_REG_INT_STATUS_EN, 0xFFFF);
  MmioWrite16 (Private->HcBase + SDHCI_REG_ERR_INT_STATUS_EN, 0xFFFF);
  MmioWrite16 (Private->HcBase + SDHCI_REG_INT_SIGNAL_EN, 0x0000);
  MmioWrite8  (Private->HcBase + SDHCI_REG_TIMEOUT_CONTROL, 0x0E);

  DEBUG ((
    EFI_D_WARN,
    "QcomSdhci: Pwr=0x%02x Clk=0x%04x Prs=0x%08x PwrSts=0x%x\n",
    MmioRead8 (Private->HcBase + SDHCI_REG_POWER_CONTROL),
    MmioRead16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL),
    MmioRead32 (Private->HcBase + SDHCI_REG_PRESENT_STATE),
    MmioRead32 (Private->CoreBase + CORE_PWRCTL_STATUS)
    ));

  // Identify eMMC (CMD0 -> CMD1 -> CMD2 -> CMD3 RCA=1) so EmmcDxe can bind
  Status = QcomSdhciIdentifyEmmc (Private);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      EFI_D_ERROR,
      "QcomSdhci: id fail (%r) Prs=0x%x Int=0x%x Err=0x%x\n",
      Status,
      MmioRead32 (Private->HcBase + SDHCI_REG_PRESENT_STATE),
      MmioRead16 (Private->HcBase + SDHCI_REG_INT_STATUS),
      MmioRead16 (Private->HcBase + SDHCI_REG_ERR_INT_STATUS)
      ));
#ifndef MDEPKG_NDEBUG
    MicroSecondDelay (4000000);
#endif
    FreePool (Private);
    return Status;
  }

  // Raise APPS clock to 19.2 MHz (XO bypass) first, then switch eMMC to 8-bit High Speed (50 MHz)
  SdhciMsmSetAppsClockXo (GCC_SDCC1_OFFSET, 0x00000000);
  {
    EFI_SD_MMC_COMMAND_BLOCK            CmdBlk;
    EFI_SD_MMC_STATUS_BLOCK             StsBlk;
    EFI_SD_MMC_PASS_THRU_COMMAND_PACKET Packet;

    // CMD7: SELECT_CARD (RCA=1) -> Transfer state
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 7;
    CmdBlk.CommandArgument = (1 << 16);
    CmdBlk.CommandType     = SdMmcCommandTypeAc;
    CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    if (!EFI_ERROR (QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL))) {
      // CMD6: SWITCH EXT_CSD[183] BUS_WIDTH = 2 (8-bit SDR)
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 6;
      CmdBlk.CommandArgument = 0x03B70200;
      CmdBlk.CommandType     = SdMmcCommandTypeAc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      if (!EFI_ERROR (QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL))) {
        MmioOr8 (Private->HcBase + SDHCI_REG_HOST_CONTROL, BIT5); // 8-bit bus width
      }

      // CMD6: SWITCH EXT_CSD[185] HS_TIMING = 1 (High Speed)
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 6;
      CmdBlk.CommandArgument = 0x03B90100;
      CmdBlk.CommandType     = SdMmcCommandTypeAc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      if (!EFI_ERROR (QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL))) {
        MmioOr8 (Private->HcBase + SDHCI_REG_HOST_CONTROL, BIT2); // High Speed enable
        SdhciMsmSetAppsClockXo (GCC_SDCC1_OFFSET, 0x0000011F);    // GPLL0 / 16 = 50 MHz
      }

      // CMD7: DESELECT_CARD (RCA=0) -> Standby state for EmmcDxe
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 7;
      CmdBlk.CommandArgument = 0;
      CmdBlk.CommandType     = SdMmcCommandTypeBc;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    }
    DEBUG ((EFI_D_ERROR, "QcomSdhci: Ready HC1=0x%02x\n", MmioRead8 (Private->HcBase + SDHCI_REG_HOST_CONTROL)));
  }
#ifndef MDEPKG_NDEBUG
  MicroSecondDelay (2000000);
#endif

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Private->ControllerHandle,
                  &gEfiDevicePathProtocolGuid,
                  &mQcomSdhciDevicePath,
                  &gEfiSdMmcPassThruProtocolGuid,
                  &Private->PassThru,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: InstallMultipleProtocolInterfaces failed: %r\n", Status));
    FreePool (Private);
    return Status;
  }

  // Initialize MicroSD controller (SDC2) if present in memory map
  QcomSdhciInitSd2 ();

  return Status;
}

//
// QcomResetSystemLib.c
// Runtime-safe hardware Shutdown & Reboot for Qualcomm MSM8940 + PM8937 (santoni)
// Uses PM8937 PON_PS_HOLD_RESET_CTL (SPMI PPID 0x008, reg 0x5A/0x5B) + PS_HOLD (0x004AB000)
//

#include <PiDxe.h>
#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/ResetSystemLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeLib.h>

#define QCOM_PS_HOLD_PHYS           0x004AB000ULL
#define SPMI_CHNL_TABLE_PHYS        0x0200F800ULL
#define SPMI_CHNLS_BASE_PHYS        0x02400000ULL
#define SPMI_V2_CHNL_STRIDE         0x8000ULL
#define SPMI_REG_CMD                0x00
#define SPMI_REG_STATUS             0x08
#define SPMI_REG_WDATA0             0x10
#define SPMI_CMD_EXT_WRITEL         (0x00U << 27)

// PM8937 PON (SID=0, Periph=0x08 -> PPID=0x008)
#define PM8937_PON_PPID             0x008U
#define PON_PS_HOLD_RESET_CTL       0x5AU
#define PON_PS_HOLD_RESET_CTL2      0x5BU
#define PON_RESET_CFG_SHUTDOWN      0x04U
#define PON_RESET_CFG_HARD_RESET    0x07U
#define PON_S2_RESET_EN             0x80U

STATIC UINTN     mPsHoldBase = 0;
STATIC UINTN     mPonChBase  = 0;
STATIC EFI_EVENT mVirtualAddressChangeEvent = NULL;

STATIC
VOID
SpmiWriteByteRuntime (
  IN UINTN Base,
  IN UINT8 RegOff,
  IN UINT8 Val
  )
{
  if (Base == 0) {
    return;
  }

  MmioWrite32 (Base + SPMI_REG_WDATA0, (UINT32)Val);
  MmioWrite32 (Base + SPMI_REG_CMD, SPMI_CMD_EXT_WRITEL | (((UINT32)RegOff) << 4));
  for (UINTN i = 0; i < 1000; i++) {
    if ((MmioRead32 (Base + SPMI_REG_STATUS) & BIT0) != 0) {
      break;
    }
    MicroSecondDelay (2);
  }
}

STATIC
VOID
QcomDoPsHoldReset (
  IN UINT8 PonResetCfg
  )
{
  if (mPonChBase != 0) {
    // Disable PS_HOLD reset while reconfiguring reset type
    SpmiWriteByteRuntime (mPonChBase, PON_PS_HOLD_RESET_CTL2, 0x00);
    MicroSecondDelay (1000);
    // Program SHUTDOWN (0x04) or HARD_RESET (0x07)
    SpmiWriteByteRuntime (mPonChBase, PON_PS_HOLD_RESET_CTL, PonResetCfg);
    // Enable PS_HOLD reset
    SpmiWriteByteRuntime (mPonChBase, PON_PS_HOLD_RESET_CTL2, PON_S2_RESET_EN);
    MicroSecondDelay (1000);
  }

  if (mPsHoldBase != 0) {
    MmioWrite32 (mPsHoldBase, 0);
    MemoryFence ();
  }

  CpuDeadLoop ();
}

VOID
EFIAPI
ResetCold (
  VOID
  )
{
  QcomDoPsHoldReset (PON_RESET_CFG_HARD_RESET);
}

VOID
EFIAPI
ResetWarm (
  VOID
  )
{
  QcomDoPsHoldReset (PON_RESET_CFG_HARD_RESET);
}

VOID
EFIAPI
ResetShutdown (
  VOID
  )
{
  QcomDoPsHoldReset (PON_RESET_CFG_SHUTDOWN);
}

VOID
EFIAPI
ResetPlatformSpecific (
  IN UINTN  DataSize,
  IN VOID  *ResetData
  )
{
  QcomDoPsHoldReset (PON_RESET_CFG_HARD_RESET);
}

VOID
EFIAPI
ResetSystem (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID           *ResetData
  )
{
  switch (ResetType) {
    case EfiResetWarm:
      ResetWarm ();
      break;
    case EfiResetCold:
      ResetCold ();
      break;
    case EfiResetShutdown:
      ResetShutdown ();
      break;
    case EfiResetPlatformSpecific:
      ResetPlatformSpecific (DataSize, ResetData);
      break;
    default:
      return;
  }
}

STATIC
VOID
EFIAPI
QcomResetVirtualAddressChange (
  IN EFI_EVENT  Event,
  IN VOID      *Context
  )
{
  if (mPsHoldBase != 0) {
    EfiConvertPointer (0x0, (VOID **)&mPsHoldBase);
  }
  if (mPonChBase != 0) {
    EfiConvertPointer (0x0, (VOID **)&mPonChBase);
  }
}

EFI_STATUS
EFIAPI
QcomResetSystemLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_STATUS Status;

  mPsHoldBase = (UINTN)QCOM_PS_HOLD_PHYS;
  if (gDS != NULL) {
    Status = gDS->SetMemorySpaceAttributes (
                    QCOM_PS_HOLD_PHYS,
                    0x1000,
                    EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "QcomReset: PS_HOLD runtime attr failed: %r\n", Status));
    }

    // Locate PM8937 PON (PPID 0x008) SPMI channel and mark its 4 KB page RUNTIME
    for (UINT32 Ch = 0; Ch < 256; Ch++) {
      UINT32 Ppid = (MmioRead32 ((UINTN)(SPMI_CHNL_TABLE_PHYS + 4U * Ch)) >> 8) & 0xFFFU;
      if (Ppid == PM8937_PON_PPID) {
        EFI_PHYSICAL_ADDRESS PonPhys = SPMI_CHNLS_BASE_PHYS + ((UINT64)Ch * SPMI_V2_CHNL_STRIDE);
        Status = gDS->SetMemorySpaceAttributes (
                        PonPhys,
                        0x1000,
                        EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                        );
        if (!EFI_ERROR (Status)) {
          mPonChBase = (UINTN)PonPhys;
        }
        break;
      }
    }
  }

  gBS->CreateEventEx (
         EVT_NOTIFY_SIGNAL,
         TPL_NOTIFY,
         QcomResetVirtualAddressChange,
         NULL,
         &gEfiEventVirtualAddressChangeGuid,
         &mVirtualAddressChangeEvent
         );

  return EFI_SUCCESS;
}

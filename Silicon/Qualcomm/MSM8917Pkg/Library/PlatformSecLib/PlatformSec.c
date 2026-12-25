#include <Library/BaseLib.h>
#include <Library/IoLib.h>
#include <Library/PcdLib.h>
#include <Library/TimerLib.h>
#include <Library/PlatformSecLib.h>
#include <Library/MemoryMapHelperLib.h>

//
// MSM8917 MDSS MDP5 v1.16 (MDSS_BASE = 0x01A00000, MDP = +0x1000)
//
#define MDP_BASE                    0x01A01000
#define MDP_CTL0_FLUSH              (MDP_BASE + 0x01000 + 0x18)

#define SSPP_SRC0_ADDR              0x14
#define SSPP_SRC_YSTRIDE0           0x24
#define SSPP_SRC_FORMAT             0x30
#define SSPP_SRC_UNPACK_PATTERN     0x34

// 32bpp BGRX8888 (PixelBlueGreenRedReserved8BitPerColor):
// C0=G(0), C1=B(1), C2=R(2), C3=A(3) -> memory bytes [B, G, R, X] = 0x03020001
#define MDP5_FORMAT_BGRX8888        0x000236FF
#define MDP5_UNPACK_BGRX8888        0x03020001

STATIC
VOID
SwitchMdssPipeTo32bpp (VOID)
{
  if (FixedPcdGet8 (PcdFrameBufferColorDepth) != 32) {
    return;
  }

  EFI_MEMORY_REGION_DESCRIPTOR FbRegion;
  if (EFI_ERROR (LocateMemoryRegionByName ("Display Reserved", &FbRegion)) || FbRegion.Address == 0) {
    return;
  }

  UINT32 PipeOffsets[] = { 0x14000, 0x16000, 0x04000, 0x24000 }; // RGB0, RGB1, VIG0, DMA0
  UINT32 FlushBits[]   = { BIT3,    BIT4,    BIT0,    BIT11   };
  UINT32 Stride        = FixedPcdGet32 (PcdFrameBufferWidth) * 4;

  for (UINTN i = 0; i < ARRAY_SIZE (PipeOffsets); i++) {
    UINTN  PipeBase = MDP_BASE + PipeOffsets[i];
    UINT32 SrcAddr  = MmioRead32 (PipeBase + SSPP_SRC0_ADDR);
    if (SrcAddr >= (UINT32)FbRegion.Address && SrcAddr < (UINT32)(FbRegion.Address + FbRegion.Length)) {
      MmioWrite32 (PipeBase + SSPP_SRC0_ADDR,          (UINT32)FbRegion.Address);
      MmioWrite32 (PipeBase + SSPP_SRC_YSTRIDE0,       Stride);
      MmioWrite32 (PipeBase + SSPP_SRC_FORMAT,         MDP5_FORMAT_BGRX8888);
      MmioWrite32 (PipeBase + SSPP_SRC_UNPACK_PATTERN, MDP5_UNPACK_BGRX8888);
      MmioWrite32 (MDP_CTL0_FLUSH,                     FlushBits[i]);
      break;
    }
  }
}

#define GCC_USB_HS_SYSTEM_CBCR      0x01841004
#define GCC_USB_HS_AHB_CBCR         0x01841008
#define GCC_USB_HS_SYSTEM_CMD_RCGR  0x01841010
#define GCC_USB_HS_SYSTEM_CFG_RCGR  0x01841014
#define GCC_USB_HS_PHY_CFG_AHB_CBCR 0x01841030

#define USB_HS_BASE                 0x078DB000
#define USB_HS_USBCMD               (USB_HS_BASE + 0x140)
#define USB_HS_PORTSC               (USB_HS_BASE + 0x184)
#define USB_HS_USBMODE              (USB_HS_BASE + 0x1A8)

STATIC
VOID
InitUsbHsHostMode (VOID)
{
  // Ensure GCC USB_HS clocks are active (GPLL0 / 8 = 100 MHz)
  MmioWrite32 (GCC_USB_HS_SYSTEM_CFG_RCGR, 0x0000010F);
  MmioOr32    (GCC_USB_HS_SYSTEM_CMD_RCGR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_USB_HS_SYSTEM_CMD_RCGR) & BIT0) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_USB_HS_AHB_CBCR,         BIT0);
  MmioOr32 (GCC_USB_HS_PHY_CFG_AHB_CBCR, BIT0);
  MmioOr32 (GCC_USB_HS_SYSTEM_CBCR,      BIT0);

  // Stop & Reset ChipIdea USB_HS controller, then switch to Host Mode (CM=3)
  MmioAnd32 (USB_HS_USBCMD, ~BIT0);
  MmioOr32  (USB_HS_USBCMD, BIT1);
  for (UINTN i = 0; i < 100000; i++) {
    if ((MmioRead32 (USB_HS_USBCMD) & BIT1) == 0) {
      break;
    }
  }

  MmioWrite32 (USB_HS_USBMODE, 0x00000003); // Host Mode
  MmioOr32    (USB_HS_PORTSC,  BIT12);      // Port Power (PP)
}

//
// FocalTech FT5346 Touchscreen & Battery I2C Early Bringup (BLSP1_QUP3 + BLSP2_QUP1 + TLMM)
//
#define GCC_APCS_CLOCK_BRANCH_ENA_VOTE    0x01845004
#define GCC_BLSP1_AHB_CBCR                0x01801008
#define GCC_BLSP1_QUP3_I2C_APPS_CMD_RCGR  0x01804000
#define GCC_BLSP1_QUP3_I2C_APPS_CFG_RCGR  0x01804004
#define GCC_BLSP1_QUP3_I2C_APPS_CBCR      0x01804020

#define GCC_BLSP2_QUP1_I2C_APPS_CBCR      0x0180C008
#define GCC_BLSP2_QUP1_I2C_APPS_CMD_RCGR  0x0180C00C
#define GCC_BLSP2_QUP1_I2C_APPS_CFG_RCGR  0x0180C010

#define TLMM_GPIO_CFG(n)                  (0x01000000 + 0x1000 * (n))
#define TLMM_GPIO_IN_OUT(n)               (0x01000004 + 0x1000 * (n))

STATIC
VOID
InitTouchscreenHardware (VOID)
{
  // 1. Enable GCC clocks for BLSP1 AHB (vote BIT10) + BLSP1 QUP3 I2C APPS (19.2 MHz CXO)
  MmioOr32    (GCC_APCS_CLOCK_BRANCH_ENA_VOTE,   BIT10);
  MmioWrite32 (GCC_BLSP1_QUP3_I2C_APPS_CFG_RCGR, 0x00000001);
  MmioOr32    (GCC_BLSP1_QUP3_I2C_APPS_CMD_RCGR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_BLSP1_QUP3_I2C_APPS_CMD_RCGR) & BIT0) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_BLSP1_QUP3_I2C_APPS_CBCR, BIT0);

  // 2. Enable GCC clocks for BLSP2 AHB (vote BIT20) + BLSP2 QUP1 I2C APPS (for BATT @ 0x07AF5000)
  MmioOr32    (GCC_APCS_CLOCK_BRANCH_ENA_VOTE,   BIT20);
  MmioWrite32 (GCC_BLSP2_QUP1_I2C_APPS_CFG_RCGR, 0x00000001);
  MmioOr32    (GCC_BLSP2_QUP1_I2C_APPS_CMD_RCGR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_BLSP2_QUP1_I2C_APPS_CMD_RCGR) & BIT0) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_BLSP2_QUP1_I2C_APPS_CBCR, BIT0);

  // 3. Configure TLMM Pinmux:
  //    - GPIO 10 & 11: Function 3 (blsp_i2c3), 2 mA, No-Pull (0x0C)
  //    - GPIO 18 & 19: Function 3 (blsp_i2c5), 2 mA, No-Pull (0x0C)
  //    - GPIO 65 (Touch INT): Function 0 (gpio), Input, Pull-Up (0x03)
  //    - GPIO 64 (Touch RST): Function 0 (gpio), Output Enable (0x200), High (BIT1)
  MmioWrite32 (TLMM_GPIO_CFG (10),    0x0000000C);
  MmioWrite32 (TLMM_GPIO_CFG (11),    0x0000000C);
  MmioWrite32 (TLMM_GPIO_CFG (18),    0x0000000C);
  MmioWrite32 (TLMM_GPIO_CFG (19),    0x0000000C);
  MmioWrite32 (TLMM_GPIO_CFG (65),    0x00000003);
  MmioWrite32 (TLMM_GPIO_CFG (64),    0x00000200);
  MmioWrite32 (TLMM_GPIO_IN_OUT (64), BIT1);
}

#define APCS_C1_CMD_RCGR                  0x0B011050
#define APCS_C1_CFG_RCGR                  0x0B011054
#define APCS_PLL1_BASE                    0x0B016000
#define APCS_C0_CMD_RCGR                  0x0B111050
#define APCS_C0_CFG_RCGR                  0x0B111054
#define APCS_PLL0_BASE                    0x0B116000

// Qualcomm SR2 A53 PLL register offsets (MSM8937 / MSM8940)
#define A53_PLL_MODE                      0x00
#define A53_PLL_L_VAL                     0x04
#define A53_PLL_M_VAL                     0x08
#define A53_PLL_N_VAL                     0x0C
#define A53_PLL_USER_CTL                  0x10
#define A53_PLL_CONFIG_CTL                0x14
#define A53_PLL_STATUS                    0x18
#define A53_PLL_TEST_CTL                  0x1C

#define A53_PLL_MODE_OUTCTRL              BIT0
#define A53_PLL_MODE_BYPASSNL             BIT1
#define A53_PLL_MODE_RESET_N              BIT2
#define A53_PLL_MODE_LOCK_DET             BIT31
#define A53_PLL_STATUS_LOCK_DET           BIT16

STATIC
VOID
SwitchApcsRcg (
  IN UINTN  CmdRcgr,
  IN UINT32 CfgVal)
{
  MmioWrite32 (CmdRcgr + 4, CfgVal);
  MmioOr32    (CmdRcgr,     BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (CmdRcgr) & BIT0) == 0) {
      break;
    }
  }
}

STATIC
VOID
EnableA53PllAndSwitch (
  IN UINTN  PllBase,
  IN UINTN  CmdRcgr,
  IN UINT32 SafeGpll0Cfg,
  IN UINT32 LVal)
{
  // Park RCG on safe 800 MHz GPLL0 before touching PLL
  SwitchApcsRcg (CmdRcgr, SafeGpll0Cfg);

  // Power down SR2 PLL cleanly
  MmioWrite32 (PllBase + A53_PLL_MODE,       0x00000000);
  MicroSecondDelay (5);

  // Program SR2 PLL for LVal * 19.2 MHz (L=57 -> 1094.4 MHz)
  MmioWrite32 (PllBase + A53_PLL_L_VAL,      LVal);
  MmioWrite32 (PllBase + A53_PLL_M_VAL,      0x00000000);
  MmioWrite32 (PllBase + A53_PLL_N_VAL,      0x00000001);
  MmioWrite32 (PllBase + A53_PLL_CONFIG_CTL, 0x4001055B);
  MmioWrite32 (PllBase + A53_PLL_TEST_CTL,   0x00000000);
  MmioWrite32 (PllBase + A53_PLL_USER_CTL,   0x0000000F); // LVMAIN + LVAUX + LVAUX2 + LVEARLY, post-div 1

  // Enable sequence: BYPASSNL -> 5us -> RESET_N -> wait lock -> OUTCTRL
  MmioWrite32 (PllBase + A53_PLL_MODE, A53_PLL_MODE_BYPASSNL);
  MicroSecondDelay (5);
  MmioWrite32 (PllBase + A53_PLL_MODE, A53_PLL_MODE_BYPASSNL | A53_PLL_MODE_RESET_N);

  BOOLEAN Locked = FALSE;
  for (UINTN i = 0; i < 500; i++) {
    if ((MmioRead32 (PllBase + A53_PLL_MODE) & A53_PLL_MODE_LOCK_DET) ||
        (MmioRead32 (PllBase + A53_PLL_STATUS) & A53_PLL_STATUS_LOCK_DET)) {
      Locked = TRUE;
      break;
    }
    MicroSecondDelay (10);
  }

  if (!Locked) {
    return; // Stay safely on 800 MHz GPLL0
  }

  MmioOr32 (PllBase + A53_PLL_MODE, A53_PLL_MODE_OUTCTRL);
  MicroSecondDelay (5);

  // Switch RCG to APCS_PLL (SRC_SEL = 5, HID_DIV = 1 -> 0x501)
  SwitchApcsRcg (CmdRcgr, 0x00000501);
}

STATIC
VOID
InitClusterClocks (VOID)
{
  EFI_MEMORY_REGION_DESCRIPTOR ApcsC0Region;
  if (EFI_ERROR (LocateMemoryRegionByName ("APCS_C0", &ApcsC0Region)) || ApcsC0Region.Address == 0) {
    return;
  }

  UINT32 C1Cfg = MmioRead32 (APCS_C1_CFG_RCGR);
  UINT32 SafeCfg = ((C1Cfg & 0x700) != 0) ? C1Cfg : 0x00000401;

  // Raise both clusters safely to 1094.4 MHz (L = 57 * 19.2 MHz, nominal boot voltage)
  EnableA53PllAndSwitch (APCS_PLL0_BASE, APCS_C0_CMD_RCGR, SafeCfg, 57);
  EnableA53PllAndSwitch (APCS_PLL1_BASE, APCS_C1_CMD_RCGR, SafeCfg, 57);
}

VOID
PlatformInitialize (VOID)
{
  SwitchMdssPipeTo32bpp ();
  InitUsbHsHostMode ();
  InitTouchscreenHardware ();
  InitClusterClocks ();
}

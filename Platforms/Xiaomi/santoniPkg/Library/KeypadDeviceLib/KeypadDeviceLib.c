#include <Uefi.h>

#include <Library/BaseMemoryLib.h>
#include <Library/BitmapLib.h>
#include <Library/KeypadDeviceLib.h>
#include <Library/TimerLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>

//
// MSM8940 TLMM Base & Volume Up GPIO (GPIO 91 / 0x5B, active low)
//
#define TLMM_BASE            0x01000000
#define TLMM_GPIO_IN_OUT(n)  (TLMM_BASE + 0x1000 * (n) + 0x04)
#define SANTONI_GPIO_VOL_UP     91

//
// Qualcomm SPMI PMIC Arbiter v2 (MSM8917 + PM8937 PON @ 0x800)
//
#define SPMI_CORE_BASE       0x0200F000
#define SPMI_CHNL_TABLE(i)   (SPMI_CORE_BASE + 0x800 + 4 * (i))
#define SPMI_MAX_CHANNELS    256
#define SPMI_OBSRVR_BASE     0x02C00000
#define SPMI_OBSRVR_CHNL(c)  (SPMI_OBSRVR_BASE + 0x8000 * (c))
#define SPMI_REG_CMD         0x00
#define SPMI_REG_CONFIG      0x04
#define SPMI_REG_STATUS      0x08
#define SPMI_REG_RDATA0      0x18

#define SPMI_CMD_EXT_READL   0x01
#define PM8937_PON_PPID      0x008   // SID=0, Periph=0x08 (0x800)
#define PM8937_PON_INT_RT_STS 0x10   // 0x810: BIT0=KPDPWR_ON, BIT1=RESIN_ON

typedef struct {
  KEY_CONTEXT EfiKeyContext;
} KEY_CONTEXT_PRIVATE;

UINTN gBitmapScanCodes[BITMAP_NUM_WORDS(0x18)]    = {0};
UINTN gBitmapUnicodeChars[BITMAP_NUM_WORDS(0x7f)] = {0};

EFI_KEY_DATA gKeyDataPowerDown      = {.Key = {.ScanCode = SCAN_RIGHT,}};
EFI_KEY_DATA gKeyDataPowerUp        = {.Key = {.ScanCode = SCAN_LEFT,}};
EFI_KEY_DATA gKeyDataPowerLongpress = {.Key = {.ScanCode = SCAN_ESC,}};

#define MS2NS(ms) (((UINT64)(ms)) * 1000000ULL)

STATIC INT32 mPonSpmiChannel = -1;

STATIC
INT32
SpmiFindPonChannel (VOID)
{
  for (UINT32 Ch = 0; Ch < SPMI_MAX_CHANNELS; Ch++) {
    UINT32 Val  = MmioRead32 (SPMI_CHNL_TABLE (Ch));
    UINT32 Ppid = (Val >> 8) & 0xFFF;
    if (Ppid == PM8937_PON_PPID) {
      return (INT32)Ch;
    }
  }
  return -1;
}

STATIC
UINT8
SpmiReadPonRtSts (VOID)
{
  if (mPonSpmiChannel < 0) {
    return 0;
  }

  UINTN ChBase = SPMI_OBSRVR_CHNL ((UINT32)mPonSpmiChannel);
  UINT32 Cmd   = ((UINT32)SPMI_CMD_EXT_READL << 27) | ((UINT32)PM8937_PON_INT_RT_STS << 4);
  MmioWrite32 (ChBase + SPMI_REG_CMD, Cmd);

  for (UINTN Retry = 0; Retry < 1000; Retry++) {
    UINT32 Status = MmioRead32 (ChBase + SPMI_REG_STATUS);
    if (Status & BIT0) {
      if (Status & (BIT1 | BIT2 | BIT3)) {
        return 0;
      }
      return (UINT8)(MmioRead32 (ChBase + SPMI_REG_RDATA0) & 0xFF);
    }
    MicroSecondDelay (1);
  }

  return 0;
}

STATIC
inline
VOID
KeySetState (
  UINT16  ScanCode,
  CHAR16  UnicodeChar,
  BOOLEAN Value)
{
  if (ScanCode && ScanCode < 0x18) {
    if (Value) {
      BitmapSet(gBitmapScanCodes, ScanCode);
    } else {
      BitmapClear(gBitmapScanCodes, ScanCode);
    }
  }

  if (UnicodeChar && UnicodeChar < 0x7f) {
    if (Value) {
      BitmapSet(gBitmapUnicodeChars, UnicodeChar);
    } else {
      BitmapClear(gBitmapUnicodeChars, UnicodeChar);
    }
  }
}

STATIC
inline
BOOLEAN
KeyGetState (
  UINT16 ScanCode,
  CHAR16 UnicodeChar)
{
  if (ScanCode && ScanCode < 0x18) {
    if (!BitmapTest(gBitmapScanCodes, ScanCode)) {
      return FALSE;
    }
  }

  if (UnicodeChar && UnicodeChar < 0x7f) {
    if (!BitmapTest(gBitmapUnicodeChars, UnicodeChar)) {
      return FALSE;
    }
  }

  return TRUE;
}

STATIC
inline
VOID
LibKeyInitializeKeyContext (KEY_CONTEXT *Context)
{
  SetMem(&Context->KeyData, sizeof(Context->KeyData), 0);

  Context->Time      = 0;
  Context->State     = KEYSTATE_RELEASED;
  Context->Repeat    = FALSE;
  Context->Longpress = FALSE;
}

STATIC
inline
VOID
LibKeyUpdateKeyStatus (
  KEY_CONTEXT       *Context,
  KEYPAD_RETURN_API *KeypadReturnApi,
  BOOLEAN            IsPressed,
  UINT64             Delta)
{
  KeySetState (Context->KeyData.Key.ScanCode, Context->KeyData.Key.UnicodeChar, IsPressed);

  Context->Time += Delta;

  switch (Context->State) {
    case KEYSTATE_RELEASED:
      if (IsPressed) {
        Context->Time  = 0;
        Context->State = KEYSTATE_PRESSED;
      }
      break;

    case KEYSTATE_PRESSED:
      if (IsPressed) {
        if (Context->Repeat && Context->Time >= MS2NS(100)) {
          KeypadReturnApi->PushEfikeyBufTail (KeypadReturnApi, &Context->KeyData);
          Context->Time   = 0;
          Context->Repeat = TRUE;
        } else if (!Context->Longpress && Context->Time >= MS2NS(500)) {
          if (Context->KeyData.Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
            if (KeyGetState (SCAN_DOWN, 0)) {
              KeypadReturnApi->PushEfikeyBufTail (KeypadReturnApi, &gKeyDataPowerDown);
            } else if (KeyGetState (SCAN_UP, 0)) {
              KeypadReturnApi->PushEfikeyBufTail (KeypadReturnApi, &gKeyDataPowerUp);
            } else {
              KeypadReturnApi->PushEfikeyBufTail (KeypadReturnApi, &gKeyDataPowerLongpress);
            }
          } else if (!KeyGetState (0, CHAR_CARRIAGE_RETURN)) {
            KeypadReturnApi->PushEfikeyBufTail (KeypadReturnApi, &Context->KeyData);
            Context->Time   = 0;
            Context->Repeat = TRUE;
          }
          Context->Longpress = TRUE;
        }
      } else {
        if (!Context->Longpress) {
          KeypadReturnApi->PushEfikeyBufTail (KeypadReturnApi, &Context->KeyData);
          Context->State = KEYSTATE_LONGPRESS_RELEASE;
        } else if (Context->Time >= MS2NS(10)) {
          Context->Time      = 0;
          Context->Repeat    = FALSE;
          Context->Longpress = FALSE;
          Context->State     = KEYSTATE_RELEASED;
        }
      }
      break;

    case KEYSTATE_LONGPRESS_RELEASE:
      Context->Time      = 0;
      Context->Repeat    = FALSE;
      Context->Longpress = FALSE;
      Context->State     = KEYSTATE_RELEASED;
      break;

    default:
      ASSERT(FALSE);
      break;
  }
}

STATIC KEY_CONTEXT_PRIVATE KeyContextVolumeUp;
STATIC KEY_CONTEXT_PRIVATE KeyContextVolumeDown;
STATIC KEY_CONTEXT_PRIVATE KeyContextPower;

RETURN_STATUS
EFIAPI
KeypadDeviceConstructor ()
{
  mPonSpmiChannel = SpmiFindPonChannel ();
  return RETURN_SUCCESS;
}

EFI_STATUS
EFIAPI
KeypadDeviceReset (KEYPAD_DEVICE_PROTOCOL *This)
{
  LibKeyInitializeKeyContext(&KeyContextVolumeUp.EfiKeyContext);
  KeyContextVolumeUp.EfiKeyContext.KeyData.Key.ScanCode = SCAN_UP;

  LibKeyInitializeKeyContext(&KeyContextVolumeDown.EfiKeyContext);
  KeyContextVolumeDown.EfiKeyContext.KeyData.Key.ScanCode = SCAN_DOWN;

  LibKeyInitializeKeyContext(&KeyContextPower.EfiKeyContext);
  KeyContextPower.EfiKeyContext.KeyData.Key.UnicodeChar = CHAR_CARRIAGE_RETURN;

  return EFI_SUCCESS;
}

EFI_STATUS
KeypadDeviceGetKeys (
  KEYPAD_DEVICE_PROTOCOL *This,
  KEYPAD_RETURN_API      *KeypadReturnApi,
  UINT64                  Delta)
{
  // Volume Up: TLMM GPIO 91 (active low)
  BOOLEAN VolUpPressed = ((MmioRead32 (TLMM_GPIO_IN_OUT (SANTONI_GPIO_VOL_UP)) & BIT0) == 0);

  // Volume Down & Power: PM8937 PON INT_RT_STS via SPMI
  UINT8   PonSts         = SpmiReadPonRtSts ();
  BOOLEAN PowerPressed   = ((PonSts & BIT0) != 0);
  BOOLEAN VolDownPressed = ((PonSts & BIT1) != 0);

  LibKeyUpdateKeyStatus (&KeyContextVolumeUp.EfiKeyContext,   KeypadReturnApi, VolUpPressed,   Delta);
  LibKeyUpdateKeyStatus (&KeyContextVolumeDown.EfiKeyContext, KeypadReturnApi, VolDownPressed, Delta);
  LibKeyUpdateKeyStatus (&KeyContextPower.EfiKeyContext,      KeypadReturnApi, PowerPressed,   Delta);

  return EFI_SUCCESS;
}

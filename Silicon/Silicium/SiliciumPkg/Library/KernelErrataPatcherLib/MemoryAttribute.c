/**
  Based on https://github.com/SamuelTulach/rainbow

  Copyright (c) 2021 Samuel Tulach
  Copyright (c) 2022-2023 DuoWoA authors
  Copyright (c) 2026 Project Silicium

  SPDX-License-Identifier: MIT
**/

#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Protocol/MemoryAttribute.h>

//
// Global Variables
//
STATIC EFI_MEMORY_ATTRIBUTE_PROTOCOL *mMemoryAttributeProtocol;

//
// Winload Memory
//
extern EFI_PHYSICAL_ADDRESS mWinloadBase;
extern EFI_PHYSICAL_ADDRESS mWinloadEnd;

EFI_STATUS
SetWinloadProtection (IN BOOLEAN Enable)
{
  // Verify Memory Attribute Protocol
  if (mMemoryAttributeProtocol == NULL) {
    return EFI_SUCCESS;
  }

  // Verify Winload Memory Range
  if (mWinloadBase == 0 || mWinloadEnd == 0) {
    return EFI_INVALID_PARAMETER;
  }

  // Set Memory Length
  UINTN WinloadLength = ALIGN_VALUE ((mWinloadEnd - mWinloadBase), EFI_PAGE_SIZE);

  // Set / Clear Read-Only Memory Attribute
  return Enable ? mMemoryAttributeProtocol->SetMemoryAttributes   (mMemoryAttributeProtocol, mWinloadBase, WinloadLength, EFI_MEMORY_RO)
                : mMemoryAttributeProtocol->ClearMemoryAttributes (mMemoryAttributeProtocol, mWinloadBase, WinloadLength, EFI_MEMORY_RO);
}

STATIC EFI_SET_MEMORY_ATTRIBUTES   mOrigSetMemAttr   = NULL;
STATIC EFI_CLEAR_MEMORY_ATTRIBUTES mOrigClearMemAttr = NULL;

STATIC
EFI_STATUS
EFIAPI
KepSetMemAttrHook (
  IN EFI_MEMORY_ATTRIBUTE_PROTOCOL *This,
  IN EFI_PHYSICAL_ADDRESS           BaseAddress,
  IN UINT64                         Length,
  IN UINT64                         Attributes)
{
  if (mWinloadBase != 0) {
    DEBUG ((EFI_D_WARN, "[KEP] SetAttr 0x%lx+0x%lx A=0x%lx\n", BaseAddress, Length, Attributes));
  }
  return mOrigSetMemAttr (This, BaseAddress, Length, Attributes);
}

STATIC
EFI_STATUS
EFIAPI
KepClearMemAttrHook (
  IN EFI_MEMORY_ATTRIBUTE_PROTOCOL *This,
  IN EFI_PHYSICAL_ADDRESS           BaseAddress,
  IN UINT64                         Length,
  IN UINT64                         Attributes)
{
  if (mWinloadBase != 0) {
    DEBUG ((EFI_D_WARN, "[KEP] ClrAttr 0x%lx+0x%lx A=0x%lx\n", BaseAddress, Length, Attributes));
  }
  return mOrigClearMemAttr (This, BaseAddress, Length, Attributes);
}

EFI_STATUS
LocateMemoryAttributeProtocol (VOID)
{
  // Locate Memory Attribute Protocol
  gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID *)&mMemoryAttributeProtocol);
  if (mMemoryAttributeProtocol != NULL) {
    mOrigSetMemAttr                               = mMemoryAttributeProtocol->SetMemoryAttributes;
    mOrigClearMemAttr                             = mMemoryAttributeProtocol->ClearMemoryAttributes;
    mMemoryAttributeProtocol->SetMemoryAttributes   = KepSetMemAttrHook;
    mMemoryAttributeProtocol->ClearMemoryAttributes = KepClearMemAttrHook;
  }

  return EFI_SUCCESS;
}

/**
  Based on https://github.com/SamuelTulach/rainbow

  Copyright (c) 2021 Samuel Tulach
  Copyright (c) 2022-2023 DuoWoA authors
  Copyright (c) 2026 Project Silicium

  SPDX-License-Identifier: MIT
**/

#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/ErrataPatchesLib.h>
#include <Library/PerformanceLib.h>

#include "KernelErrataPatcherLib.h"

//
// gBS Function Backups
//
STATIC EFI_ALLOCATE_PAGES     mOrigAllocatePages    = NULL;
STATIC EFI_EXIT_BOOT_SERVICES mOrigExitBootServices = NULL;
STATIC EFI_GET_MEMORY_MAP     mOrigGetMemoryMap     = NULL;
STATIC EFI_FREE_PAGES         mOrigFreePages        = NULL;
STATIC EFI_LOCATE_PROTOCOL    mOrigLocateProtocol   = NULL;

//
// Winload Memory
//
extern EFI_PHYSICAL_ADDRESS mWinloadBase;
extern EFI_PHYSICAL_ADDRESS mWinloadEnd;

STATIC
BOOLEAN
KepParseAllocatedMemory (
  IN EFI_PHYSICAL_ADDRESS Base,
  IN UINTN                Pages,
  IN EFI_MEMORY_TYPE      MemoryType)
{
  // Set Default Loader Range Details
  STATIC EFI_PHYSICAL_ADDRESS LoaderBase[MAX_LOADER_RANGES] = {0};
  STATIC EFI_PHYSICAL_ADDRESS LoaderEnd[MAX_LOADER_RANGES]  = {0};
  STATIC UINT8                LoaderCount                   = 0;

  // Save Memory Allocation
  if (MemoryType == EfiLoaderCode && LoaderCount < MAX_LOADER_RANGES) {
    LoaderBase[LoaderCount] = Base;
    LoaderEnd[LoaderCount]  = Base + EFI_PAGES_TO_SIZE (Pages);
    LoaderCount++;
  }

  // Go thru Saved Memory Allocations
  for (UINT8 i = 0; i < LoaderCount; i++) {
    // Check for Winload Memory
    if (IsWinloadMemory (LoaderBase[i], LoaderEnd[i])) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC UINTN mPostWinloadAllocCount = 0;
STATIC UINTN mTrace76Count          = 0;

STATIC
EFI_STATUS
EFIAPI
KepGetMemoryMapHook (
  IN OUT UINTN                 *MemoryMapSize,
  OUT    EFI_MEMORY_DESCRIPTOR *MemoryMap,
  OUT    UINTN                 *MapKey,
  OUT    UINTN                 *DescriptorSize,
  OUT    UINT32                *DescriptorVersion)
{
  EFI_STATUS Status = mOrigGetMemoryMap (MemoryMapSize, MemoryMap, MapKey, DescriptorSize, DescriptorVersion);
  if (mPostWinloadAllocCount >= 76 && mTrace76Count < 20) {
    mTrace76Count++;
    DEBUG ((EFI_D_WARN, "[KEP] GetMemMap %r sz=%u\n", Status, (UINT32)((MemoryMapSize != NULL) ? *MemoryMapSize : 0)));
  }
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
KepFreePagesHook (
  IN EFI_PHYSICAL_ADDRESS Memory,
  IN UINTN                Pages)
{
  if (mPostWinloadAllocCount >= 76 && mTrace76Count < 20) {
    mTrace76Count++;
    DEBUG ((EFI_D_WARN, "[KEP] Free 0x%lx P=%u\n", (UINT64)Memory, (UINT32)Pages));
  }
  return mOrigFreePages (Memory, Pages);
}

STATIC
EFI_STATUS
EFIAPI
KepLocateProtocolHook (
  IN  EFI_GUID *Protocol,
  IN  VOID     *Registration OPTIONAL,
  OUT VOID    **Interface)
{
  EFI_STATUS Status = mOrigLocateProtocol (Protocol, Registration, Interface);
  if (mPostWinloadAllocCount >= 76 && mTrace76Count < 20) {
    mTrace76Count++;
    DEBUG ((EFI_D_WARN, "[KEP] LocProto %g %r\n", Protocol, Status));
  }
  return Status;
}

EFI_STATUS
EFIAPI
KepPostWinloadAllocatePagesHook (
  IN     EFI_ALLOCATE_TYPE     Type,
  IN     EFI_MEMORY_TYPE       MemoryType,
  IN     UINTN                 Pages,
  IN OUT EFI_PHYSICAL_ADDRESS *Memory)
{
  EFI_STATUS Status = mOrigAllocatePages (Type, MemoryType, Pages, Memory);
  mPostWinloadAllocCount++;
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "[KEP] Alloc#%u FAIL %r T=%u M=%u P=%u A=0x%lx\n",
            (UINT32)mPostWinloadAllocCount, Status, (UINT32)Type, (UINT32)MemoryType, (UINT32)Pages,
            (UINT64)((Memory != NULL) ? *Memory : 0)));
  } else if (mPostWinloadAllocCount >= 70 && mPostWinloadAllocCount <= 105) {
    DEBUG ((EFI_D_WARN, "[KEP] A#%u M=%u P=%u 0x%lx\n",
            (UINT32)mPostWinloadAllocCount, (UINT32)MemoryType, (UINT32)Pages,
            (UINT64)((Memory != NULL) ? *Memory : 0)));
  } else if (mPostWinloadAllocCount == 1 || mPostWinloadAllocCount == 50 || (mPostWinloadAllocCount % 50) == 0) {
    DEBUG ((EFI_D_WARN, "[KEP] Alloc#%u ok\n", (UINT32)mPostWinloadAllocCount));
  }
  return Status;
}

EFI_STATUS
EFIAPI
KepAllocatePagesHook (
  IN     EFI_ALLOCATE_TYPE     Type,
  IN     EFI_MEMORY_TYPE       MemoryType,
  IN     UINTN                 Pages,
  IN OUT EFI_PHYSICAL_ADDRESS *Memory)
{
  EFI_STATUS Status;

  // Allocate Specified Pages
  Status = mOrigAllocatePages (Type, MemoryType, Pages, Memory);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // Parse Allocated Memory
  if (!KepParseAllocatedMemory ((EFI_PHYSICAL_ADDRESS)(*Memory), Pages, MemoryType)) {
    return EFI_SUCCESS;
  }

  // Switch BootServices to lightweight post-winload diagnostic hooks
  mOrigGetMemoryMap    = gBS->GetMemoryMap;
  mOrigFreePages       = gBS->FreePages;
  mOrigLocateProtocol  = gBS->LocateProtocol;
  gBS->AllocatePages   = KepPostWinloadAllocatePagesHook;
  gBS->GetMemoryMap    = KepGetMemoryMapHook;
  gBS->FreePages       = KepFreePagesHook;
  gBS->LocateProtocol  = KepLocateProtocolHook;

  // Calculate new CRC32
  gBS->Hdr.CRC32 = 0;
  gBS->CalculateCrc32 (gBS, sizeof (EFI_BOOT_SERVICES), &gBS->Hdr.CRC32);

  // Show Winload .text Memory Range
  DEBUG ((EFI_D_WARN, "[KEP] Winload .text Memory Range = 0x%p - 0x%p\n", mWinloadBase, mWinloadEnd));

  // Unprotect Winload .text Section
  Status = SetWinloadProtection (FALSE);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "[KEP] Failed to Unprotect Winload .text Section! Status = %r\n", Status));
    return EFI_SUCCESS;
  }

  // Apply Platform Specific Patches
  ApplyPlatformErrataPatches (mWinloadBase, mWinloadEnd);

  // Reprotect Winload .text Section
  Status = SetWinloadProtection (TRUE);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "[KEP] Failed to Reprotect Winload .text Section! Status = %r\n", Status));
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
KepExitBootServicesHook (
  IN EFI_HANDLE ImageHandle,
  IN UINTN      MapKey)
{
  EFI_STATUS  Status;
  UINT8      *ShellCode;
  UINTN       ShellCodeSize;

  // Restore Original BootServices
  gBS->AllocatePages    = mOrigAllocatePages;
  if (mOrigGetMemoryMap != NULL) {
    gBS->GetMemoryMap   = mOrigGetMemoryMap;
  }
  if (mOrigFreePages != NULL) {
    gBS->FreePages      = mOrigFreePages;
  }
  if (mOrigLocateProtocol != NULL) {
    gBS->LocateProtocol = mOrigLocateProtocol;
  }
  gBS->ExitBootServices = mOrigExitBootServices;

  // Calculate new CRC32
  gBS->Hdr.CRC32 = 0;
  gBS->CalculateCrc32 (gBS, sizeof (EFI_BOOT_SERVICES), &gBS->Hdr.CRC32);

  DEBUG ((EFI_D_WARN, "[KEP] ExitBootServices (Allocs=%u)\n", (UINT32)mPostWinloadAllocCount));

  // Verify Winload Memory Range
  if (mWinloadBase == 0 || mWinloadEnd == 0) {
    goto exit;
  }

  // Get Platform Shell Code
  GetPlatformShellCode (&ShellCode, &ShellCodeSize);
  if (ShellCode == NULL || ShellCodeSize == 0) {
    goto exit;
  }

  // Unprotect Winload .text Section
  Status = SetWinloadProtection (FALSE);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "[KEP] Failed to Unprotect Winload .text Section! Status = %r\n", Status));
    goto exit;
  }

  // Re-apply platform errata patches in case AllocatePages matched stale RAM before winload was copied
  ApplyPlatformErrataPatches (mWinloadBase, mWinloadEnd);

  // Patch Transfer to Kernel
  PatchWinloadTransferToKernel (ShellCode, ShellCodeSize);

  // Reprotect Winload .text Section
  Status = SetWinloadProtection (TRUE);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "[KEP] Failed to Reprotect Winload .text Section! Status = %r\n", Status));
  }

exit:
  // Call Original EBS
  return gBS->ExitBootServices (ImageHandle, MapKey);
}

VOID
EFIAPI
ReadyToBootHandler (
  IN EFI_EVENT  Event,
  IN VOID      *Context)
{
  // Save Original gBS Functions
  mOrigExitBootServices = gBS->ExitBootServices;
  mOrigAllocatePages    = gBS->AllocatePages;

  // Hook into gBS
  gBS->AllocatePages    = KepAllocatePagesHook;
  gBS->ExitBootServices = KepExitBootServicesHook;

  // Calculate new CRC32
  gBS->Hdr.CRC32 = 0;
  gBS->CalculateCrc32 (gBS, sizeof (EFI_BOOT_SERVICES), &gBS->Hdr.CRC32);

  // Close Event
  gBS->CloseEvent (Event);
}

EFI_STATUS
EFIAPI
KernelErrataPatcherLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Status;
  EFI_EVENT  ReadyToBootEvent;

  // Create Ready To Boot Event
  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ReadyToBootHandler, NULL, &gEfiEventReadyToBootGuid, &ReadyToBootEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "%a: Failed to Create Ready To Boot Event! Status = %r\n", __FUNCTION__, Status));
    return EFI_SUCCESS;
  }

  // Locate Memory Attribute Protocol
  return LocateMemoryAttributeProtocol ();
}

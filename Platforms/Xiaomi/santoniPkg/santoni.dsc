##
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME                  = santoni
  PLATFORM_GUID                  = B1D7C0A4-2F5E-4C39-8E61-7A9D3F0C5E12
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/santoniPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = santoniPkg/santoni.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

!include MSM8917Pkg/MSM8917Pkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # DDR Memory (3 GB variant: 0x20000000 - 0xDFFFFFFF)
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x20000000

  #
  # UEFI Stack
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0x92200000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Xiaomi"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Redmi 4X"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"santoni"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"Redmi_4X_santoni"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"Redmi 4X"

  #
  # Simple Frame Buffer (720x1280 @ 32-bit BGRX8888)
  #
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|720
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|1280
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

  #
  # ACPI
  #
  gEfiMdeModulePkgTokenSpaceGuid.PcdAcpiDefaultOemTableId|0x2030343938575351          # "QSW8940 "
  gEfiMdeModulePkgTokenSpaceGuid.PcdAcpiDefaultOemRevision|0x8940

  #
  # CPU (MSM8940: 8x Cortex-A53, two Clusters)
  #
  gArmPlatformTokenSpaceGuid.PcdCoreCount|8
  gArmPlatformTokenSpaceGuid.PcdClusterCount|2
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosProcessorModel|"Snapdragon (TM) 435 @ 1.40 GHz"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosProcessorPartNumber|"MSM8940"

[BuildOptions]
  # santoni has no BQ25601 charger (it uses the PMI8950), so never poke it
  *_*_AARCH64_CC_FLAGS = -D QCOM_NO_BQ25601

[LibraryClasses]
  #
  # Memory Libraries
  #
  MemoryMapLib|santoniPkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # Input Libraries
  #
  KeypadDeviceLib|santoniPkg/Library/KeypadDeviceLib/KeypadDeviceLib.inf

  #
  # Hardware Reset / Shutdown (PM8937 PON + PS_HOLD)
  #
  HwResetSystemLib|santoniPkg/Library/QcomResetSystemLib/QcomResetSystemLib.inf
  ResetSystemLib|santoniPkg/Library/QcomResetSystemLib/QcomResetSystemLib.inf

[Components]
  #
  # ACPI Tables
  #
  santoniPkg/AcpiTables/AcpiTables.inf

  #
  # Input
  #
  SiliciumPkg/Drivers/KeypadDxe/KeypadDxe.inf
  SiliciumPkg/Drivers/KeypadDeviceDxe/KeypadDeviceDxe.inf

  #
  # WCNSS (Pronto / WCN3620) PIL Firmware Loader for Bluetooth
  #
  santoniPkg/Drivers/WcnssBootDxe/WcnssBootDxe.inf

##
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME                  = a50s
  PLATFORM_GUID                  = 9611A507-507F-4A50-9611-A507F5E96110
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/a50sPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = a50sPkg/a50s.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

!include S5E9611Pkg/S5E9611Pkg.dsc.inc

[PcdsFixedAtBuild]
  # DDR Memory
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  # UEFI Stack (placed safely above EL2 0x87000000 & sec_debug 0x91202000)
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0x92200000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  # SMBIOS
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Samsung"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Galaxy A50s"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"a50s"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"Galaxy_A50s_a50s"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"Galaxy A50s"

  # Simple Frame Buffer (1080x2340 @ 0xCA000000)
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1080
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2340
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

[LibraryClasses]
  MemoryMapLib|a50sPkg/Library/MemoryMapLib/MemoryMapLib.inf
  KeypadDeviceLib|a50sPkg/Library/KeypadDeviceLib/KeypadDeviceLib.inf

[Components]
  SiliciumPkg/Drivers/KeypadDxe/KeypadDxe.inf
  SiliciumPkg/Drivers/KeypadDeviceDxe/KeypadDeviceDxe.inf

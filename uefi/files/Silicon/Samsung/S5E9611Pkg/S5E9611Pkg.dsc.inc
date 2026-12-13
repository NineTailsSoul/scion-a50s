##
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  USE_PHYSICAL_TIMER                         = 0
  HAS_CNTFRQ_EL0_EMPTY_ERRATA                = 0

!include SamsungPkg/SamsungPkg.dsc.inc

[BuildOptions]
  *_*_AARCH64_CC_FLAGS = -march=armv8-a+crypto

[PcdsFixedAtBuild]
  # ACPI
  gEfiMdeModulePkgTokenSpaceGuid.PcdAcpiDefaultOemTableId|0x2031313639453553
  gEfiMdeModulePkgTokenSpaceGuid.PcdAcpiDefaultOemRevision|0x9611

  # CPU (4x Cortex-A53 + 4x Cortex-A73)
  gArmPlatformTokenSpaceGuid.PcdCoreCount|8
  gArmPlatformTokenSpaceGuid.PcdClusterCount|2

  # GICv2 (verified from SM-A507FN live FDT)
  gArmTokenSpaceGuid.PcdGicDistributorBase|0x12301000
  gArmTokenSpaceGuid.PcdGicInterruptInterfaceBase|0x12302000

  # GPIO Controllers: 0x11850000 (ALIVE), 0x13490000 (FSYS), 0x139B0000 (PERIC), 0x14A60000 (DISPAUD)
  gSamsungPkgTokenSpaceGuid.PcdGpioCtrlAddr|{ 0x00, 0x00, 0x85, 0x11, 0x00, 0x00, 0x49, 0x13, 0x00, 0x00, 0x9B, 0x13, 0x00, 0x00, 0xA6, 0x14 }

  # SPEEDY Bus: 0x11A10000 (verified from /proc/iomem)
  gSamsungPkgTokenSpaceGuid.PcdSpeedyBusAddr|{ 0x00, 0x00, 0xA1, 0x11 }

  # SMBIOS
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosProcessorModel|"Exynos (TM) 9611 @ 2.30 GHz"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosProcessorPartNumber|"S5E9611"

[LibraryClasses]
  PlatformSecLib|S5E9611Pkg/Library/PlatformSecLib/PlatformSecLib.inf
  GpioBankLib|S5E9611Pkg/Library/GpioBankLib/GpioBankLib.inf

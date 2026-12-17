<p align="center">
  <img src="assets/icon.png" width="128" alt="scion-a50s logo" />
</p>

<h1 align="center">scion-a50s</h1>

<p align="center">
  Running Scion / HakiOS (XNU / iOS 16.5) on the Samsung Galaxy A50s (Exynos 9611).
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Phase%201-UEFI%20Complete-2ea44f?style=flat-square" alt="Phase 1 UEFI" />
  <img src="https://img.shields.io/badge/Phase%202-XNU%20%2B%20APFS%20Complete-2ea44f?style=flat-square" alt="Phase 2 XNU" />
  <img src="https://img.shields.io/badge/XNU-8796.121.2%20(iOS%2016.5)-0969da?style=flat-square" alt="XNU 8796" />
  <img src="https://img.shields.io/badge/Device-SM--A507FN%20(6%20GB)-6e7681?style=flat-square" alt="SM-A507FN" />
</p>

---

Device & SoC support repository for running **Scion / HakiOS (XNU / iOS 16.5)** on the **Samsung Galaxy A50s (`SM-A507FN`, Exynos 9611 / `S5E9611`, 6 GB RAM)**.

> **Overlay repository design (no forks, no prebuilt binaries):**
> `scion-a50s` does **not** fork `Mu-Silicium`, `hakios-uefi`, or `scion-kernel` (`XNU`), and does **not** include any compiled UEFI `.img` / `.fd` binaries or Apple `.ipsw` files.
> It stores only **source files, configs, drivers, and patches** for the Galaxy A50s. During build (in GitHub Actions or locally), the clean upstream repositories are cloned from their official repos, overlaid with `scion-a50s`, and compiled into a complete flashable image (`xnu-a50s-phase2.img`).

---

## Test Device Information

All builds and tests in this repository were developed and verified on the following physical phone:

| Component | Details |
|---|---|
| **Device Model** | Samsung Galaxy A50s (`SM-A507FN`, codename `a50s`) |
| **Region / CSC** | `INS` (`EUR / OPEN`) |
| **Hardware Revision** | `rev 4` |
| **SoC** | Samsung Exynos 9611 (`S5E9611`, ARMv8.0-A) |
| **CPU** | 4× Cortex-A53 (`0x000–0x003`) + 4× Cortex-A73 (`0x100–0x103`), `26 MHz` timer |
| **GPU** | ARM Mali-G72 MP3 (`0x11500000`) |
| **Interrupt Controller** | ARM GIC-400 (**GICv2** at `0x12301000` / `0x12302000`) |
| **RAM** | `6 GB` LPDDR4X (`4835 MB` usable XNU RAM) |
| **Internal Storage** | `128 GB` UFS 2.1 (`122016 MB` / `31,236,096 × 4096 B` blocks on LUN 0, `5` LUNs, `33` GPT partitions, `55 MB` `boot` partition, unencrypted `userdata`) |
| **Display** | `1080 × 2340` Super AMOLED (`s3cfb.bootloaderfb` @ `0xCA000000`, `lcdtype=9453571`) |
| **Touchscreen** | Melfas MMS100 (`2019-A50`, `i2c_4` @ `0x13870000`, addr `0x48`, IRQ `gpa0-0`) |
| **Bootloader / Stock OS** | Unlocked `S-Boot` (`A507FNXXS7DWD1`, Android 11 `RP1A.200720.012.A507FNXXS7DWD1`) + **TWRP** recovery |

---

## Hardware Verified & Real-Device Testing

Tested across **26 real-device boot runs** on physical **Samsung Galaxy A50s (`SM-A507FN`, 6 GB RAM, stock firmware `A507FNXXS7DWD1`)** — not only in an emulator.

| Phase | Milestone | Status |
|---|---|---|
| **Phase 1** | Custom UEFI (`Mu-Silicium` `S5E9611Pkg` + `a50sPkg`, framebuffer `1080×2340`) | **Complete** (tested on real phone) |
| **Phase 2** | XNU Kernel (`xnu-8796.121.2`) + `root.apfs` + `init` PID 1 | **Complete** (tested on real phone, Run 26) |
| **Phase 3** | Full iOS 16.5 (`system.apfs` + `dyld` + `SpringBoard`) & remaining drivers | **Planned** |

### Verified in Phase 2 (Run 26 real-phone `pstore` log)
- **CPU (SMP):** `7` cores online (`bootcpu=0`, 3× Cortex-A53 `0/2/3` + 4× Cortex-A73 `100–103`; core `1` parked by platform config).
- **Memory:** `4835 MB` usable XNU RAM (`< 4 GB` main window + `extra_ram` across verified banks, keeping Samsung BL/TZ holes, `ABOX/CP/pstore/GNSS/CHUB`, and `EL2` memory strictly untouched).
- **Interrupts:** GICv2 (`GIC-400`, `0x12301000` / `0x12302000`) verified with synthetic SPI (`intid=56`) and real hardware `i2c_4` SPI (`intid=283`).
- **Touchscreen:** Melfas MMS100 (`drivers/input/hakios.mms_ts.c`) over `i2c_4` (`0x13870000`), multitouch events verified (`downs=1 events=11 xfer_ok=24 xfer_err=0`).
- **Storage (Read-Only UFS 2.1):** Native XNU UFSHCI driver (`0x13520000`, Unipro `0x13510000`, PMU `+0x724`) enumerating all `5` LUNs and `33` GPT partitions (`/dev/ufs_*` and `/dev/rufs_*`) with `13 requests, 0 errors`.
- **APFS Root & Multi-Process Userland (`ALONE=1`):** XNU mounts `userland/root.apfs` (`redwood`) from `rd=md0`, starts `/sbin/launchd` (`init`) as PID 1, mounts writable `ramfs` on `/private/var` (`60` directories), and passes **`35 checks, 0 failed`** (`mmap`, 300-file write/rename/link/unlink, `64 MB` anonymous memory, `fork`/`execve` of `/bin/child`, pipes, `/dev`, clock/sleep) before cleanly returning to Android via `loader_return_after=90`.

---

## Compatibility on Other Galaxy A50s Devices

Will this work on **someone else's** Galaxy A50s?

- **`SM-A507FN` (6 GB RAM, Exynos 9611):** **Expected to work**, because the Exynos 9611 hardware layout (`GIC`, `PMU`, `UFS`, `i2c_4`) is the same.
- **Important caveats that can differ on other units:**
  1. **4 GB RAM models (`SM-A507F` / 4 GB `SM-A507FN`):** Currently **not supported out of the box** without editing the RAM map. `MemoryMapLib.c` and `xnuloader/platforms/a50s.c` map **6 GB** high DRAM (`0x0880000000..0x097DE00000`). On a 4 GB phone, mapping non-existent high RAM will crash/bootloop unless you shrink that range to match your phone's `/proc/iomem`.
  2. **Different bootloader firmware (`S-Boot`) or regional variants (`SM-A5070`, etc.):** Different Samsung firmware builds can shift reserved carve-out sizes (`ABOX`, `modem_if`, `debug_snapshot`, `el2`) or use a second-source display/touch revision. Always back up `boot.img` and check `/proc/iomem` + live DTB on an untested variant.
  3. **Exynos 9610 Galaxy A50 (`SM-A505F`):** Different device — not compatible directly without verifying its DTB/memory map.

---

## Upstream Dependencies

Developers do **not** need a custom fork of UEFI or XNU. Clone these official upstream repositories cleanly:

1. **[Scion-Project/scion-kernel](https://github.com/Scion-Project/scion-kernel)** (pinned at commit `abdab26e`) — XNU kernel fork (`xnu-8796.121.2`), `xnuloader`, drivers framework, APFS/ramfs support, `tools/hakios-config.py`, `tools/apfs/mkapfs.py`, `mkxnuimg.py`, and standalone `userland` (`init`, `child`, `libmini`).
2. **[Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)** (pinned at commit `e51cd877e31c`) — UEFI EDK2 firmware base for Samsung Exynos/ARM64 devices.
3. **[Scion-Project/hakios-uefi](https://github.com/Scion-Project/hakios-uefi)** (branch `upstream-mac`) — `XnuLoader` UEFI BootManagerLib hook that launches Scion's `XNUP` payload from UEFI.

---

## Complete File Structure & Purpose of Every File

```text
scion-a50s/
├── .github/workflows/
│   ├── build-uefi.yml
│   └── build-phase2-xnu.yml
├── assets/
│   └── icon.png
├── configs/
│   ├── a50s.config
│   └── a50s_defconfig
├── docs/
│   └── PHASE2_STATUS.md
├── drivers/input/
│   ├── conf
│   └── hakios.mms_ts.c
├── patches/
│   ├── alone-apfs.py
│   ├── armv80-compat.py
│   ├── low-window-32bit.py
│   ├── mms-ts-hook.py
│   ├── psci-affinity-fix.py
│   └── ufs-a50s.py
├── soc/
│   ├── soc.conf
│   ├── configs/
│   │   ├── exynos9611.config
│   │   └── exynos9611_defconfig
│   └── include/
│       └── hakios.exynos9611_soc.h
├── uefi/
│   ├── apply.sh
│   └── files/
│       ├── Platforms/Samsung/a50sPkg/
│       │   ├── a50s.dsc
│       │   └── Library/MemoryMapLib/MemoryMapLib.c
│       ├── Resources/Configs/
│       │   └── a50s.toml
│       └── Silicon/Samsung/S5E9611Pkg/
│           ├── S5E9611Pkg.dsc.inc
│           └── Library/
│               ├── GpioBankLib/GpioBank.c
│               └── PlatformSecLib/
│                   ├── PlatformRegisters.h
│                   └── PlatformSec.c
├── xnuloader/platforms/
│   └── a50s.c
├── device.conf
├── HARDWARE_MAP.md
└── README.md
```

### Detailed File-by-File Reference

#### Workflows (`.github/workflows/`)
- **`build-uefi.yml`:** Phase 1 GitHub Actions workflow. Clones `Mu-Silicium` (`e51cd877e31c`), runs `uefi/apply.sh`, and builds a standalone `Mu-a50s.img` UEFI test image.
- **`build-phase2-xnu.yml`:** Full Phase 2 GitHub Actions workflow. Clones `Mu-Silicium`, `hakios-uefi`, and `scion-kernel`, overlays all `scion-a50s` files, runs all `patches/*.py`, compiles UEFI + `loader.efi` + `xnu-8796.121.2` + `root.apfs`, and outputs flashable `xnu-a50s-phase2.img`.

#### UEFI Board Source (`uefi/`) — *source only, no prebuilt `.img`/`.fd` binary*
- **`uefi/apply.sh`:** Copies base Exynos EDK2 template files from `S5E7885Pkg` and `a7Pkg` inside `Mu-Silicium`, renames them to `S5E9611Pkg` / `a50sPkg`, and overlays `uefi/files/` on top.
- **`uefi/files/Resources/Configs/a50s.toml`:** `Mu-Silicium` image packer config (`uefi_fd` base `0x92000000`, size `0x200000`, uncompressed kernel without appended DTB, Android boot header v1).
- **`uefi/files/Platforms/Samsung/a50sPkg/a50s.dsc`:** EDK2 platform build description for `a50s` (`PcdSystemMemoryBase=0x80000000`, UEFI stack at `0x92200000`).
- **`uefi/files/Platforms/Samsung/a50sPkg/Library/MemoryMapLib/MemoryMapLib.c`:** Declares all Galaxy A50s RAM banks, reserved firmware/EL2/display/ABOX/pstore/XNU payload regions, and MMIO regions for UEFI.
- **`uefi/files/Silicon/Samsung/S5E9611Pkg/S5E9611Pkg.dsc.inc`:** SoC EDK2 silicon include (`8` cores across `2` clusters, GICv2 at `0x12301000` / `0x12302000`).
- **`uefi/files/Silicon/Samsung/S5E9611Pkg/Library/GpioBankLib/GpioBank.c`:** Exynos 9611 GPIO controller bank offsets (`ALIVE` `0x11850000`, `FSYS` `0x13490000`, `PERIC` `0x139B0000`, `DISPAUD` `0x14A60000`).
- **`uefi/files/Silicon/Samsung/S5E9611Pkg/Library/PlatformSecLib/PlatformRegisters.h` & `PlatformSec.c`:** SEC early-init code enabling DECON framebuffer writes (`HW_SW_TRIG_CONTROL = 0x70`).

#### SoC & Kernel Configuration (`soc/`, `configs/`, `device.conf`)
- **`device.conf`:** Registers device `a50s` (Samsung Galaxy A50s, SoC `exynos9611`, defconfig `a50s_defconfig`) inside `scion-kernel/devices/manifest.conf`.
- **`configs/a50s_defconfig`:** Top-level kernel defconfig combining `common_defconfig` + `exynos9611.config` + `a50s.config`.
- **`configs/a50s.config`:** A50s device config enabling `CONFIG_HAKIOS_MMS_TS=y` and disabling unrelated Qualcomm/QEMU/S9 drivers.
- **`soc/soc.conf`:** Exynos 9611 (`S5E9611`) hardware block table for `scion-kernel/tools/soc-check.py` and `soc-runtime.py`.
- **`soc/configs/exynos9611.config` & `exynos9611_defconfig`:** Exynos 9611 SoC kernel options (`CONFIG_SOC="exynos9611"`, `CONFIG_HAKIOS_UFS=y`).
- **`soc/include/hakios.exynos9611_soc.h`:** Verified physical addresses for Exynos 9611 (ChipID, GPIO ALIVE, PMU, GICv2, Watchdogs, DECON/DSIM0, UFS 2.1 HCI/VS/Unipro/PHY/PMU `+0x724`/SYSREG coherency, USB DWC3, Mali-G72 MP3).

#### Bootloader Platform (`xnuloader/platforms/`)
- **`xnuloader/platforms/a50s.c`:** Defines `platform_a50s` for `scion-kernel/xnuloader`: all verified RAM ranges (`4835 MB`), Samsung BL/TZ & firmware keep-outs (`0xE9400000–0xFFFFFFFF`, `0x097DE00000`), pstore (`0xF9D10000`), `1080×2340` framebuffer (`0xCA000000`), Volume Down key (`GPA1` pin 6), PSCI core MPIDRs (`parked_cores=0x2`), and `payload_home=0xD0000000`.

#### Custom Kernel Drivers (`drivers/`)
- **`drivers/input/hakios.mms_ts.c`:** Standalone polled `s3c2440-i2c` (`i2c_4` @ `0x13870000`, `CMU_PERI` clock gate, `tsp_ldo_en` `gpg3-1`, `gpp1` I2C pins) + Melfas MMS100 multitouch driver posting events to `/dev/hakios-touch`, plus a live `i2c_4` SPI `283` GIC IRQ test.
- **`drivers/input/conf`:** Kernel config & driver registration entry for `CONFIG_HAKIOS_MMS_TS`.

#### Upstream Patch Scripts (`patches/`)
- **`patches/armv80-compat.py`:** Replaces ARMv8.1/8.2 `PAN` and `UAO` inline instructions in `xnuloader` (`loader.c`, `smp.c`) with `nop` because Cortex-A53 is ARMv8.0-A.
- **`patches/psci-affinity-fix.py`:** Sign-extends 32-bit `PSCI_AFFINITY_INFO` `-1` (`0xFFFFFFFF`) returns in `xnuloader/loader.c` so SMP core bring-up reads `PSCI_NOT_SUPPORTED` properly.
- **`patches/low-window-32bit.py`:** Forces `loader.c` to keep XNU's primary boot window below `4 GB` (`0xA2000000`) because Exynos 9611 `PSCI_CPU_ON` fails if secondary entry points sit above `4 GB`.
- **`patches/mms-ts-hook.py`:** Hooks `hakios_mms_ts_init()` and the `i2c_4` GIC IRQ test into `scion-kernel`.
- **`patches/ufs-a50s.py`:** Patches `drivers/storage/ufs/hakios.ufshc.c` to remove S9's conflicting `0xDA000000` carve-out, enforce `.read_only = true`, verify PMU `+0x724`, and verify 128-byte PRDT + MBR/GPT (`0x55AA` / `"EFI PART"`) using single-block `4 KB` reads.
- **`patches/alone-apfs.py`:** Patches `userland/build.sh` so `ALONE=1` builds `userland/root.apfs` (`init` as `/sbin/launchd`, `child`, `/etc/rc`, `60`-dir `/etc/var.skel`, `/dev`, `/private/var`) cleanly with zero Apple IPSW files.

#### Documentation & Assets (`assets/`, `HARDWARE_MAP.md`, `docs/`)
- **`assets/icon.png`:** Project icon displayed at the top of `README.md`.
- **`HARDWARE_MAP.md`:** Complete memory & hardware map extracted from live `SM-A507FN` FDT, `/proc/iomem`, `/proc/interrupts`, `/proc/cmdline`, and `stock_boot.img`.
- **`docs/PHASE2_STATUS.md`:** Milestone log across every real-device build and run (`Run 1`–`Run 26`).

### Why `patches/alone-apfs.py` (`root.apfs`) is kept
Apple's proprietary iOS 16.5 `.ipsw` (`~6.1 GB`) cannot be distributed in an open-source GitHub repo. Keeping [patches/alone-apfs.py](patches/alone-apfs.py) lets anyone clone `scion-a50s` and immediately build/boot **real APFS + `init` PID 1 (`35/35` checks)** with zero Apple files. Choosing `ramdisk_mode: hello` still builds the tiny 1-binary `userland/hello` smoke test instead.

---

## How the Full Flashable Image Is Assembled

Even though `scion-a50s` only stores A50s-specific code, running the build produces a complete `~21 MB` Android `boot.img` (`xnu-a50s-phase2.img`) that fits easily inside the `55 MB` `boot` partition:

1. **Fetch upstream:** Clone `scion-kernel` (`abdab26e`), `Mu-Silicium` (`e51cd877e31c`), and `hakios-uefi` (`upstream-mac`).
2. **Build UEFI (`SILICIUM_UEFI.fd` + `BootShim.bin`):** `uefi/apply.sh` builds `S5E9611Pkg` / `a50sPkg` inside `Mu-Silicium` and adds `hakios-uefi`'s `XnuLoader` hook.
3. **Overlay & patch `scion-kernel`:** Copy `soc/`, `configs/`, `drivers/`, `device.conf`, and `xnuloader/platforms/a50s.c` into `scion-kernel`, register `exynos9611` / `a50s`, run `tools/soc-runtime.py`, and apply all scripts in `patches/*.py`.
4. **Compile XNU, loader & userland:** Fetch Apple open-source kernel build deps (`xnu-deps/setup.sh`, `theos` toolchain + `iPhoneOS16.5.sdk`), then compile XNU (`DEVELOPMENT_ARM64_BCM2837`), `xnuloader/loader.efi`, and `userland/root.apfs` (`ALONE=1`, or `make hello`).
5. **Pack `xnu-a50s-phase2.img`:** `xnuloader/mkpayload.py` packs `loader.efi` + `hakios-kernel` + `root.apfs` + boot cmdline into an `XNUP` `payload.bin`, and `mkxnuimg.py` wraps `BootShim.bin` + `SILICIUM_UEFI.fd` + `payload.bin` into a standard Android boot image (`xnu-a50s-phase2.img`).

---

## How to Build

### Option A: GitHub Actions (Recommended)
1. Fork or clone `scion-a50s` to your GitHub account.
2. Open **Actions** -> **Build Phase 2 Early XNU Boot (a50s / Exynos 9611)** -> **Run workflow**.
3. Inputs (all optional):
   - `boot_secs`: `90` (seconds before XNU automatically returns to Android via `SWRESET`)
   - `cpus`: `7` (`1`..`7` cores; core `1` is parked by platform config)
   - `ramdisk_mode`: `root.apfs` (default real APFS + `init`) or `hello` (minimal 1-binary test)
   - `extra_cmdline`: optional extra XNU kernel boot-args
4. Download the `a50s-phase2-xnu` artifact zip containing `xnu-a50s-phase2.img`.

### Option B: Local Build (Ubuntu 24.04 x86_64)
Install build dependencies:
```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential uuid-dev iasl git nasm python3-venv python3-pip \
  clang lld llvm gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
  mono-devel dos2unix curl perl xz-utils flex bison m4 \
  autoconf automake libtool-bin
```

Clone `scion-a50s` and the real upstream repositories side-by-side:
```bash
mkdir -p work && cd work
git clone https://github.com/NineTailsSoul/scion-a50s.git scion-a50s

git clone --filter=blob:none https://github.com/Scion-Project/scion-kernel.git scion-kernel
git -C scion-kernel checkout abdab26e

git clone https://github.com/Project-Silicium/Mu-Silicium.git scion-kernel/Mu-Silicium
git -C scion-kernel/Mu-Silicium checkout e51cd877e31c
git -C scion-kernel/Mu-Silicium submodule update --init --depth 1

git clone --depth 1 -b upstream-mac https://github.com/Scion-Project/hakios-uefi.git hakios-uefi-mac
```

Then apply the overlay, patches, toolchain, and compile:
```bash
# 1. Build UEFI (SILICIUM_UEFI.fd + BootShim.bin)
bash scion-a50s/uefi/apply.sh scion-kernel/Mu-Silicium
cp hakios-uefi-mac/files/Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/XnuLoader.* \
  scion-kernel/Mu-Silicium/Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/
git -C scion-kernel/Mu-Silicium apply ../../hakios-uefi-mac/hakios.patch \
  || git -C scion-kernel/Mu-Silicium apply --ignore-whitespace ../../hakios-uefi-mac/hakios.patch

(
  cd scion-kernel/Mu-Silicium
  python3 -m venv .venv && source .venv/bin/activate
  pip install -r pip-requirements.txt
  python3 build_uefi.py -d a50s -r RELEASE
)

# 2. Overlay SoC, device, drivers & loader platform into scion-kernel
mkdir -p scion-kernel/socs/exynos9611 scion-kernel/devices/a50s
cp -a scion-a50s/soc/. scion-kernel/socs/exynos9611/
cp -a scion-a50s/configs scion-a50s/drivers scion-a50s/device.conf scion-kernel/devices/a50s/
cp scion-a50s/xnuloader/platforms/a50s.c scion-kernel/xnuloader/platforms/a50s.c
python3 scion-a50s/patches/mms-ts-hook.py scion-kernel

# Register exynos9611 & a50s in devices/manifest.conf, xnuloader/loader.c, and mkxnuimg.py
# (see exact python snippet in .github/workflows/build-phase2-xnu.yml)
(cd scion-kernel && python3 tools/soc-runtime.py)

# 3. Apply A50s kernel, loader & standalone APFS patches
python3 scion-a50s/patches/armv80-compat.py scion-kernel
python3 scion-a50s/patches/psci-affinity-fix.py scion-kernel
python3 scion-a50s/patches/low-window-32bit.py scion-kernel
python3 scion-a50s/patches/ufs-a50s.py scion-kernel
python3 scion-a50s/patches/alone-apfs.py scion-kernel

# 4. Install iOS toolchain + iPhoneOS16.5.sdk into $THEOS (see workflow for URLs), then build
cd scion-kernel
python3 tools/hakios-config.py defconfig a50s_defconfig
xnu/apply.sh
xnu-deps/setup.sh
source ./xnu-env.sh
tools/make-kernel.sh -j"$(nproc)"
xnuloader/mkidentity.sh --placeholder
xnuloader/build.sh
ALONE=1 BT=0 WIFID=0 DEVICE=none ./userland/build.sh

# 5. Pack xnu-a50s-phase2.img (with 7 CPUs, 90s auto-return, read-only UFS GPT)
K=hakios-kernel
FD=$(find Mu-Silicium/Build -name SILICIUM_UEFI.fd | head -1)
CMDLINE="loader_return_after=90 -v cpus=7 bootcpu=0 ufs_native=4 ufs_native_soc=exynos9810 ufs_native_step=5 ufs_native_ro=1 ufs_native_buffer=4096"
python3 xnuloader/mkpayload.py -o payload.bin \
  loader.efi=xnuloader/loader.efi kernel="$K" ramdisk=userland/root.apfs --cmdline "$CMDLINE"
UEFI_TARGET=a50s UEFI_FD="$FD" python3 mkxnuimg.py -p payload.bin -o out/xnu-a50s-phase2.img
```

---

## How to Test on Galaxy A50s (`SM-A507FN`)

> **Safety Warning:** Always keep a backup of your stock `boot.img` (`55 MB`), **never** touch `efs` / `sec_efs`, and make sure TWRP recovery is installed before testing. UFS is strictly forced **read-only** (`ufs_native_ro=1`, `.read_only = true`).

1. Push `xnu-a50s-phase2.img` to your phone:
   ```bash
   adb push xnu-a50s-phase2.img /sdcard/xnu-a50s-phase2.img
   ```
2. Boot to **TWRP** -> **Install** -> **Install Image** -> select `xnu-a50s-phase2.img` -> choose **`Boot`** -> swipe to flash.
3. Reboot -> **System**.
   - **Do not hold Volume keys** while booting into XNU, or Samsung S-Boot enters recovery/download mode.
   - Wait `~90` seconds (`loader_return_after=90`). XNU prints its boot log on screen, runs `init`'s `35` checks, and automatically reboots back to recovery/rooted Android.
4. Pull the full XNU + `init` + `loader.efi` kernel log from Android `pstore`:
   ```bash
   adb shell "su -c 'cat /sys/fs/pstore/pmsg-ramoops-0'" > run_pstore.log
   ```
5. *(To restore normal Android boot at any time: flash your `stock_boot.img` to `Boot` in TWRP.)*

---

## Credits
- **[Scion-Project](https://github.com/Scion-Project/scion-kernel)** for XNU porting work, APFS/ramfs implementation, `xnuloader`, and bring-up infrastructure.
- **[Project-Silicium](https://github.com/Project-Silicium/Mu-Silicium)** for the Samsung Exynos UEFI EDK2 base.

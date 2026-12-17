# Phase 2 status: early XNU boot on Galaxy A50s (SM-A507FN, Exynos 9611)

## Result (Build #5, 2026-12-15)
- XNU (xnu-8796, iOS 16.5) boots on core 0 and runs userland/hello as pid 1.
- hello prints "Hello from user space on Darwin!" and exits with code 0.
- XNU then panics ("initproc failed to start"), because pid 1 exited. Expected for a one-shot program.
- Loader return path works: the full kernel log is saved in pstore (dmesg-ramoops-0).

## Build inputs
- scion-kernel pinned to abdab26e (newer upstream b8bf2237 calls a missing tools/trace-vfs-switch-root.py)
- Mu-Silicium e51cd877e31c, hakios-uefi branch upstream-mac
- Boot args: loader_return_after=90 -v cpus=1 bootcpu=0

## Fixes made
- Workflow YAML repaired.
- patches/armv80-compat.py replaces PAN/UAO instructions with nop (Cortex-A53 is ARMv8.0-A).
  Checked: 3 + 3 hits in the old loader.efi, 0 in the new one.

## Not done yet
None — **Phase 2 (Kernel Running on Galaxy A50s) is 100% COMPLETE.**
- Item 1 (Touchscreen `mms_ts`): **COMPLETE** (Run 8–9).
- Item 2 (SMP `cpus=7`): **COMPLETE** (Run 10 & Run 12).
- Item 3 (`4835 MB` RAM): **COMPLETE** (Run 13–15).
- Item 4 (GIC interrupt routing): **COMPLETE** (Run 19 `gic_test` SPI `56` on big core + Run 20 real `i2c_4` SPI `283` IRQ test).
- Item 5 Steps 1–2 (Read-only UFS probe & GPT enumeration): **COMPLETE** (`041bef6`, Run 22–25: PMU `+0x724`, UNIPRO `0x13510000`, `ufs_native=4 ufs_native_soc=exynos9810 ufs_native_step=5 ufs_native_ro=1 ufs_native_buffer=4096`; all 5 LUNs and 33 GPT partitions verified by XNU's own UFS driver, `13 requests, 0 errors`).
- Item 5 Step 3 (Standalone `root.apfs` + `init` as `/sbin/launchd` PID 1): **COMPLETE** (`b8bb277`, Run 26: APFS container mounted on `md0`, `/private/var` `ramfs` with `60 directories`, `=== 35 checks, 0 failed ===`, `/bin/child` forked & executed, `sleep 3600` stayed alive cleanly for `90` seconds with `7` CPUs, `4835 MB` RAM, multitouch, and zero panics).

## Build #13–#15 — More RAM (2026-12-16)
- Run 13: added Bank 3 (`0x0880000000`, `2048 MB`); XNU booted cleanly above 4 GB.
- Run 14: added Bank 4 up to `0x097DE00000` (keeping `EL2 EarlyMem` `0x097DE00000..0x097FFFFFFF` reserved); XNU window grew to `4032 MB` (`0xFC000000`), `pmap_startup()` `38048 us`.
- Run 15: enabled verified `a50s_extra_ram` (Bank 0 around `loader.efi`, Bank 1 around moved payload, high-top 30 MB); `extra_ram_claim()` verified `803 MB` in 5 ranges (0 MB failed) -> **`4835 MB` (~4.8 GB)** total (`max_mem 0x12e3e0000`). Item 3 is complete.

## Build #10 and #12 — SMP (2026-12-16)
- Added `patches/psci-affinity-fix.py` to treat 32-bit PSCI 0.1 `AFFINITY_INFO` `-1` (`0xFFFFFFFF`) as signed `PSCI_NOT_SUPPORTED` in `xnuloader/loader.c`, and added `cpus` workflow input.
- Run 10 (`cpus=2`): `cpu 1` (`MPIDR 0x2`) joined via `PSCI_CPU_ON` in `1082 us`; `2 processors running`.
- Run 12 (`cpus=7`): all 7 unparked cores (`0 2 3 100 101 102 103`, Cortex-A53 + Cortex-A73) started cleanly (`7 processors running`), GICv2 + timer PPI 27 enabled on every core, clean `loader_return_after=90` exit, zero panics. Item 2 is complete.

## Build #6 (2026-12-15)
- Boot args add hello_wait=boot_secs+30, so userland/src/hello.c keeps pid 1 alive (no source patch).
- Result: no panic, loader_return_after expired, orderly loader_return(), phone restarted by itself.

## Build #7 and #8 — Touchscreen Step 1 (2026-12-15)
- Added `drivers/input/hakios.mms_ts.c` (`s3c2440-i2c` polled driver on `i2c_4` `0x13870000`, `mms_ts` addr `0x48`), `drivers/input/conf`, and `patches/mms-ts-hook.py`.
- Run 7 panicked on `0x13802058` (`ESR = 0x96000210` Synchronous External Abort); verified real `CMU_PERI` base is `0x10030000` (size `0x8000`) and `I2C_4` gate is `+0x2060` (`QCH` `+0x3028`).
- Run 8 succeeded with no panic: enabled `CMU_PERI` clock, `tsp_ldo_en` (`gpg3-1`), and `gpp1` I2C pins (`0x22`), and read `prod="2019-A50"` and `fw_ver=ee ee 01 03 30 13 02 ff` over I2C.

## Build #9 — Touchscreen Step 2 (2026-12-15)
- Added `gpa0-0` 8 ms polling, MIP4 format-8 (12-byte) packet decode, and `hakios_touch_post()` (`/dev/hakios-touch`) to `drivers/input/hakios.mms_ts.c`.
- Run 9 succeeded with no panic: recorded 24 finger downs (`finger 0` and `finger 1` multitouch) and 301 events across the screen, 707 I2C transfers OK, 0 errors. Item 1 is complete.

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
- SMP (Run 3, bootcpu=2, stalled; only core 0 works)
- Only RAM banks 0 and 1 mapped (full 6 GB not verified)
- GIC interrupt routing not verified
- Touchscreen (mms_ts, I2C bus 4, addr 0x48)

## Build #6 (2026-12-15)
- Boot args add hello_wait=boot_secs+30, so userland/src/hello.c keeps pid 1 alive (no source patch).
- Result: no panic, loader_return_after expired, orderly loader_return(), phone restarted by itself.

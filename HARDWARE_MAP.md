# Verified Hardware Map — Samsung Galaxy A50s (SM-A507FN / Exynos 9611)
*Extracted directly from live SM-A507FN (`A507FNXXS7DWD1`, rev 4, 6 GB RAM) FDT, `/proc/iomem`, `/proc/cmdline`, `/proc/interrupts`, and `stock_boot.img`.*

## 1. CPU Topology & Firmware
- **SoC:** Samsung Exynos 9611 (`S5E9611`), ARMv8-A 64-bit
- **Cluster 0 (Boot / LITTLE):** `cpu0–cpu3` — 4x Cortex-A53 (`MPIDR 0x000–0x003`)
- **Cluster 1 (big):** `cpu4–cpu7` — 4x Cortex-A73 (`MPIDR 0x100–0x103`)
- **PSCI (`smc`):** `cpu_suspend = 0xc4000001`, `cpu_off = 0x84000002`, `cpu_on = 0xc4000003`
- **ARMv8 Generic Timer:** `26 MHz` (`0x18cba80`), PPIs 13, 14, 11, 10 (virtual timer IRQ 27)
- **Watchdogs:** CL0 `0x10050000` (`0x100`), CL1 `0x10060000` (`0x100`)

## 2. Interrupt Controller (GICv2 — NOT GICv3)
- **Compatible:** `arm,cortex-a15-gic` (GIC-400 / GICv2)
- **GICD (Distributor):** `0x12301000` (size `0x1000`)
- **GICC (CPU Interface):** `0x12302000` (size `0x1000`)
- **GICH (Hypervisor):** `0x12304000` (size `0x2000`)
- **GICV (Virtual CPU):** `0x12306000` (size `0x2000`)

## 3. DRAM Banks (6 GB LPDDR4X Total)
| Region | Base Address | Size | End Address | Status |
|---|---|---|---|---|
| Bank 0 | `0x0080000000` | `0x3ab00000` (939 MB) | `0x00baafffff` | System RAM |
| Hole 0 | `0x00bab00000` | `0x05500000` (85 MB) | `0x00bfffffff` | **Unmapped BL/TZ Hole — DO NOT TOUCH** |
| Bank 1 | `0x00c0000000` | `0x20000000` (512 MB) | `0x00dfffffff` | System RAM |
| Hole 1 | `0x00e0000000` | `0x01900000` (25 MB) | `0x00e18fffff` | **Unmapped BL/TZ Hole — DO NOT TOUCH** |
| Bank 2 | `0x00e1900000` | `0x1e700000` (487 MB) | `0x00ffffffff` | System RAM |
| Bank 3 | `0x0880000000` | `0x80000000` (2048 MB) | `0x08ffffffff` | System RAM (High >4 GB) |
| Bank 4 | `0x0900000000` | `0x80000000` (2048 MB) | `0x097fffffff` | System RAM (High >4 GB) |

## 4. Reserved Memory Carve-Outs (Must Mark Reserved in UEFI MemoryMap)
| Name | Base Address | Size | Notes |
|---|---|---|---|
| `sec_debug_magic` | `0x0080000000` | `0x00001000` | Boot debug magic |
| `kaslr` | `0x0080001000` | `0x00001000` | KASLR seed |
| `el2_code` (`el2,uh`) | `0x0087000000` | `0x00200000` | **CRITICAL: Samsung EL2 Hypervisor** |
| `sec_avc/tsp/disp/debug` | `0x0091202000` | `0x00986000` | Bootloader debug logs (`0x91202000–0x91b87fff`) |
| `vipx_fw_rmem` | `0x00b8000000` | `0x00500000` | VIPX firmware |
| `seclog_mem` | `0x00c0000000` | `0x00080000` | Secure log |
| **`bootloaderfb`** | **`0x00ca000000`** | **`0x01000000`** | **Active DECON Framebuffer (1080×2340×4 = `0x9a4000`, reserve 16 MB)** |
| `abox_rmem` | `0x00e9400000` | `0x02800000` | Audio DSP memory |
| `modem_if` | `0x00ed000000` | `0x08a00000` | Shannon modem |
| `cp_ram_logging` | `0x00f5a00000` | `0x01e00000` | CP logging |
| `debug_snapshot` | `0x00f9000000` | `0x01710000` | Includes **`log_pstore` at `0xf9d10000` (`0x200000`)** for panic logs |
| `gnss_if` | `0x00fb000000` | `0x00800000` | GNSS |
| `chub_rmem` | `0x00fd000000` | `0x00080000` | Sensor hub |
| `el2_earlymem` (`el2,uh`) | `0x097de00000` | `0x02200000` | **CRITICAL: Samsung EL2 Hypervisor** |

## 5. Display, GPU, Storage & Peripherals
- **Display Framebuffer:** `0xca000000` (`s3cfb.bootloaderfb`), `1080 × 2340`, `lcdtype=9453571`, `lcd_info` phandle `0x1a3`
- **DECON / DSIM:** `decon_f@0x148b0000` (`0x10000`, `default_win=0`, `psr_mode=2`), `dsim_0@0x148e0000` (`0x100`)
- **GPU (Mali-G72 MP3):** `0x11500000` (`0x5000`)
- **UFS 2.1:** HCI `0x13520000` (`0x200`), VS `0x13521100` (`0x200`), FMP `0x13510000` (`0x8000`), Unipro `0x13530000` (`0x100`), PHY `0x13524000` (`0x800`), IRQ SPI `0x9d`
- **microSD (`dwmmc2`):** `0x13550000` (`0x2000`), IRQ SPI `0x93`
- **USB (`DWC3`):** `0x13200000` (`0x1320c100–0x1320ffff`), PHYs `0x131d0000` / `0x131f0000`
- **UART (`ttySAC0`):** `0x13820000` (`0x100`)
- **Touchscreen:** Melfas MMS100 (`melfas,mms_ts`, `mss100_a50s.fw`) @ `0x48` on `i2c_4` (`0x13870000`), IRQ `gpa0-0` (SPI `0`)

## 6. Stock Boot Image Header (`stock_boot.img`)
- **Format:** Android Boot Image v1 (`ANDROID!`)
- **Page Size:** `2048` (`0x800`)
- **Kernel Load Addr:** `0x10008000`
- **Tags Addr:** `0x10000100`
- **Ramdisk Addr:** `0x0`

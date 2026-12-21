# SCSC WLBT (Wi-Fi & Bluetooth) Deep Analysis — Galaxy A50s (SM-A507FN / Exynos 9611)

*Verified directly from `/home/aryan/code/ios/dump/a50s_live.dts` and `UtsavBalar1231/kernel_samsung_universal9611` (`android11-stable`, `drivers/misc/samsung/scsc/mif_reg_S5E9610.h`).*

## 1. Hardware Architecture (NOT Broadcom)
Unlike Galaxy S9 (`Exynos 9810`, Broadcom `BCM4361` over PCIe), Galaxy A50s uses Samsung's integrated **S.LSI Maxwell WLBT (`scsc_wifibt@119c0000`)** on-chip Wi-Fi + Bluetooth subsystem:

- **Mailbox (`MAILBOX_WLBT`):** `0x119C0000` (size `0x180`)
  - `INTGR0` `+0x008`, `INTCR0` `+0x00C`, `INTMR0` `+0x010`, `INTSR0` `+0x014`, `INTMSR0` `+0x018` (from R4/M4)
  - `INTGR1` `+0x01C`, `INTCR1` `+0x020`, `INTMR1` `+0x024`, `INTSR1` `+0x028`, `INTMSR1` `+0x02C` (to R4/M4)
  - `MIF_INIT` `+0x04C`, `IS_VERSION` `+0x050`, `ISSR_BASE` `+0x080`, `SEMAPHORE_BASE` `+0x180`
- **PMU Power & Reset (`EXYNOS_PMU_PA = 0x11860000`):**
  - `WLBT_CTRL_NS` `+0x0050` (`WLBT_RESET_SET` bit 0, `WLBT_PWRON` bit 1, `RTC_OUT_EN` bit 10, `TCXO_ENABLE_SW` bit 11, `MASK_MIF_REQ` bit 12, `MASK_PWR_REQ` bit 18, `MASK_TCXO_REQ` bit 20)
  - `WLBT_CTRL_S` `+0x0054` (`WLBT_START` bit 0)
  - `WLBT_STAT` `+0x0058` (`WLBT_PWRDN_DONE` bit 0, `WLBT_ACCESS_MIF` bit 4)
  - `WLBT_DEBUG` `+0x005C`
  - `CENTRAL_SEQ_WLBT_CONFIGURATION` `+0x0180`, `CENTRAL_SEQ_WLBT_STATUS` `+0x0184`
  - Low-power regs: `0x1360`–`0x1374`
- **Address Remapping & SMMU:**
  - `baaw_p_wlbt`: `0x12050000` (`0xFF`)
  - `dbus_baaw`: `0x14C20000` (maps FW `0x80000000`–`0x81400000` to DRAM)
  - `pbus_baaw`: `0x14C30000` (maps FW `0xA0000000`–`0xA0160000` to AP peripherals)
  - `wlbt_remap_base`: `0x14C50000` (`0x300`)
  - `boot_cfg`: `0x14C60000` (`0x1200`)
  - `smapper`: `0x14C40000` (`0x10000`, 11 banks starting at FW VA `0x82000000`)
- **Interrupts (GICv2 SPIs from `a50s_live.dts`):**
  - `MBOX`: SPI `0x2a` (42)
  - `ALIVE`: SPI `0x1c` (28)
  - `WDOG`: SPI `0x48` (72)
  - `CFG_REQ`: SPI `0x49` (73)

## 2. Requirements for Full Working Wi-Fi & Bluetooth on iOS/XNU
1. **Hardware probe (added in `hakios.a50s_probes.c`):** Read `IS_VERSION`, `INTSR0/1`, `WLBT_CTRL_NS`, `WLBT_STAT` on real hardware.
2. **Firmware loading (`mx140` / `wlbt`):** Stage Samsung's proprietary firmware binary from Android `/vendor/firmware/wifi/` into a contiguous 32-bit DRAM carve-out (e.g. inside `darwin` or `root.apfs`, never committed to git).
3. **MIF bring-up (`scsc_mif_abs`):** Configure `DBUS_BAAW`, `PBUS_BAAW`, `WLBT_REMAP`, `BOOT_CFG`, `SMAPPER`, release `WLBT_RESET_SET` + `WLBT_START`, wait for `ALIVE` / `MBOX` handshake.
4. **Bluetooth (`scsc_bt`):** Implement `mifstream` shared-memory ring buffer for HCI CMD/EVT/ACL packets and hook into `hakios.bt.c`.
5. **Wi-Fi (`slsi_wlan`):** Implement **HIP4 (Host Interface Protocol v4)** rings + **FAPI/MLME** (scan, auth, assoc, WPA2 4-way handshake, RX/TX Ethernet frames) and bridge into `hakios.apple80211.c` / `hakios.wlan.cpp`.

## 3. Why Not Blindly Implemented Overnight
Bringing up `SCSC WLBT` requires live hardware feedback from the Maxwell firmware (`ALIVE` IRQ, `BOOT_CFG` handshake, `SMAPPER` DMA translations, and `HIP4` descriptor rings). Without the phone connected to test firmware boot, pushing a blind multi-thousand-line WLBT driver risks kernel panics/SErrors. The verified read-only probe is ready for tomorrow's test to confirm `MAILBOX_WLBT` and `PMU` state before coding the bring-up.

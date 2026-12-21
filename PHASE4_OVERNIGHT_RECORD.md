# Phase 4 Overnight Record (2026-12-22)

## 1. Verified Results From `#6` (`b6_pstore/dmesg-ramoops-0`)
- **USB (`DWC3 0x13200000` + `PHY 0x131D0000`):** WORKING — `usb: configured (high speed): /dev/ttyACM* on a Linux host` (addresses 44/45, setup 1..17).
- **CPU Speed Unlock (`cpufreq_pll=1`):** WORKING — `cpucl0: 1053 MHz -> 1742 MHz`, `cpucl1: 1456 MHz -> 2080 MHz`.
- **GPU (`mali=9`):** WORKING — `949 MHz`, `0` errors.
- **Buttons (`exynos_keys=1`):** WORKING — `power` (`gpa1-7`), `volume-up` (`gpa1-5`), `volume-down` (`gpa1-6`).
- **Time / RTC (`rtc_pmic=1`):** WORKING — `2026-12-21 19:00:07 UTC` (exact real time; set timezone to IST in iOS Settings).
- **Battery & Charging (`sm5713=1`):** WORKING — `soc=35% (3563 mV, -1374 mA, 32.0 C) ext=1 status=1` (charger plug/unplug detected live).
- **Touch (`mms_ts`):** WORKING — `0` I2C errors.

## 2. Root Cause: Why Files / Notes Could Not Save Data
From `b6_pstore/dmesg-ramoops-0`:
`> ufs: own: no window on LUN 0 blocks 29137664..31236090: a write, and everything is read only (ufs_native_ro=1, or no write asked for)`
- On Galaxy A50s, `darwin` is **8 GiB** (`2,098,427` 4 KB blocks), NOT Galaxy S9's 20 GiB.
- `hakios.ufs_wfilter.h` rejects `darwin` writes unless `blocks >= 5242875` (20 GiB) and `offered_first == 2042368` (~7.8 GiB).
- `alone-apfs.py` builds `/private/var` as a RAM skeleton inside `root.apfs`, so there is no formatted HFS+ `/dev/ufs_darwin_data` volume yet.
- **Did NOT guess a write offset inside `darwin`** to avoid corrupting `system.apfs`.

## 3. Changes Added Overnight on `phase4`
1. **OLED Panel Sleep/Wake (`patches/ea8076-panel.py` + `CONFIG_HAKIOS_S6E3HA8=y`):**
   - Uses `DSIM0 0x148E0000` (verified identical `INTSRC 0x50`, `PKTHDR 0x58`, `PAYLOAD 0x5C`, `FIFOCTRL 0x68` in `dpu20/cal_9610/regs-dsim.h`) with `EA8076` test key `F0 5A 5A` / `F0 A5 A5` (`ea8076_lcd_ctrl.c`).
   - Sends `0x28` (display off) + `0x10` (sleep in) when locking via Power button, and `0x11` (sleep out) + `0x29` (display on) when waking. S9-only gamma/brightness writes are skipped safely.
   - Enabled via `panel=1 panel_sleep=1`.
2. **Read-Only Hardware Probes (`drivers/power/hakios.a50s_probes.c`):**
   - Probes **Realtek `rt5665@1b`** (`VENDOR_ID 0x00FE`, `DEVICE_ID 0x00FF`) on `i2c_6` (`0x13890000`, `gpp1-4/5`).
   - Reads **`SCSC WLBT`** (`0x119C0000`) `IS_VERSION`, `INTSR0/1`, and PMU `WLBT_CTRL_NS`/`WLBT_STAT`.
   - Enabled via `a50s_probes=1`.
3. **Deep Wi-Fi/BT Analysis (`SCSC_WLBT_A50S_ANALYSIS.md`):**
   - Complete verified register/IRQ/BAAW/SMAPPER map for `scsc_wifibt@119c0000` (S5E9610 Maxwell WLBT).
   - Honest status: full `SCSC WLBT` Wi-Fi/BT and `ABOX`+`rt5665` audio require firmware bring-up and live phone testing, so they were NOT blindly hacked in without a connected phone.

## 4. Morning Test Checklist
1. Download the latest `a50s-phase4-boot` artifact from GitHub Actions.
2. Connect phone (Android + USB debugging), and I will pack & push `xnu-a50s-phase4.img` with `panel=1 panel_sleep=1 a50s_probes=1` + all working `#6` flags.
3. Press **Power** to verify the OLED screen actually turns **fully off** and wakes cleanly.
4. Come back to Android and I will pull `dmesg-ramoops-0` to read `rt5665` IDs and `scsc_wlbt` mailbox status!

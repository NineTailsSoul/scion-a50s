/*
 * Clean RAM ranges outside BL/TZ holes (0xBAB00000..0xBFFFFFFF, 0xE0000000..0xE18FFFFF)
 * and all reserved carve-outs (sec_debug, EL2, BL logs, VIPX, seclog, FB, moved payload, ABOX/modem/pstore/high-EL2).
 */
static const uint64_t a50s_extra_ram[][2] = {
	{ 0x80200000ULL, 0x87000000ULL },
	{ 0x87200000ULL, 0x91202000ULL },
	{ 0x98000000ULL, 0xB8000000ULL },
	{ 0xB8500000ULL, 0xBAB00000ULL },
	{ 0xC0080000ULL, 0xCA000000ULL },
	{ 0xCB000000ULL, 0xD0000000ULL },
	{ 0xD4000000ULL, 0xE0000000ULL },
	{ 0xE1900000ULL, 0xE4C00000ULL },
	{ 0x0880000000ULL, 0x097DE00000ULL },
	{ 0, 0 },
};

/*
 * Samsung Galaxy A50s (SM-A507FN), Exynos 9611 (S5E9611), under Mu-Silicium a50s UEFI.
 * Every address below is verified from the live SM-A507FN FDT and /proc/iomem (HARDWARE_MAP.md).
 */
static const struct platform platform_a50s = {
	.name = "a50s",
	.io_base = 0x10000000, .io_size = 0x10000000,
	.gic_dist = 0x12301000, .gic_cpu = 0x12302000, .uart = 0,
	/* 4x Cortex-A53 (0x000-0x003) + 4x Cortex-A73 (0x100-0x103), PSCI via SMC */
	.cores = 8,
	.core_mpidr = (const uint32_t[]){ 0x000, 0x001, 0x002, 0x003, 0x100, 0x101, 0x102, 0x103 },
	.small_cores = 0x0f,
	.timer_hz = 26000000,
	/* Active DECON framebuffer (1080x2340); uniquely identifies a50s in platforms[] */
	.fb_base = 0xCA000000,
	/* ALIVE pinctrl_0 (0x11850000), GPA1 (+0x40) DAT (+0x04), pin 6 = Volume Down */
	.vol_down_reg = 0x11850000 + 0x040 + 0x04, .vol_down_bit = 6,
	/* Samsung debug_snapshot log_pstore (0xF9D10000, 2 MiB): first 1 MiB dmesg dump, second 1 MiB pmsg log */
	.ram_dump = 0xF9D10000, .ram_dump_size = 0x80000,
	.ram_log  = 0xF9E90000, .ram_log_size  = 0x80000,
	/* Keep loader watching on core 0 while XNU starts on bootcpu=2 so hangs flush to pstore */
	.log_other_cpu = 0,
	/* PMU syscon (0x11860000), SWRESET (+0x400) */
	.recovery_pmu = 0x11860000,
	.pmu_swreset = 0x400,
	.data_part = "USERDATA",
	/* Leave hardware WDT disarmed on initial Phase 2 bring-up until PMU WDT mask bit is verified */
	.exynos_wdt = 0,
	.parked_cores = 0x2,
	.affinity_unreliable = 1,
	/* Move XNUP payload out of modem_if (0xF0000000) into clean Bank 1 RAM above the framebuffer */
	.payload_home = 0xD0000000,
	/* Keep XNU and UEFI allocator out of ABOX/CP/pstore/GNSS/CHUB (0xE9400000-0xFFFFFFFF) and high EL2 */
	.keep_out = {
		{ 0xE9400000,    0x16C00000, "ABOX/CP/pstore/GNSS/CHUB" },
		{ 0x097DE00000ULL, 0x02200000, "EL2 earlymem" },
	},
	.extra_ram = a50s_extra_ram,
};

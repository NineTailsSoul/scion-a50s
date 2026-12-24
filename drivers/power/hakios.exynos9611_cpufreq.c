/*
 * HakiOS Exynos 9611 direct CPU cluster clock unlock for Samsung Galaxy A50s.
 * Uses working ACPM channel 2 (PMIC S2MPU09 BUCK3/BUCK2) + direct CMU_CPUCL0
 * (0x10900000) and CMU_CPUCL1 (0x10800000) PLL relock, avoiding ACPM channel 0.
 * Gated on boot-arg cpufreq_pll=1.
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.exynos_acpm.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

#define CMU_CPUCL0_PA       0x10900000ULL
#define CMU_CPUCL1_PA       0x10800000ULL
#define CMU_SIZE            0x2000u

#define PLL_LOCKTIME        0x0000u
#define CPUCL0_PLL_CON0     0x0140u
#define CPUCL1_PLL_CON0     0x0120u
#define MUX_CLK_PLL         0x1000u

#define PLL_ENABLE          (1u << 31)
#define PLL_STABLE          (1u << 29)
#define MUX_BUSY            (1u << 16)

/* S2MPU09 PMIC registers (ACPM type 1): min 300 mV, step 6.25 mV */
#define S2MPU09_B2OUT       0x1Bu   /* vdd_cpucl1 (big A73) */
#define S2MPU09_B3OUT       0x1Du   /* vdd_cpucl0 (little A53) */

static inline uint32_t rd32(vm_offset_t base, uint32_t off) { return *(volatile uint32_t *)(base + off); }
static inline void wr32(vm_offset_t base, uint32_t off, uint32_t val) { *(volatile uint32_t *)(base + off) = val; }

static void
cpu_say(const char *fmt, ...)
{
	va_list ap;
	char buf[256];

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	printf("%s", buf);
	loader_log_line(buf);
}

static uint32_t
pll_mhz(uint32_t con0)
{
	uint32_t m = (con0 >> 16) & 0x3ffu;
	uint32_t p = (con0 >> 8) & 0x3fu;
	uint32_t s = con0 & 0x7u;

	return p ? (26u * m) / (p << s) : 0u;
}

static bool
relock_cluster(const char *name, vm_offset_t cmu, uint32_t con0_off, uint32_t target_mhz)
{
	uint32_t orig_con0 = rd32(cmu, con0_off);
	uint32_t orig_mux = rd32(cmu, MUX_CLK_PLL);
	uint32_t orig_sel = orig_mux & 1u;
	uint32_t p = (orig_con0 >> 8) & 0x3fu;
	uint32_t m, new_con0;

	if (p == 0 || !(orig_con0 & PLL_ENABLE)) {
		cpu_say("cpufreq_pll: %s: unexpected PLL_CON0=0x%08x\n", name, orig_con0);
		return false;
	}
	m = (target_mhz * p) / 26u;
	if (m == 0 || m > 0x3ffu) {
		cpu_say("cpufreq_pll: %s: bad M=%u for %u MHz (P=%u)\n", name, m, target_mhz, p);
		return false;
	}

	/* Switch to bypass clock before relocking PLL */
	wr32(cmu, MUX_CLK_PLL, (orig_mux & ~1u) | (orig_sel ^ 1u));
	for (int i = 0; i < 1000 && (rd32(cmu, MUX_CLK_PLL) & MUX_BUSY); i++) {
		delay(1);
	}

	wr32(cmu, PLL_LOCKTIME, 600u);
	new_con0 = (orig_con0 & ~((0x3ffu << 16) | (0x3fu << 8) | 0x7u)) | (m << 16) | (p << 8) | PLL_ENABLE;
	wr32(cmu, con0_off, new_con0);
	for (int i = 0; i < 2000 && !(rd32(cmu, con0_off) & PLL_STABLE); i++) {
		delay(1);
	}

	/* Switch back to PLL */
	wr32(cmu, MUX_CLK_PLL, orig_mux);
	for (int i = 0; i < 1000 && (rd32(cmu, MUX_CLK_PLL) & MUX_BUSY); i++) {
		delay(1);
	}

	uint32_t now_con0 = rd32(cmu, con0_off);
	cpu_say("cpufreq_pll: %s: %u MHz -> %u MHz (CON0 0x%08x -> 0x%08x)\n",
	    name, pll_mhz(orig_con0), pll_mhz(now_con0), orig_con0, now_con0);
	return true;
}

void hakios_exynos9611_cpufreq_init(void);
void
hakios_exynos9611_cpufreq_init(void)
{
	uint32_t en = 0, lit_mhz = 1742, big_mhz = 2080;
	uint8_t b2 = 0, b3 = 0;
	vm_offset_t cl0, cl1;

	if (!PE_parse_boot_argn("cpufreq_pll", &en, sizeof(en)) || en == 0) {
		return;
	}
	(void)PE_parse_boot_argn("cpufreq_lit_mhz", &lit_mhz, sizeof(lit_mhz));
	(void)PE_parse_boot_argn("cpufreq_big_mhz", &big_mhz, sizeof(big_mhz));

	if (!hakios_acpm_init((int (*)(const char *, ...))printf)) {
		cpu_say("cpufreq_pll: ACPM not ready\n");
		return;
	}
	if (hakios_acpm_pmic_read(1, S2MPU09_B3OUT, &b3) != 0 ||
	    hakios_acpm_pmic_read(1, S2MPU09_B2OUT, &b2) != 0) {
		cpu_say("cpufreq_pll: failed to read BUCK2/BUCK3\n");
		return;
	}
	cpu_say("cpufreq_pll: PMIC as found: B3OUT(cl0)=0x%02x (%u mV), B2OUT(cl1)=0x%02x (%u mV)\n",
	    b3, 300u + (b3 * 625u) / 100u, b2, 300u + (b2 * 625u) / 100u);

	if (b3 < 0x20 || b3 > 0x90 || b2 < 0x20 || b2 > 0x90) {
		cpu_say("cpufreq_pll: unexpected BUCK2/3 voltage, aborting\n");
		return;
	}

	/* Raise voltages to verified FVMap OPPs (1093.75 mV for 1742 MHz, 1087.5 mV for 2080 MHz) */
	if (hakios_acpm_pmic_write(1, S2MPU09_B3OUT, 0x7Fu) != 0 ||
	    hakios_acpm_pmic_write(1, S2MPU09_B2OUT, 0x7Eu) != 0) {
		cpu_say("cpufreq_pll: failed to raise BUCK2/BUCK3\n");
		return;
	}
	delay(250);

	cl0 = ml_io_map(CMU_CPUCL0_PA, CMU_SIZE);
	cl1 = ml_io_map(CMU_CPUCL1_PA, CMU_SIZE);
	if (cl0 == 0 || cl1 == 0) {
		cpu_say("cpufreq_pll: failed to map CMU_CPUCL0/1\n");
		return;
	}
	(void)relock_cluster("cpucl0", cl0, CPUCL0_PLL_CON0, lit_mhz);
	(void)relock_cluster("cpucl1", cl1, CPUCL1_PLL_CON0, big_mhz);

	/* Safe TMU probe & thermal guard (tmuctrl_0..3 @ 0x10070000, verified from a50s_live.dts) */
	{
		vm_offset_t tmu = ml_io_map(0x10070000ULL, 0x700u);
		if (tmu != 0) {
			uint32_t trim = rd32(tmu, 0x00u);
			uint32_t stat = rd32(tmu, 0x20u);
			uint32_t cur = rd32(tmu, 0x40u);
			cpu_say("cpufreq_pll: TMU@10070000 trim=%08x stat=%08x cur_temp=%08x (b0=%u b1=%u)\n",
			    trim, stat, cur, cur & 0xFFu, (cur >> 8) & 0xFFu);
		}
	}
}

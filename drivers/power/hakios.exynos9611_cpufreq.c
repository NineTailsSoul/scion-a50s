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
#include <sys/sysctl.h>
#include <sys/systm.h>

extern bool hakios_s6e3ha8_is_asleep(void);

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

static vm_offset_t g_cl0, g_cl1, tmu_base;
static uint32_t g_lit_max = 1742, g_big_max = 2080;
static int g_tmu_max_c = 0;
SYSCTL_DECL(_kern_hakios);
SYSCTL_INT(_kern_hakios, OID_AUTO, tmu_c, CTLFLAG_RD | CTLFLAG_LOCKED, &g_tmu_max_c, 0, "Exynos 9611 TMU max temp C");

static int
tmu_read_c(vm_offset_t tmu, int idx)
{
	uint32_t trim_off = (idx < 8) ? (uint32_t)(idx * 4) : (uint32_t)(0x400 + (idx - 8) * 4);
	uint32_t trim = rd32(tmu, trim_off);
	uint32_t cur_off = (idx < 2) ? 0x40u : (idx < 5) ? 0x44u : 0x48u;
	uint32_t shift = (idx < 2) ? (uint32_t)(idx * 9) : (uint32_t)((idx - 2) * 9);
	uint32_t cur = (rd32(tmu, cur_off) >> shift) & 0x1FFu;
	int e1 = (int)(trim & 0x1FFu);
	int e2 = (int)((trim >> 9) & 0x1FFu);
	int cal = (int)((trim >> 23) & 1u);

	if (cal && e2 > e1) {
		return ((int)cur - e1) * (85 - 25) / (e2 - e1) + 25;
	}
	return (int)cur - e1 + 25;
}

static bool
set_cluster_opp(const char *name, vm_offset_t cmu, uint32_t con0_off, uint8_t pmic_reg,
    uint8_t volt_code, uint32_t mhz, uint32_t cur_mhz)
{
	if (mhz > cur_mhz) {
		if (hakios_acpm_pmic_write(1, pmic_reg, volt_code) != 0) {
			return false;
		}
		delay(150);
		return relock_cluster(name, cmu, con0_off, mhz);
	} else if (mhz < cur_mhz) {
		if (!relock_cluster(name, cmu, con0_off, mhz)) {
			return false;
		}
		delay(50);
		(void)hakios_acpm_pmic_write(1, pmic_reg, volt_code);
		return true;
	}
	return true;
}

static void
cpufreq_gov_thread(__unused void *arg, __unused wait_result_t wr)
{
	/* Level: 0 = full, 1 = warm (>=78 C), 2 = sleep or hot (>=85 C) */
	int level = 0, cool_ticks = 0;
	uint32_t cur_lit = g_lit_max, cur_big = g_big_max;

	for (;;) {
		IOSleep(1000);
		int max_c = 0;
		if (tmu_base != 0) {
			for (int i = 0; i < 4; i++) {
				int c = tmu_read_c(tmu_base, i);
				if (c > max_c) max_c = c;
			}
			g_tmu_max_c = max_c;
		}
		bool asleep = hakios_s6e3ha8_is_asleep();
		int want = level;
		if (asleep || max_c >= 85) {
			want = 2;
			cool_ticks = 0;
		} else if (max_c >= 78) {
			want = (level == 2 && max_c < 80) ? 1 : (level == 0 ? 1 : level);
			cool_ticks = 0;
		} else if (max_c < 70) {
			if (level == 2 && !asleep) {
				/* Immediate wake from panel_sleep when cool */
				want = 0;
				cool_ticks = 0;
			} else if (level == 1) {
				if (++cool_ticks >= 5) {
					want = 0;
					cool_ticks = 0;
				}
			}
		} else {
			cool_ticks = 0;
		}
		if (want != level) {
			uint32_t target_lit = (want == 2) ? 702u : (want == 1) ? 1456u : g_lit_max;
			uint8_t  v_lit      = (want == 2) ? 0x3Eu : (want == 1) ? 0x66u : 0x7Fu;
			uint32_t target_big = (want == 2) ? 936u : (want == 1) ? 1456u : g_big_max;
			uint8_t  v_big      = (want == 2) ? 0x3Eu : (want == 1) ? 0x52u : 0x7Eu;
			(void)set_cluster_opp("cpucl0", g_cl0, CPUCL0_PLL_CON0, S2MPU09_B3OUT, v_lit, target_lit, cur_lit);
			(void)set_cluster_opp("cpucl1", g_cl1, CPUCL1_PLL_CON0, S2MPU09_B2OUT, v_big, target_big, cur_big);
			cur_lit = target_lit;
			cur_big = target_big;
			level = want;
			cpu_say("cpufreq_gov: level=%d (%s, max=%d C) -> cl0=%u MHz, cl1=%u MHz\n",
			    level, asleep ? "panel_sleep" : "thermal", max_c, cur_lit, cur_big);
		}
	}
}

void hakios_exynos9611_cpufreq_init(void);
void
hakios_exynos9611_cpufreq_init(void)
{
	uint32_t en = 0, gov = 0, lit_mhz = 1742, big_mhz = 2080;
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

	/* Safe TMU probe & thermal guard (tmuctrl_0..3 @ 0x10070000, verified from a50s_live.dts + exynos_tmu.c) */
	tmu_base = ml_io_map(0x10070000ULL, 0x700u);
	if (tmu_base != 0) {
		int t[4];
		for (int i = 0; i < 4; i++) {
			t[i] = tmu_read_c(tmu_base, i);
			if (t[i] > g_tmu_max_c) {
				g_tmu_max_c = t[i];
			}
		}
		cpu_say("cpufreq_pll: TMU@10070000 calibrated C: s0=%d s1=%d s2=%d s3=%d (max=%d C)\n",
		    t[0], t[1], t[2], t[3], g_tmu_max_c);
	}

	(void)PE_parse_boot_argn("cpufreq_gov", &gov, sizeof(gov));
	if (gov != 0) {
		g_cl0 = cl0;
		g_cl1 = cl1;
		g_lit_max = lit_mhz;
		g_big_max = big_mhz;
		thread_t th;
		if (kernel_thread_start(cpufreq_gov_thread, NULL, &th) == KERN_SUCCESS) {
			thread_deallocate(th);
			cpu_say("cpufreq_gov=1: thermal throttle (75/85 C) + panel_sleep clock drop enabled\n");
		}
	}
}

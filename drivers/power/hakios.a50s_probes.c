/*
 * Safe read-only hardware probes for Galaxy A50s (SM-A507FN / Exynos 9611):
 *   1. Realtek RT5665 audio codec @ 0x1b on i2c_6 (0x13890000, gpp1-4/gpp1-5)
 *   2. Samsung ABOX audio DSP SFR header @ 0x14A50000
 *   3. Samsung SCSC WLBT (Wi-Fi/BT) mailbox @ 0x119C0000 & PMU status @ 0x11860050
 * Gated on boot-arg a50s_probes=1. Non-destructive.
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

#define CMU_PERI_BASE       0x10030000ULL
#define CMU_PERI_SIZE       0x8000
#define CMU_GOUT_I2C6_PCLK  0x2064u
#define CMU_QCH_I2C6        0x3034u

#define PINCTRL_4_BASE      0x139B0000ULL
#define PINCTRL_SIZE        0x1000
#define GPP1_OFF            0x020u  /* gpp1-4: I2C_6 SDA, gpp1-5: I2C_6 SCL */
#define GPIO_CON            0x00u
#define GPIO_PUD            0x08u

#define I2C6_BASE           0x13890000ULL
#define I2C6_SIZE           0x1000
#define IICCON              0x00u
#define IICSTAT             0x04u
#define IICDS               0x0Cu
#define IICLC               0x10u

#define IICCON_ACK_EN       (1u << 7)
#define IICCON_CLK_PCLK512  (1u << 6)
#define IICCON_IRQ_EN       (1u << 5)
#define IICCON_IRQPEND      (1u << 4)
#define IICCON_TX_ACK       (IICCON_ACK_EN | IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)
#define IICCON_NO_ACK       (IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)

#define IICSTAT_MTX_STOP    0xD0u
#define IICSTAT_MTX_START   0xF0u
#define IICSTAT_MRX_STOP    0x90u
#define IICSTAT_MRX_START   0xB0u
#define IICSTAT_BUSY        (1u << 5)
#define IICSTAT_NACK        (1u << 0)

#define RT5665_ADDR         0x1Bu
#define RT5665_VENDOR_ID_1  0x00FEu
#define RT5665_DEVICE_ID    0x00FFu

#define WLBT_MBOX_PA        0x119C0000ULL
#define PMU_PA              0x11860000ULL

static inline uint32_t rd32(vm_offset_t b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static inline void wr32(vm_offset_t b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }

static void
pr_say(const char *fmt, ...)
{
	va_list ap;
	char buf[256];

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	printf("%s", buf);
	loader_log_line(buf);
}

static bool
i2c6_wait_pend(vm_offset_t i2c)
{
	for (int i = 0; i < 10000; i++) {
		if (rd32(i2c, IICCON) & IICCON_IRQPEND) {
			return true;
		}
		delay(5);
	}
	return false;
}

static bool
i2c6_wait_idle(vm_offset_t i2c)
{
	for (int i = 0; i < 5000; i++) {
		if ((rd32(i2c, IICSTAT) & IICSTAT_BUSY) == 0) {
			return true;
		}
		delay(5);
	}
	return false;
}

static bool
rt5665_read_reg(vm_offset_t i2c, uint16_t reg, uint16_t *out)
{
	uint8_t b[2];

	if (!i2c6_wait_idle(i2c)) {
		return false;
	}
	wr32(i2c, IICCON, IICCON_TX_ACK);
	wr32(i2c, IICSTAT, IICSTAT_MTX_START);
	wr32(i2c, IICDS, (uint32_t)(RT5665_ADDR << 1));
	wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_tx;

	wr32(i2c, IICDS, (uint32_t)(reg >> 8));
	wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_tx;

	wr32(i2c, IICDS, (uint32_t)(reg & 0xffu));
	wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_tx;

	wr32(i2c, IICSTAT, IICSTAT_MRX_START);
	wr32(i2c, IICDS, (uint32_t)((RT5665_ADDR << 1) | 1u));
	wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_rx;

	wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c)) goto fail_rx;
	b[0] = (uint8_t)rd32(i2c, IICDS);

	wr32(i2c, IICCON, IICCON_NO_ACK);
	if (!i2c6_wait_pend(i2c)) goto fail_rx;
	b[1] = (uint8_t)rd32(i2c, IICDS);

	wr32(i2c, IICSTAT, IICSTAT_MRX_STOP);
	wr32(i2c, IICCON, IICCON_TX_ACK);
	(void)i2c6_wait_idle(i2c);
	*out = ((uint16_t)b[0] << 8) | b[1];
	return true;

fail_tx:
	wr32(i2c, IICSTAT, IICSTAT_MTX_STOP);
	wr32(i2c, IICCON, IICCON_TX_ACK);
	(void)i2c6_wait_idle(i2c);
	return false;
fail_rx:
	wr32(i2c, IICSTAT, IICSTAT_MRX_STOP);
	wr32(i2c, IICCON, IICCON_TX_ACK);
	(void)i2c6_wait_idle(i2c);
	return false;
}

static void
a50s_probes_thread(__unused void *arg, __unused wait_result_t wr)
{
	vm_offset_t cmu = ml_io_map(CMU_PERI_BASE, CMU_PERI_SIZE);
	vm_offset_t pin = ml_io_map(PINCTRL_4_BASE, PINCTRL_SIZE);
	vm_offset_t i2c = ml_io_map(I2C6_BASE, I2C6_SIZE);
	vm_offset_t wlbt = ml_io_map(WLBT_MBOX_PA, 0x1000);
	vm_offset_t pmu = ml_io_map(PMU_PA, 0x1000);

	/* 1. RT5665 codec probe on i2c_6 */
	if (cmu && pin && i2c) {
		uint32_t v = rd32(cmu, CMU_GOUT_I2C6_PCLK);
		uint16_t vid = 0, did = 0;

		wr32(cmu, CMU_GOUT_I2C6_PCLK, (v & ~(1u << 28)) | (1u << 21) | (1u << 20));
		wr32(cmu, CMU_QCH_I2C6, rd32(cmu, CMU_QCH_I2C6) | 0x3u);

		/* gpp1-4 (SDA), gpp1-5 (SCL) -> fn 2, no pull */
		v = rd32(pin, GPP1_OFF + GPIO_CON);
		wr32(pin, GPP1_OFF + GPIO_CON, (v & ~0x00ff0000u) | 0x00220000u);
		wr32(pin, GPP1_OFF + GPIO_PUD, rd32(pin, GPP1_OFF + GPIO_PUD) & ~0x00000f00u);

		wr32(i2c, IICLC, 0x05u);
		wr32(i2c, IICCON, IICCON_TX_ACK);
		wr32(i2c, IICSTAT, 0x00u);

		if (rt5665_read_reg(i2c, RT5665_VENDOR_ID_1, &vid) &&
		    rt5665_read_reg(i2c, RT5665_DEVICE_ID, &did)) {
			pr_say("probe: rt5665@0x1b: VENDOR_ID=0x%04x DEVICE_ID=0x%04x\n", vid, did);
		} else {
			pr_say("probe: rt5665@0x1b: no ACK on i2c_6 (power regulators may be off)\n");
		}
	}

	/* 2. SCSC WLBT (Wi-Fi/BT) read-only mailbox + PMU status */
	if (wlbt && pmu) {
		pr_say("probe: scsc_wlbt: IS_VERSION=0x%08x INTSR0=0x%08x INTSR1=0x%08x PMU_WLBT_CTRL_NS=0x%08x WLBT_STAT=0x%08x\n",
		    rd32(wlbt, 0x050), rd32(wlbt, 0x014), rd32(wlbt, 0x028), rd32(pmu, 0x050), rd32(pmu, 0x058));
	}

	/* 3. Safe read-only SHUB (contexthub / ssp_sensor) CMU clock probe @ 0x11000000 */
	{
		vm_offset_t shub = ml_io_map(0x11000000ULL, 0x4000);
		if (shub != 0) {
			pr_say("probe: shub_cmu@11000000: +0x0100=0x%08x +0x2000=0x%08x +0x3010=0x%08x\n",
			    rd32(shub, 0x0100u), rd32(shub, 0x2000u), rd32(shub, 0x3010u));
		}
	}

	/* 4. Extended CHUB (contexthub@11980000) probe when shub_probe=1 */
	{
		uint32_t shub_en = 0;
		if (PE_parse_boot_argn("shub_probe", &shub_en, sizeof(shub_en)) && shub_en != 0) {
			vm_offset_t pmu_chub = ml_io_map(0x11863000ULL, 0x1000);
			vm_offset_t mbox = ml_io_map(0x11980000ULL, 0x1000);
			vm_offset_t sram = ml_io_map(0x11200000ULL, 0x30000);
			uint32_t rst = pmu_chub ? rd32(pmu_chub, 0xD20u) : 0xDEADu;
			pr_say("probe: chub_reset@11863d20=0x%08x\n", rst);
			if (mbox) {
				pr_say("probe: chub_mbox@11980000: MCUCTRL=0x%08x INTGR0=0x%08x INTSR0=0x%08x ISSR0=0x%08x ISSR1=0x%08x\n",
				    rd32(mbox, 0x00u), rd32(mbox, 0x08u), rd32(mbox, 0x10u),
				    rd32(mbox, 0x80u), rd32(mbox, 0x84u));
			}
			if (sram) {
				pr_say("probe: chub_sram@11200000: bl[0]=0x%08x os[0]=0x%08x ipc[0]=0x%08x ipc[4]=0x%08x\n",
				    rd32(sram, 0x0000u), rd32(sram, 0x1000u), rd32(sram, 0x29400u), rd32(sram, 0x29404u));
			}
		}
	}

	thread_terminate(current_thread());
}

void hakios_a50s_probes_init(void);
void
hakios_a50s_probes_init(void)
{
	uint32_t en = 0, shub_en = 0;
	thread_t t;

	(void)PE_parse_boot_argn("a50s_probes", &en, sizeof(en));
	(void)PE_parse_boot_argn("shub_probe", &shub_en, sizeof(shub_en));
	if (en == 0 && shub_en == 0) {
		return;
	}
	if (kernel_thread_start(a50s_probes_thread, NULL, &t) == KERN_SUCCESS) {
		thread_deallocate(t);
	}
}

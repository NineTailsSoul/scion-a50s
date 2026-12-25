/*
 * HakiOS Silicon Mitus SM5713 fuelgauge & charger driver for Samsung Galaxy A50s.
 * Reads SOC, voltage, current, temperature (0x71) and VBUS/charging status (0x49)
 * over s3c2440-i2c (i2c_1 @ 0x13840000, gpp0-2/gpp0-3), and reports to
 * hakios_battery_report(). Gated on boot-arg sm5713=1.
 */

#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.input.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

#define CMU_PERI_BASE       0x10030000ULL
#define CMU_PERI_SIZE       0x8000
#define CMU_GOUT_I2C1_PCLK  0x2050
#define CMU_QCH_I2C1        0x3020

#define PINCTRL_4_BASE      0x139B0000ULL
#define PINCTRL_SIZE        0x1000
#define GPP0_OFF            0x000   /* gpp0-2: I2C_1 SDA, gpp0-3: I2C_1 SCL */
#define GPIO_CON            0x00
#define GPIO_PUD            0x08

#define I2C1_BASE           0x13840000ULL
#define I2C1_SIZE           0x1000
#define IICCON              0x00
#define IICSTAT             0x04
#define IICDS               0x0C
#define IICLC               0x10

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

#define SM5713_CHG_ADDR     0x49u   /* 0x92 >> 1 */
#define SM5713_FG_ADDR      0x71u   /* 0xE2 >> 1 */

#define SM5713_CHG_STATUS1  0x0Du
#define SM5713_CHG_STATUS2  0x0Eu
#define SM5713_CHG_CNTL2    0x14u
#define SM5713_CHG_BSTCNTL1 0x23u
#define SM5713_CHG_FLED1CNTL1 0x41u
#define SM5713_CHG_FLED1CNTL2 0x42u

#define SM5713_FG_DEVICE_ID 0x00u
#define SM5713_FG_SOC       0x05u
#define SM5713_FG_VBAT      0x07u
#define SM5713_FG_CURRENT   0x08u
#define SM5713_FG_TEMP      0x09u

static vm_offset_t g_cmu, g_pinctrl4, g_i2c1;
static lck_grp_t *g_sm_lck_grp;
static lck_mtx_t *g_sm_mtx;

static inline uint32_t rd32(vm_offset_t base, uint32_t off) { return *(volatile uint32_t *)(base + off); }
static inline void wr32(vm_offset_t base, uint32_t off, uint32_t val) { *(volatile uint32_t *)(base + off) = val; }

static void
sm_say(const char *fmt, ...)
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
i2c_wait_pend(void)
{
	for (int i = 0; i < 10000; i++) {
		if (rd32(g_i2c1, IICCON) & IICCON_IRQPEND) {
			return true;
		}
		delay(5);
	}
	return false;
}

static bool
i2c_wait_idle(void)
{
	for (int i = 0; i < 5000; i++) {
		if ((rd32(g_i2c1, IICSTAT) & IICSTAT_BUSY) == 0) {
			return true;
		}
		delay(5);
	}
	return false;
}

static void
i2c_stop_mtx(void)
{
	wr32(g_i2c1, IICSTAT, IICSTAT_MTX_STOP);
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	(void)i2c_wait_idle();
}

static void
i2c_stop_mrx(void)
{
	wr32(g_i2c1, IICSTAT, IICSTAT_MRX_STOP);
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	(void)i2c_wait_idle();
}

static bool
i2c_read_bytes(uint8_t addr7, uint8_t reg, uint8_t *buf, size_t len)
{
	if (!i2c_wait_idle()) {
		return false;
	}
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	wr32(g_i2c1, IICSTAT, IICSTAT_MTX_START);
	wr32(g_i2c1, IICDS, (uint32_t)(addr7 << 1));
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	if (!i2c_wait_pend() || (rd32(g_i2c1, IICSTAT) & IICSTAT_NACK)) {
		i2c_stop_mtx();
		return false;
	}
	wr32(g_i2c1, IICDS, reg);
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	if (!i2c_wait_pend() || (rd32(g_i2c1, IICSTAT) & IICSTAT_NACK)) {
		i2c_stop_mtx();
		return false;
	}
	wr32(g_i2c1, IICSTAT, IICSTAT_MRX_START);
	wr32(g_i2c1, IICDS, (uint32_t)((addr7 << 1) | 1u));
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	if (!i2c_wait_pend() || (rd32(g_i2c1, IICSTAT) & IICSTAT_NACK)) {
		i2c_stop_mrx();
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		bool last = (i + 1 == len);
		wr32(g_i2c1, IICCON, last ? IICCON_NO_ACK : IICCON_TX_ACK);
		if (!i2c_wait_pend()) {
			i2c_stop_mrx();
			return false;
		}
		buf[i] = (uint8_t)rd32(g_i2c1, IICDS);
	}
	i2c_stop_mrx();
	return true;
}

static bool
sm_read_word(uint8_t addr7, uint8_t reg, uint16_t *out)
{
	uint8_t b[2];
	bool ok;

	if (g_sm_mtx) lck_mtx_lock(g_sm_mtx);
	ok = i2c_read_bytes(addr7, reg, b, 2);
	if (g_sm_mtx) lck_mtx_unlock(g_sm_mtx);
	if (!ok) {
		return false;
	}
	*out = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
	return true;
}

static bool
sm_read_byte(uint8_t addr7, uint8_t reg, uint8_t *out)
{
	bool ok;

	if (g_sm_mtx) lck_mtx_lock(g_sm_mtx);
	ok = i2c_read_bytes(addr7, reg, out, 1);
	if (g_sm_mtx) lck_mtx_unlock(g_sm_mtx);
	return ok;
}

static bool
i2c_write_byte(uint8_t addr7, uint8_t reg, uint8_t val)
{
	if (!i2c_wait_idle()) {
		return false;
	}
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	wr32(g_i2c1, IICSTAT, IICSTAT_MTX_START);
	wr32(g_i2c1, IICDS, (uint32_t)(addr7 << 1));
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	if (!i2c_wait_pend() || (rd32(g_i2c1, IICSTAT) & IICSTAT_NACK)) {
		i2c_stop_mtx();
		return false;
	}
	wr32(g_i2c1, IICDS, reg);
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	if (!i2c_wait_pend() || (rd32(g_i2c1, IICSTAT) & IICSTAT_NACK)) {
		i2c_stop_mtx();
		return false;
	}
	wr32(g_i2c1, IICDS, val);
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	if (!i2c_wait_pend() || (rd32(g_i2c1, IICSTAT) & IICSTAT_NACK)) {
		i2c_stop_mtx();
		return false;
	}
	i2c_stop_mtx();
	return true;
}

bool hakios_sm5713_is_ready(void);
bool
hakios_sm5713_is_ready(void)
{
	return g_i2c1 != 0;
}

bool hakios_sm5713_fled_torch(bool on);
bool
hakios_sm5713_fled_torch(bool on)
{
	static uint8_t saved_cntl2;
	static bool have_saved_cntl2;
	uint8_t c1 = 0, c2 = 0, cntl2 = 0, bst = 0, st1 = 0;
	bool ok = true;

	if (g_i2c1 == 0) {
		return false;
	}
	if (g_sm_mtx) lck_mtx_lock(g_sm_mtx);
	if (on) {
		(void)i2c_read_bytes(SM5713_CHG_ADDR, SM5713_CHG_STATUS1, &st1, 1);
		if (i2c_read_bytes(SM5713_CHG_ADDR, SM5713_CHG_CNTL2, &cntl2, 1)) {
			if (!have_saved_cntl2) {
				saved_cntl2 = cntl2;
				have_saved_cntl2 = true;
			}
			/* VBUS=0 -> OP_MODE_FLASH_BOOST (0x8), VBUS=1 -> OP_MODE_CHG_ON_VBUS (0x5) */
			if ((st1 & 0x01u) == 0) {
				if (i2c_read_bytes(SM5713_CHG_ADDR, SM5713_CHG_BSTCNTL1, &bst, 1)) {
					bst = (uint8_t)((bst & ~0xFu) | 0x1u); /* BSTOUT_4500mV */
					(void)i2c_write_byte(SM5713_CHG_ADDR, SM5713_CHG_BSTCNTL1, bst);
				}
				cntl2 = (uint8_t)((cntl2 & ~0xFu) | 0x8u);
				(void)i2c_write_byte(SM5713_CHG_ADDR, SM5713_CHG_CNTL2, cntl2);
			}
		}
		if (!i2c_read_bytes(SM5713_CHG_ADDR, SM5713_CHG_FLED1CNTL2, &c2, 1)) {
			ok = false;
		} else {
			c2 = (uint8_t)((c2 & ~(0x7u << 4)) | (0x4u << 4)); /* torch-brightness = 0x04 */
			ok = i2c_write_byte(SM5713_CHG_ADDR, SM5713_CHG_FLED1CNTL2, c2);
		}
		if (ok && i2c_read_bytes(SM5713_CHG_ADDR, SM5713_CHG_FLED1CNTL1, &c1, 1)) {
			c1 = (uint8_t)((c1 & ~0x3u) | 0x3u); /* FLED_MODE_EXTERNAL */
			ok = i2c_write_byte(SM5713_CHG_ADDR, SM5713_CHG_FLED1CNTL1, c1);
		} else {
			ok = false;
		}
	} else {
		if (i2c_read_bytes(SM5713_CHG_ADDR, SM5713_CHG_FLED1CNTL1, &c1, 1)) {
			c1 = (uint8_t)(c1 & ~0x3u); /* FLED_MODE_OFF */
			ok = i2c_write_byte(SM5713_CHG_ADDR, SM5713_CHG_FLED1CNTL1, c1);
		} else {
			ok = false;
		}
		if (have_saved_cntl2) {
			(void)i2c_write_byte(SM5713_CHG_ADDR, SM5713_CHG_CNTL2, saved_cntl2);
			have_saved_cntl2 = false;
		}
	}
	if (g_sm_mtx) lck_mtx_unlock(g_sm_mtx);
	return ok;
}

static void
sm5713_hw_init(void)
{
	uint32_t v;

	/* Enable I2C_1 PCLK gate & QCH */
	v = rd32(g_cmu, CMU_GOUT_I2C1_PCLK);
	v = (v & ~(1u << 28)) | (1u << 21) | (1u << 20);
	wr32(g_cmu, CMU_GOUT_I2C1_PCLK, v);
	v = rd32(g_cmu, CMU_QCH_I2C1);
	v |= 0x3u;
	wr32(g_cmu, CMU_QCH_I2C1, v);

	/* gpp0-2 (SDA) and gpp0-3 (SCL) -> function 2, no pull */
	v = rd32(g_pinctrl4, GPP0_OFF + GPIO_CON);
	v = (v & ~0xff00u) | 0x2200u;
	wr32(g_pinctrl4, GPP0_OFF + GPIO_CON, v);
	v = rd32(g_pinctrl4, GPP0_OFF + GPIO_PUD);
	v &= ~0x00f0u;
	wr32(g_pinctrl4, GPP0_OFF + GPIO_PUD, v);

	wr32(g_i2c1, IICLC, 0x05u);
	wr32(g_i2c1, IICCON, IICCON_TX_ACK);
	wr32(g_i2c1, IICSTAT, 0x00u);
}

static void
sm5713_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint16_t dev_id = 0, soc_raw = 0, vbat_raw = 0, curr_raw = 0, temp_raw = 0;
	uint8_t st1 = 0, st2 = 0;
	int last_pct = -1, last_ext = -1, last_st = -1;

	g_cmu = ml_io_map(CMU_PERI_BASE, CMU_PERI_SIZE);
	g_pinctrl4 = ml_io_map(PINCTRL_4_BASE, PINCTRL_SIZE);
	g_i2c1 = ml_io_map(I2C1_BASE, I2C1_SIZE);
	if (g_cmu == 0 || g_pinctrl4 == 0 || g_i2c1 == 0) {
		sm_say("sm5713: failed to map I2C_1 MMIO\n");
		thread_terminate(current_thread());
		return;
	}
	g_sm_lck_grp = lck_grp_alloc_init("sm5713", LCK_GRP_ATTR_NULL);
	g_sm_mtx = lck_mtx_alloc_init(g_sm_lck_grp, LCK_ATTR_NULL);
	sm5713_hw_init();
	if (!sm_read_word(SM5713_FG_ADDR, SM5713_FG_DEVICE_ID, &dev_id)) {
		sm_say("sm5713: FG probe failed on i2c_1 (0x71)\n");
		thread_terminate(current_thread());
		return;
	}
	sm_say("sm5713: FG device_id=0x%04x on i2c_1 (0x71/0x49)\n", dev_id);

	for (;;) {
		if (sm_read_word(SM5713_FG_ADDR, SM5713_FG_SOC, &soc_raw) &&
		    sm_read_word(SM5713_FG_ADDR, SM5713_FG_VBAT, &vbat_raw) &&
		    sm_read_word(SM5713_FG_ADDR, SM5713_FG_CURRENT, &curr_raw) &&
		    sm_read_word(SM5713_FG_ADDR, SM5713_FG_TEMP, &temp_raw) &&
		    sm_read_byte(SM5713_CHG_ADDR, SM5713_CHG_STATUS1, &st1) &&
		    sm_read_byte(SM5713_CHG_ADDR, SM5713_CHG_STATUS2, &st2)) {
			int tenths = (soc_raw & 0x8000u) ? 0 :
			    (int)(((soc_raw & 0x7f00u) >> 8) * 10u + ((soc_raw & 0x00ffu) * 10u) / 256u);
			int pct_h = tenths * 10;
			int mv = (int)(((vbat_raw & 0x3fffu) * 1000u) >> 11);
			int ma = (int)(((curr_raw & 0x3fffu) * 1000u) >> 11);
			int temp_t = (int)(((temp_raw & 0x7ff0u) * 10u) >> 8);
			int ext = (st1 & 0x01u) ? 1 : 0;
			int status = (st2 & (1u << 5)) ? 4 : (st2 & (1u << 3)) ? 1 : ext ? 3 : 2;
			struct hakios_battery_state b = { 0 };

			if (pct_h < 0) pct_h = 0;
			if (pct_h > 10000) pct_h = 10000;
			if (curr_raw & 0x8000u) ma = -ma;
			if (temp_raw & 0x8000u) temp_t = -temp_t;

			b.size = sizeof(b);
			b.percent_hundredths = pct_h;
			b.voltage_uv = mv * 1000;
			b.current_ua = ma * 1000;
			b.temperature_hundredths = temp_t * 10;
			b.present = 1;
			b.external = ext;
			b.status = status;
			b.design_uah = 4000000;
			b.full_uah = 4000000;
			b.charge_uah = (int32_t)((int64_t)4000000 * pct_h / 10000);
			if (ext) {
				b.usb_type = 1;
				b.usb_voltage_uv = 5000000;
				b.usb_current_ua = 1500000;
			}
			hakios_battery_report(&b);

			int pct = (pct_h + 50) / 100;
			if (pct != last_pct || ext != last_ext || status != last_st) {
				sm_say("sm5713: soc=%d%% (%d mV, %d mA, %d.%d C) ext=%d status=%d\n",
				    pct, mv, ma, temp_t / 10, temp_t < 0 ? -(temp_t % 10) : (temp_t % 10),
				    ext, status);
				last_pct = pct;
				last_ext = ext;
				last_st = status;
			}
		}
		delay_for_interval(2000, NSEC_PER_MSEC);
	}
}

void hakios_sm5713_init(void);
void
hakios_sm5713_init(void)
{
	uint32_t en = 0;
	thread_t thread;

	if (!PE_parse_boot_argn("sm5713", &en, sizeof(en)) || en == 0) {
		return;
	}
	if (kernel_thread_start(sm5713_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

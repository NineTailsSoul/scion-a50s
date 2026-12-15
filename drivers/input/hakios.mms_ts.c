/*
 * HakiOS Melfas mms_ts (MSS100 / MIP4) I2C probe for Samsung Galaxy A50s.
 * Step 1: read-only identification probe (product name and firmware version).
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

/* Verified physical bases (Exynos 9611 / SM-A507FN) */
#define CMU_PERI_BASE       0x13800000ULL
#define CMU_PERI_SIZE       0x4000
#define CMU_GOUT_I2C4_PCLK  0x2058
#define CMU_QCH_I2C4        0x3028

#define PINCTRL_4_BASE      0x139B0000ULL
#define PINCTRL_0_BASE      0x11850000ULL
#define PINCTRL_SIZE        0x1000

/* Exynos 9611 pin bank offsets within pinctrl blocks */
#define GPP1_OFF            0x020   /* gpp1-0: I2C_4 SDA, gpp1-1: I2C_4 SCL */
#define GPG3_OFF            0x120   /* gpg3-1: tsp_ldo_en (3.0 V) */
#define GPA0_OFF            0x020   /* gpa0-0: mms_ts INT (read-only here) */

#define GPIO_CON            0x00
#define GPIO_DAT            0x04
#define GPIO_PUD            0x08

/* Samsung s3c2440-i2c (i2c_4) */
#define I2C4_BASE           0x13870000ULL
#define I2C4_SIZE           0x1000
#define IICCON              0x00
#define IICSTAT             0x04
#define IICADD              0x08
#define IICDS               0x0C
#define IICLC               0x10

#define IICCON_ACK_EN       (1u << 7)
#define IICCON_CLK_PCLK512  (1u << 6)
#define IICCON_IRQ_EN       (1u << 5)
#define IICCON_IRQPEND      (1u << 4)
/* ACK_EN | PCLK/512 | IRQ_EN | prescaler=3 -> conservative <= 400 kHz */
#define IICCON_TX_ACK       (IICCON_ACK_EN | IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)
#define IICCON_NO_ACK       (IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)

#define IICSTAT_MTX_STOP    0xD0u
#define IICSTAT_MTX_START   0xF0u
#define IICSTAT_MRX_STOP    0x90u
#define IICSTAT_MRX_START   0xB0u
#define IICSTAT_BUSY        (1u << 5)
#define IICSTAT_NACK        (1u << 0)

#define MMS_TS_ADDR         0x48u
#define MMS_REG_PROD_HI     0x01u
#define MMS_REG_PROD_LO     0x00u
#define MMS_REG_FW_HI       0x01u
#define MMS_REG_FW_LO       0x20u

static inline uint32_t
mmio_r32(vm_offset_t base, uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile("dmb ld" ::: "memory");
	return v;
}

static inline void
mmio_w32(vm_offset_t base, uint32_t off, uint32_t val)
{
	__asm__ volatile("dmb st" ::: "memory");
	*(volatile uint32_t *)(base + off) = val;
	__asm__ volatile("dmb st" ::: "memory");
}

static void
mms_msleep(uint32_t ms)
{
	delay_for_interval(ms, NSEC_PER_MSEC);
}

static int
i2c_wait_idle(vm_offset_t i2c)
{
	for (int i = 0; i < 2000; i++) {
		if ((mmio_r32(i2c, IICSTAT) & IICSTAT_BUSY) == 0) {
			return 0;
		}
		delay(10);
	}
	return -1;
}

static int
i2c_wait_irqpend(vm_offset_t i2c)
{
	for (int i = 0; i < 10000; i++) {
		if ((mmio_r32(i2c, IICCON) & IICCON_IRQPEND) != 0) {
			return 0;
		}
		delay(5);
	}
	return -1;
}

static void
i2c_force_stop(vm_offset_t i2c, uint32_t stop_stat, uint32_t con_val)
{
	mmio_w32(i2c, IICSTAT, stop_stat);
	mmio_w32(i2c, IICCON, con_val);
	(void)i2c_wait_idle(i2c);
}

static void
i2c_init_ctrl(vm_offset_t i2c)
{
	uint32_t stat = mmio_r32(i2c, IICSTAT);
	if ((stat & IICSTAT_BUSY) != 0) {
		uint32_t stop_mode = (stat & 0x40u) ? IICSTAT_MTX_STOP : IICSTAT_MRX_STOP;
		i2c_force_stop(i2c, stop_mode, IICCON_NO_ACK);
	}
	mmio_w32(i2c, IICCON, IICCON_TX_ACK);
	mmio_w32(i2c, IICSTAT, 0x00u);
	/* Filter enable (bit 2) + 15-clk SDA delay (bits 1:0 = 3) */
	mmio_w32(i2c, IICLC, 0x07u);
}

static int
i2c_write_read(vm_offset_t i2c, uint8_t addr,
    const uint8_t *wbuf, size_t wlen,
    uint8_t *rbuf, size_t rlen,
    const char **fail_stage)
{
	if (i2c_wait_idle(i2c) != 0) {
		*fail_stage = "idle_pre";
		return -1;
	}

	/* Master TX: send 2-byte MIP4 register address */
	mmio_w32(i2c, IICCON, IICCON_TX_ACK);
	mmio_w32(i2c, IICSTAT, IICSTAT_MTX_STOP);
	mmio_w32(i2c, IICDS, (uint32_t)((addr << 1) | 0u));
	delay(2);
	mmio_w32(i2c, IICSTAT, IICSTAT_MTX_START);

	if (i2c_wait_irqpend(i2c) != 0) {
		*fail_stage = "tx_addr_tmo";
		i2c_force_stop(i2c, IICSTAT_MTX_STOP, IICCON_NO_ACK);
		return -2;
	}
	if ((mmio_r32(i2c, IICSTAT) & IICSTAT_NACK) != 0) {
		*fail_stage = "tx_addr_nack";
		i2c_force_stop(i2c, IICSTAT_MTX_STOP, IICCON_NO_ACK);
		return -3;
	}

	for (size_t i = 0; i < wlen; i++) {
		mmio_w32(i2c, IICDS, wbuf[i]);
		delay(2);
		mmio_w32(i2c, IICCON, IICCON_TX_ACK);
		if (i2c_wait_irqpend(i2c) != 0) {
			*fail_stage = "tx_data_tmo";
			i2c_force_stop(i2c, IICSTAT_MTX_STOP, IICCON_NO_ACK);
			return -4;
		}
		if ((mmio_r32(i2c, IICSTAT) & IICSTAT_NACK) != 0) {
			*fail_stage = "tx_data_nack";
			i2c_force_stop(i2c, IICSTAT_MTX_STOP, IICCON_NO_ACK);
			return -5;
		}
	}

	/* Repeated START into Master RX while IRQPEND holds SCL low */
	mmio_w32(i2c, IICSTAT, IICSTAT_MRX_STOP);
	mmio_w32(i2c, IICDS, (uint32_t)((addr << 1) | 1u));
	delay(2);
	mmio_w32(i2c, IICSTAT, IICSTAT_MRX_START);
	mmio_w32(i2c, IICCON, IICCON_TX_ACK);

	if (i2c_wait_irqpend(i2c) != 0) {
		*fail_stage = "rx_addr_tmo";
		i2c_force_stop(i2c, IICSTAT_MRX_STOP, IICCON_NO_ACK);
		return -6;
	}
	if ((mmio_r32(i2c, IICSTAT) & IICSTAT_NACK) != 0) {
		*fail_stage = "rx_addr_nack";
		i2c_force_stop(i2c, IICSTAT_MRX_STOP, IICCON_NO_ACK);
		return -7;
	}

	for (size_t i = 0; i < rlen; i++) {
		uint32_t con = (i + 1u == rlen) ? IICCON_NO_ACK : IICCON_TX_ACK;
		mmio_w32(i2c, IICCON, con);
		if (i2c_wait_irqpend(i2c) != 0) {
			*fail_stage = "rx_data_tmo";
			i2c_force_stop(i2c, IICSTAT_MRX_STOP, IICCON_NO_ACK);
			return -8;
		}
		rbuf[i] = (uint8_t)(mmio_r32(i2c, IICDS) & 0xFFu);
	}

	i2c_force_stop(i2c, IICSTAT_MRX_STOP, IICCON_NO_ACK);
	return 0;
}

static int
mms_read_reg(vm_offset_t i2c, uint8_t reg_hi, uint8_t reg_lo,
    uint8_t *rbuf, size_t rlen)
{
	uint8_t wbuf[2] = { reg_hi, reg_lo };
	const char *stage = "ok";
	int err = -1;

	for (int attempt = 1; attempt <= 3; attempt++) {
		err = i2c_write_read(i2c, MMS_TS_ADDR, wbuf, sizeof(wbuf), rbuf, rlen, &stage);
		if (err == 0) {
			return 0;
		}
		say("mms_ts: reg %02x%02x attempt %d err=%d (%s) stat=0x%08x con=0x%08x",
		    reg_hi, reg_lo, attempt, err, stage,
		    mmio_r32(i2c, IICSTAT), mmio_r32(i2c, IICCON));
		i2c_init_ctrl(i2c);
		mms_msleep(5);
	}
	return err;
}

static void
mms_ts_probe_thread(void *arg, wait_result_t wait_result)
{
	(void)arg;
	(void)wait_result;

	say("mms_ts: probe thread start");

	vm_offset_t cmu  = ml_io_map(CMU_PERI_BASE, CMU_PERI_SIZE);
	vm_offset_t pin4 = ml_io_map(PINCTRL_4_BASE, PINCTRL_SIZE);
	vm_offset_t pin0 = ml_io_map(PINCTRL_0_BASE, PINCTRL_SIZE);
	vm_offset_t i2c  = ml_io_map(I2C4_BASE, I2C4_SIZE);

	if (!cmu || !pin4 || !pin0 || !i2c) {
		say("mms_ts: ml_io_map failed (cmu=%p pin4=%p pin0=%p i2c=%p)",
		    (void *)cmu, (void *)pin4, (void *)pin0, (void *)i2c);
		thread_terminate(current_thread());
		return;
	}

	say("mms_ts: init cmu gout=0x%08x qch=0x%08x",
	    mmio_r32(cmu, CMU_GOUT_I2C4_PCLK), mmio_r32(cmu, CMU_QCH_I2C4));
	say("mms_ts: init gpp1 con=0x%08x dat=0x%08x pud=0x%08x",
	    mmio_r32(pin4, GPP1_OFF + GPIO_CON),
	    mmio_r32(pin4, GPP1_OFF + GPIO_DAT),
	    mmio_r32(pin4, GPP1_OFF + GPIO_PUD));
	say("mms_ts: init gpg3 con=0x%08x dat=0x%08x pud=0x%08x",
	    mmio_r32(pin4, GPG3_OFF + GPIO_CON),
	    mmio_r32(pin4, GPG3_OFF + GPIO_DAT),
	    mmio_r32(pin4, GPG3_OFF + GPIO_PUD));
	say("mms_ts: init gpa0 con=0x%08x dat=0x%08x pud=0x%08x",
	    mmio_r32(pin0, GPA0_OFF + GPIO_CON),
	    mmio_r32(pin0, GPA0_OFF + GPIO_DAT),
	    mmio_r32(pin0, GPA0_OFF + GPIO_PUD));
	say("mms_ts: init i2c4 con=0x%08x stat=0x%08x lc=0x%08x",
	    mmio_r32(i2c, IICCON), mmio_r32(i2c, IICSTAT), mmio_r32(i2c, IICLC));

	/* Enable I2C_4 PCLK gate and Q-channel in CMU_PERI */
	uint32_t gout = mmio_r32(cmu, CMU_GOUT_I2C4_PCLK);
	mmio_w32(cmu, CMU_GOUT_I2C4_PCLK, gout | (1u << 20) | (1u << 21));
	uint32_t qch = mmio_r32(cmu, CMU_QCH_I2C4);
	mmio_w32(cmu, CMU_QCH_I2C4, qch | 0x3u);

	/* Ensure tsp_ldo_en (gpg3-1, 3.0 V regulator-fixed) is high */
	uint32_t gpg3_con = mmio_r32(pin4, GPG3_OFF + GPIO_CON);
	uint32_t gpg3_dat = mmio_r32(pin4, GPG3_OFF + GPIO_DAT);
	if ((gpg3_con & 0xF0u) != 0x10u || (gpg3_dat & 0x02u) == 0) {
		uint32_t gpg3_pud = mmio_r32(pin4, GPG3_OFF + GPIO_PUD);
		mmio_w32(pin4, GPG3_OFF + GPIO_PUD, gpg3_pud & ~(0x0Cu));
		mmio_w32(pin4, GPG3_OFF + GPIO_DAT, gpg3_dat | 0x02u);
		mmio_w32(pin4, GPG3_OFF + GPIO_CON, (gpg3_con & ~0xF0u) | 0x10u);
		say("mms_ts: enabled tsp_ldo_en (gpg3-1), waiting 80ms");
		mms_msleep(80);
	} else {
		say("mms_ts: tsp_ldo_en already on");
	}

	/* Configure gpp1-0 (SDA) and gpp1-1 (SCL) to I2C_4 function (0x2), no pull */
	uint32_t gpp1_pud = mmio_r32(pin4, GPP1_OFF + GPIO_PUD);
	mmio_w32(pin4, GPP1_OFF + GPIO_PUD, gpp1_pud & ~0x0Fu);
	uint32_t gpp1_con = mmio_r32(pin4, GPP1_OFF + GPIO_CON);
	mmio_w32(pin4, GPP1_OFF + GPIO_CON, (gpp1_con & ~0xFFu) | 0x22u);

	i2c_init_ctrl(i2c);

	say("mms_ts: ready cmu gout=0x%08x qch=0x%08x gpp1_con=0x%08x",
	    mmio_r32(cmu, CMU_GOUT_I2C4_PCLK),
	    mmio_r32(cmu, CMU_QCH_I2C4),
	    mmio_r32(pin4, GPP1_OFF + GPIO_CON));

	uint8_t prod[16];
	memset(prod, 0, sizeof(prod));
	if (mms_read_reg(i2c, MMS_REG_PROD_HI, MMS_REG_PROD_LO, prod, sizeof(prod)) == 0) {
		char ascii[17];
		for (size_t i = 0; i < sizeof(prod); i++) {
			ascii[i] = (prod[i] >= 0x20u && prod[i] <= 0x7Eu) ? (char)prod[i] : '.';
		}
		ascii[16] = '\0';
		say("mms_ts: prod=\"%s\" hex=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x",
		    ascii,
		    prod[0], prod[1], prod[2], prod[3], prod[4], prod[5], prod[6], prod[7],
		    prod[8], prod[9], prod[10], prod[11], prod[12], prod[13], prod[14], prod[15]);
	}

	uint8_t fw[8];
	memset(fw, 0, sizeof(fw));
	if (mms_read_reg(i2c, MMS_REG_FW_HI, MMS_REG_FW_LO, fw, sizeof(fw)) == 0) {
		say("mms_ts: fw_ver=%02x %02x %02x %02x %02x %02x %02x %02x",
		    fw[0], fw[1], fw[2], fw[3], fw[4], fw[5], fw[6], fw[7]);
	}

	thread_terminate(current_thread());
}

void hakios_mms_ts_init(void);

void
hakios_mms_ts_init(void)
{
	uint32_t enabled = 1;
	PE_parse_boot_argn("mms_ts", &enabled, sizeof(enabled));
	if (!enabled) {
		say("mms_ts: disabled by boot-arg");
		return;
	}

	thread_t th = THREAD_NULL;
	kern_return_t kr = kernel_thread_start(mms_ts_probe_thread, NULL, &th);
	if (kr != KERN_SUCCESS) {
		say("mms_ts: kernel_thread_start failed (%d)", kr);
		return;
	}
	thread_deallocate(th);
}

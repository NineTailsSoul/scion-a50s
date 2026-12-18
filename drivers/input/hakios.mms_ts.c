/*
 * HakiOS Melfas mms_ts (MSS100 / MIP4) I2C driver for Samsung Galaxy A50s.
 * Step 1: identification probe (product name and firmware version).
 * Step 2: polled touch event reader via gpa0-0 (active-low INT) -> /dev/hakios-touch.
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.input.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

extern kern_return_t gic_v3_spi_attach(uint32_t intid, bool edge,
    void (*handler)(void *context, uint32_t intid), void *context);
extern void gic_v3_spi_detach(uint32_t intid);
extern uint64_t gic_v3_spi_count(uint32_t intid);
extern kern_return_t kernel_thread_start_priority(thread_continue_t continuation,
    void *parameter, integer_t priority, thread_t *new_thread);
extern void hakios_touch_post_at(uint32_t type, uint32_t finger,
    uint32_t x, uint32_t y, uint64_t when);

/* Verified GIC-400 (GICv2) distributor and guaranteed-unused test INTID (a50s_live.dts + interrupts.txt) */
#define GICD_BASE           0x12301000ULL
#define GICD_SIZE           0x1000
#define GICD_CTLR           0x000
#define GICD_TYPER          0x004
#define GICD_IIDR           0x008
#define GICD_ISPENDR(n)     (0x200u + 4u * (n))
#define GICD_ITARGETSR(n)   (0x800u + (n))
#define GIC_TEST_INTID      56u
#define I2C4_INTID          283u    /* a50s_live.dts i2c_4 SPI 0xfb (251) + 32 = 283, Edge */

/* Verified physical bases (Exynos 9611 / SM-A507FN) */
#define CMU_PERI_BASE       0x10030000ULL
#define CMU_PERI_SIZE       0x8000
#define CMU_GOUT_I2C4_PCLK  0x2060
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
/* Start conservative (PCLK/2048), then calibrate up to <= 400 kHz after probe */
#define IICCON_SAFE_TX_ACK  (IICCON_ACK_EN | IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)
#define IICCON_SAFE_NO_ACK  (IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)
static uint32_t g_iiccon_tx = IICCON_SAFE_TX_ACK;
static uint32_t g_iiccon_nack = IICCON_SAFE_NO_ACK;
#define IICCON_TX_ACK       g_iiccon_tx
#define IICCON_NO_ACK       g_iiccon_nack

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
#define MMS_REG_EVT_INFO_HI 0x02u
#define MMS_REG_EVT_INFO_LO 0x10u
#define MMS_REG_EVT_DATA_HI 0x02u
#define MMS_REG_EVT_DATA_LO 0x11u

#define MMS_EVT_SIZE        12u
#define MMS_MAX_FINGERS     10u
#define MMS_MAX_EVT_BYTES   (MMS_MAX_FINGERS * MMS_EVT_SIZE)
#define MMS_MAX_X           0xFFFu
#define MMS_MAX_Y           0xFFFu
#define MMS_PANEL_W         1080u
#define MMS_PANEL_H         2340u
#define MMS_POLL_MS         4u
#define MMS_ACTIVE_POLL_MS  2u
#define MMS_STATS_US        30000000ULL

static uint32_t g_mms_trace = 0;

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
	for (int i = 0; i < 200; i++) {
		if ((mmio_r32(i2c, IICSTAT) & IICSTAT_BUSY) == 0) {
			return 0;
		}
	}
	for (int i = 0; i < 10000; i++) {
		if ((mmio_r32(i2c, IICSTAT) & IICSTAT_BUSY) == 0) {
			return 0;
		}
		delay(1);
	}
	return -1;
}

static int
i2c_wait_irqpend(vm_offset_t i2c)
{
	/* Tight-spin first so byte transfers at 400 kHz (~23 us) don't stall on delay(5) */
	for (int i = 0; i < 800; i++) {
		if ((mmio_r32(i2c, IICCON) & IICCON_IRQPEND) != 0) {
			return 0;
		}
	}
	for (int i = 0; i < 20000; i++) {
		if ((mmio_r32(i2c, IICCON) & IICCON_IRQPEND) != 0) {
			return 0;
		}
		delay(1);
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
	delay(1);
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
		delay(1);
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
	delay(1);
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

struct mms_touch_state {
	bool down[MMS_MAX_FINGERS];
	uint32_t last_nx[MMS_MAX_FINGERS];
	uint32_t last_ny[MMS_MAX_FINGERS];
	uint32_t downs;
	uint32_t events;
	uint32_t xfer_ok;
	uint32_t xfer_err;
	uint32_t edge_logs;
	uint32_t move_logs;
	uint32_t alert_logs;
	uint32_t other_logs;
};

static inline bool
mms_irq_low(vm_offset_t pin0)
{
	return (mmio_r32(pin0, GPA0_OFF + GPIO_DAT) & 0x01u) == 0u;
}

static void
mms_release_all(struct mms_touch_state *st)
{
	for (uint32_t id = 0; id < MMS_MAX_FINGERS; id++) {
		if (st->down[id]) {
			st->down[id] = false;
			hakios_touch_post(HAKIOS_TOUCH_UP, id, st->last_nx[id], st->last_ny[id]);
		}
	}
}

static bool
mms_any_down(const struct mms_touch_state *st)
{
	for (uint32_t id = 0; id < MMS_MAX_FINGERS; id++) {
		if (st->down[id]) {
			return true;
		}
	}
	return false;
}

static void
mms_handle_events(struct mms_touch_state *st, const uint8_t *buf, uint32_t size, uint64_t when)
{
	for (uint32_t off = 0; off + MMS_EVT_SIZE <= size; off += MMS_EVT_SIZE) {
		const uint8_t *e = &buf[off];
		if (e[0] == 0x00u) {
			break;
		}
		uint32_t ev_type = (e[0] >> 4) & 0x0Fu;

		if (ev_type != 1u) {
			if (g_mms_trace && st->other_logs < 16u) {
				st->other_logs++;
				say("mms_ts: non-touch ev type=%u b0=0x%02x b1=0x%02x size=%u",
				    ev_type, e[0], e[1], size);
			}
			continue;
		}

		uint32_t fid = e[0] & 0x0Fu;
		if (fid == 0u || fid > MMS_MAX_FINGERS) {
			continue;
		}
		uint32_t id = fid - 1u;
		bool touching = (e[1] & 0x01u) != 0u;
		uint32_t raw_x = ((uint32_t)(e[2] & 0x0Fu) << 8) | e[3];
		uint32_t raw_y = ((uint32_t)(e[2] >> 4) << 8) | e[4];
		uint32_t nx = (raw_x >= MMS_MAX_X) ? 65535u : (raw_x * 65535u) / MMS_MAX_X;
		uint32_t ny = (raw_y >= MMS_MAX_Y) ? 65535u : (raw_y * 65535u) / MMS_MAX_Y;
		uint32_t px = (raw_x >= MMS_MAX_X) ? (MMS_PANEL_W - 1u) : (raw_x * MMS_PANEL_W) / MMS_MAX_X;
		uint32_t py = (raw_y >= MMS_MAX_Y) ? (MMS_PANEL_H - 1u) : (raw_y * MMS_PANEL_H) / MMS_MAX_Y;

		st->events++;
		if (touching) {
			bool was_down = st->down[id];
			uint32_t kind = was_down ? HAKIOS_TOUCH_MOVE : HAKIOS_TOUCH_DOWN;
			st->down[id] = true;
			st->last_nx[id] = nx;
			st->last_ny[id] = ny;
			if (!was_down) {
				st->downs++;
				if (g_mms_trace && st->edge_logs < 120u) {
					st->edge_logs++;
					say("mms_ts: finger %u down raw=(%u,%u) px=(%u,%u) norm=(%u,%u)",
					    id, raw_x, raw_y, px, py, nx, ny);
				}
			} else if (g_mms_trace && (st->events % 10u) == 0u && st->move_logs < 40u) {
				st->move_logs++;
				say("mms_ts: finger %u move raw=(%u,%u) px=(%u,%u) norm=(%u,%u)",
				    id, raw_x, raw_y, px, py, nx, ny);
			}
			hakios_touch_post_at(kind, id, nx, ny, when);
		} else if (st->down[id]) {
			st->down[id] = false;
			st->last_nx[id] = nx;
			st->last_ny[id] = ny;
			if (g_mms_trace && st->edge_logs < 120u) {
				st->edge_logs++;
				say("mms_ts: finger %u up   raw=(%u,%u) px=(%u,%u) norm=(%u,%u)",
				    id, raw_x, raw_y, px, py, nx, ny);
			}
			hakios_touch_post_at(HAKIOS_TOUCH_UP, id, nx, ny, when);
		}
	}
}

static bool
mms_poll_once(vm_offset_t i2c, struct mms_touch_state *st, uint64_t when)
{
	uint8_t pkt_info = 0;
	uint8_t ev[MMS_MAX_EVT_BYTES];

	if (mms_read_reg(i2c, MMS_REG_EVT_INFO_HI, MMS_REG_EVT_INFO_LO,
	    &pkt_info, 1u) != 0) {
		st->xfer_err++;
		return false;
	}
	st->xfer_ok++;

	uint32_t size = pkt_info & 0x7Fu;
	if (size == 0u || size > MMS_MAX_EVT_BYTES) {
		if (size > MMS_MAX_EVT_BYTES && st->other_logs < 5u) {
			st->other_logs++;
			say("mms_ts: bad event size=%u (info=0x%02x)", size, pkt_info);
		}
		return false;
	}

	memset(ev, 0, size);
	if (mms_read_reg(i2c, MMS_REG_EVT_DATA_HI, MMS_REG_EVT_DATA_LO,
	    ev, size) != 0) {
		st->xfer_err++;
		return false;
	}
	st->xfer_ok++;

	if ((pkt_info & 0x80u) != 0u) {
		if (g_mms_trace && st->alert_logs < 8u) {
			st->alert_logs++;
			say("mms_ts: alert info=0x%02x size=%u b0=0x%02x",
			    pkt_info, size, ev[0]);
		}
		return true;
	}

	mms_handle_events(st, ev, size, when);
	return true;
}

static void
gic_test_handler(void *context, uint32_t intid)
{
	(void)intid;
	volatile uint32_t *hits = (volatile uint32_t *)context;
	__atomic_add_fetch(hits, 1u, __ATOMIC_RELAXED);
}

static void
a50s_gic_spi_test(void)
{
	vm_offset_t gicd = ml_io_map(GICD_BASE, GICD_SIZE);
	if (!gicd) {
		say("gic_test: ml_io_map(0x%llx) failed", GICD_BASE);
		return;
	}

	uint32_t ctlr = mmio_r32(gicd, GICD_CTLR);
	uint32_t typer = mmio_r32(gicd, GICD_TYPER);
	uint32_t iidr = mmio_r32(gicd, GICD_IIDR);
	uint32_t cpus = ((typer >> 5) & 0x7u) + 1u;
	uint32_t max_intid = 32u * ((typer & 0x1Fu) + 1u);

	if (GIC_TEST_INTID >= max_intid) {
		say("gic_test: intid %u out of range (max %u)", GIC_TEST_INTID, max_intid);
		return;
	}

	uint32_t hits = 0;
	kern_return_t kr = gic_v3_spi_attach(GIC_TEST_INTID, true, gic_test_handler, &hits);
	if (kr != KERN_SUCCESS) {
		say("gic_test: gic_v3_spi_attach(%u) failed (%d)", GIC_TEST_INTID, kr);
		return;
	}

	uint8_t target = *(volatile uint8_t *)(gicd + GICD_ITARGETSR(GIC_TEST_INTID));
	mmio_w32(gicd, GICD_ISPENDR(GIC_TEST_INTID / 32u), 1u << (GIC_TEST_INTID % 32u));
	__builtin_arm_dsb(0xf);

	for (int i = 0; i < 25 && __atomic_load_n(&hits, __ATOMIC_ACQUIRE) == 0u; i++) {
		mms_msleep(2);
	}

	uint32_t got = __atomic_load_n(&hits, __ATOMIC_ACQUIRE);
	uint64_t gic_cnt = gic_v3_spi_count(GIC_TEST_INTID);
	say("gic_test: ctlr=0x%08x typer=0x%08x iidr=0x%08x cpus=%u max_intid=%u intid=%u target=0x%02x hits=%u gic_count=%llu",
	    ctlr, typer, iidr, cpus, max_intid, GIC_TEST_INTID, target, got, (unsigned long long)gic_cnt);

	gic_v3_spi_detach(GIC_TEST_INTID);
}

static void
mms_ts_probe_thread(void *arg, wait_result_t wait_result)
{
	(void)arg;
	(void)wait_result;

	a50s_gic_spi_test();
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

	uint32_t i2c4_hits = 0;
	bool i2c4_attached = (gic_v3_spi_attach(I2C4_INTID, true, gic_test_handler, &i2c4_hits) == KERN_SUCCESS);

	uint8_t prod[16];
	bool prod_ok = false;
	memset(prod, 0, sizeof(prod));
	uint64_t t0 = mach_absolute_time();
	int prod_err = mms_read_reg(i2c, MMS_REG_PROD_HI, MMS_REG_PROD_LO, prod, sizeof(prod));
	uint64_t t1 = mach_absolute_time();
	uint64_t probe_ns = 0;
	absolutetime_to_nanoseconds(t1 - t0, &probe_ns);
	uint64_t probe_us = probe_ns / 1000ULL;
	if (prod_err == 0) {
		char ascii[17];
		for (size_t i = 0; i < sizeof(prod); i++) {
			ascii[i] = (prod[i] >= 0x20u && prod[i] <= 0x7Eu) ? (char)prod[i] : '.';
		}
		ascii[16] = '\0';
		say("mms_ts: prod=\"%s\" hex=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x (%lluus)",
		    ascii,
		    prod[0], prod[1], prod[2], prod[3], prod[4], prod[5], prod[6], prod[7],
		    prod[8], prod[9], prod[10], prod[11], prod[12], prod[13], prod[14], prod[15],
		    (unsigned long long)probe_us);
		prod_ok = true;

		/* Step up from PCLK/2048 toward ~350-400 kHz based on measured 19-byte transfer */
		uint32_t fast_bits;
		if (probe_us >= 3500ULL) {
			fast_bits = IICCON_IRQ_EN | 0x0Bu; /* PCLK/192: ~346 kHz @ 66.5 MHz */
		} else if (probe_us >= 2500ULL) {
			fast_bits = IICCON_IRQ_EN | 0x0Fu; /* PCLK/256: <= 400 kHz @ <= 102 MHz */
		} else {
			fast_bits = IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x00u; /* PCLK/512: ~390 kHz @ 200 MHz */
		}
		g_iiccon_tx = IICCON_ACK_EN | fast_bits;
		g_iiccon_nack = fast_bits;
		i2c_init_ctrl(i2c);
	}

	uint8_t fw[8];
	memset(fw, 0, sizeof(fw));
	if (mms_read_reg(i2c, MMS_REG_FW_HI, MMS_REG_FW_LO, fw, sizeof(fw)) == 0) {
		say("mms_ts: fw_ver=%02x %02x %02x %02x %02x %02x %02x %02x iiccon=0x%02x",
		    fw[0], fw[1], fw[2], fw[3], fw[4], fw[5], fw[6], fw[7], g_iiccon_tx);
	} else if (prod_ok) {
		g_iiccon_tx = IICCON_SAFE_TX_ACK;
		g_iiccon_nack = IICCON_SAFE_NO_ACK;
		i2c_init_ctrl(i2c);
		if (mms_read_reg(i2c, MMS_REG_FW_HI, MMS_REG_FW_LO, fw, sizeof(fw)) == 0) {
			say("mms_ts: reverted to safe iiccon=0x%02x fw_ver=%02x %02x %02x %02x %02x %02x %02x %02x",
			    g_iiccon_tx, fw[0], fw[1], fw[2], fw[3], fw[4], fw[5], fw[6], fw[7]);
		}
	}

	if (i2c4_attached) {
		uint32_t hw_hits = __atomic_load_n(&i2c4_hits, __ATOMIC_ACQUIRE);
		uint64_t gic_cnt = gic_v3_spi_count(I2C4_INTID);
		say("gic_hw_test: i2c4 intid=%u hits=%u gic_count=%llu",
		    I2C4_INTID, hw_hits, (unsigned long long)gic_cnt);
		gic_v3_spi_detach(I2C4_INTID);
	} else {
		say("gic_hw_test: gic_v3_spi_attach(%u) failed", I2C4_INTID);
	}

	if (!prod_ok) {
		say("mms_ts: probe failed, not polling");
		thread_terminate(current_thread());
		return;
	}

	/* Configure gpa0-0 (INT, active-low) as input with no pull */
	uint32_t gpa0_pud = mmio_r32(pin0, GPA0_OFF + GPIO_PUD);
	mmio_w32(pin0, GPA0_OFF + GPIO_PUD, gpa0_pud & ~0x0Fu);
	uint32_t gpa0_con = mmio_r32(pin0, GPA0_OFF + GPIO_CON);
	mmio_w32(pin0, GPA0_OFF + GPIO_CON, gpa0_con & ~0x0Fu);

	say("mms_ts: irq gpa0-0=%s, polling %ums idle / %ums active (max_x=%u max_y=%u trace=%u)",
	    mms_irq_low(pin0) ? "low" : "high", MMS_POLL_MS, MMS_ACTIVE_POLL_MS,
	    MMS_MAX_X, MMS_MAX_Y, g_mms_trace);

	struct mms_touch_state st;
	memset(&st, 0, sizeof(st));
	uint64_t last_stats = mach_absolute_time();

	for (;;) {
		for (int round = 0; round < 8 && mms_irq_low(pin0); round++) {
			uint64_t when = mach_absolute_time();
			if (!mms_poll_once(i2c, &st, when)) {
				break;
			}
		}

		uint64_t now = mach_absolute_time();
		uint64_t elapsed_ns = 0;
		absolutetime_to_nanoseconds(now - last_stats, &elapsed_ns);
		if ((elapsed_ns / 1000ULL) >= MMS_STATS_US) {
			last_stats = now;
			say("mms_ts: stats downs=%u events=%u xfer_ok=%u xfer_err=%u irq=%s",
			    st.downs, st.events, st.xfer_ok, st.xfer_err,
			    mms_irq_low(pin0) ? "low" : "high");
		}

		uint32_t total = st.xfer_ok + st.xfer_err;
		if (st.xfer_err >= 1000u && st.xfer_err * 2u > total) {
			say("mms_ts: too many i2c errors (%u/%u), stopping", st.xfer_err, total);
			mms_release_all(&st);
			break;
		}

		mms_msleep(mms_any_down(&st) ? MMS_ACTIVE_POLL_MS : MMS_POLL_MS);
	}

	thread_terminate(current_thread());
}

void hakios_mms_ts_init(void);

void
hakios_mms_ts_init(void)
{
	uint32_t enabled = 1, pri = 92;
	PE_parse_boot_argn("mms_ts", &enabled, sizeof(enabled));
	if (!enabled) {
		say("mms_ts: disabled by boot-arg");
		return;
	}
	PE_parse_boot_argn("mms_pri", &pri, sizeof(pri));
	PE_parse_boot_argn("mms_trace", &g_mms_trace, sizeof(g_mms_trace));

	thread_t th = THREAD_NULL;
	kern_return_t kr = kernel_thread_start_priority(mms_ts_probe_thread, NULL, (integer_t)pri, &th);
	if (kr != KERN_SUCCESS) {
		say("mms_ts: kernel_thread_start_priority(%u) failed (%d)", pri, kr);
		return;
	}
	thread_deallocate(th);
}

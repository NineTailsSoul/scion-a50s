/*
 * HakiOS Exynos 9611 CHUB (contexthub@11980000) Sensor Hub driver for Galaxy A50s.
 * Verified from a50s_live.dts + universal9611 drivers/staging/nanohub/chub_ipc.h:
 *   - Mailbox:     0x11980000 (INTGR0 +0x08, INTSR0 +0x14, INTGR1 +0x1C, INTCR1 +0x20, INTSR1 +0x28, ISSR0..3 +0x80..0x8C)
 *   - SRAM:        0x11200000 (bl +0x0000, os +0x1000, ipc_map +0x29400)
 *   - chub_reset:  0x11863d20
 *   - cmu_chub:    0x11000000 (+0x3010 QCH)
 *
 * Gated on boot-arg a50s_shub=1.
 */

#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <mach/mach_types.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <sys/hakios.a50s_shub_fw.h>

#define CHUB_MBOX_PA        0x11980000ULL
#define CHUB_SRAM_PA        0x11200000ULL
#define CHUB_SRAM_SIZE      0x40000u
#define CHUB_IPC_OFF        0x29400u
#define CHUB_IPC_SIZE       27648u
#define CHUB_PMU_RST_PA     0x11863000ULL
#define CHUB_PMU_RST_OFF    0xD20u
#define CHUB_CMU_QCH_PA     0x11003000ULL
#define CHUB_CMU_QCH_OFF    0x010u
#define CHUB_BAAW_PA        0x11100000ULL
#define CHUB_DUMPGPR_PA     0x111F0000ULL

#define MBOX_MCUCTL         0x000u
#define MBOX_INTGR0         0x008u
#define MBOX_INTCR0         0x00Cu
#define MBOX_INTSR0         0x014u
#define MBOX_INTGR1         0x01Cu
#define MBOX_INTCR1         0x020u
#define MBOX_INTSR1         0x028u
#define MBOX_ISSR0          0x080u
#define MBOX_ISSR1          0x084u
#define MBOX_ISSR2          0x088u
#define MBOX_ISSR3          0x08Cu

#define IRQ_EVT_CH0         0u
#define IRQ_EVT_A2C_WAKEUP  4u
#define IRQ_EVT_CHUB_ALIVE  15u
#define IRQ_EVT_CHUB_MAX    16u

#define IPC_ALIVE_HELLO     0xABu
#define IPC_ALIVE_OK        0xCDu

#define IPC_CH_BUF_NUM      16u
#define PACKET_SIZE_MAX     769u

struct chub_channel_buf {
	uint32_t size;
	uint8_t buf[PACKET_SIZE_MAX];
};

struct chub_ipc_buf {
	volatile uint32_t eq;
	volatile uint32_t dq;
	volatile uint32_t full;
	volatile uint32_t empty;
	struct chub_channel_buf ch[IPC_CH_BUF_NUM];
};

struct hakios_sensor_sample {
	uint64_t time;
	uint64_t hub_ns;
	uint32_t type;
	int32_t scale;
	int32_t v[4];
};

struct hakios_sensor_rate {
	uint32_t type;
	uint32_t period_ms;
};

#define SENSOR_QUEUE_CAP    256u
static struct hakios_sensor_sample s_queue[SENSOR_QUEUE_CAP];
static volatile uint32_t s_head, s_tail;
static lck_grp_t *s_lck_grp;
static lck_mtx_t *s_mtx;
static vm_offset_t g_mbox, g_sram;

static inline uint32_t rd32(vm_offset_t b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static inline void wr32(vm_offset_t b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }

static void
shub_say(const char *fmt, ...)
{
	va_list ap;
	char buf[256];

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	printf("%s", buf);
	loader_log_line(buf);
}

static int
sensors_open(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static int
sensors_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static int
sensors_read(__unused dev_t dev, struct uio *uio, int ioflag)
{
	int err = 0;

	lck_mtx_lock(s_mtx);
	while (s_head == s_tail) {
		if (ioflag & IO_NDELAY) {
			lck_mtx_unlock(s_mtx);
			return EWOULDBLOCK;
		}
		err = msleep((caddr_t)&s_head, s_mtx, PCATCH | PRIBIO, "a50s_shub", NULL);
		if (err != 0) {
			lck_mtx_unlock(s_mtx);
			return err;
		}
	}
	while (s_head != s_tail && uio_resid(uio) >= (user_ssize_t)sizeof(struct hakios_sensor_sample)) {
		struct hakios_sensor_sample samp = s_queue[s_tail++ % SENSOR_QUEUE_CAP];
		lck_mtx_unlock(s_mtx);
		err = uiomove((caddr_t)&samp, sizeof(samp), uio);
		lck_mtx_lock(s_mtx);
		if (err != 0) {
			break;
		}
	}
	lck_mtx_unlock(s_mtx);
	return err;
}

static int
sensors_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	struct hakios_sensor_rate r;
	int err = 0;

	while (uio_resid(uio) >= (user_ssize_t)sizeof(r)) {
		err = uiomove((caddr_t)&r, sizeof(r), uio);
		if (err != 0) {
			return err;
		}
	}
	return 0;
}

static const struct cdevsw shub_cdevsw = {
	.d_open = sensors_open, .d_close = sensors_close,
	.d_read = sensors_read, .d_write = sensors_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset,
	.d_select = eno_select, .d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

static bool
chub_send_a2c(volatile struct chub_ipc_buf *a2c, const uint8_t *pkt, uint32_t len)
{
	uint32_t eq = a2c->eq;
	uint32_t next = (eq + 1u) % IPC_CH_BUF_NUM;
	if (eq >= IPC_CH_BUF_NUM || next == a2c->dq || len > PACKET_SIZE_MAX) {
		return false;
	}
	volatile struct chub_channel_buf *slot = &a2c->ch[eq];
	slot->size = len;
	for (uint32_t i = 0; i < len; i++) {
		slot->buf[i] = pkt[i];
	}
	__asm__ volatile("dmb sy" ::: "memory");
	a2c->eq = next;
	a2c->empty = 0;
	__asm__ volatile("dmb sy" ::: "memory");
	wr32(g_mbox, MBOX_INTGR1, 1u << IRQ_EVT_CH0);
	return true;
}

static void
a50s_shub_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint32_t en = 0;
	int major;

	if (!PE_parse_boot_argn("a50s_shub", &en, sizeof(en)) || en == 0) {
		return;
	}
	g_mbox = ml_io_map(CHUB_MBOX_PA, 0x1000);
	g_sram = ml_io_map(CHUB_SRAM_PA, CHUB_SRAM_SIZE);
	if (g_mbox == 0 || g_sram == 0) {
		shub_say("a50s_shub: ml_io_map failed\n");
		return;
	}

	s_lck_grp = lck_grp_alloc_init("a50s_shub", LCK_GRP_ATTR_NULL);
	s_mtx = lck_mtx_alloc_init(s_lck_grp, LCK_ATTR_NULL);
	major = cdevsw_add(-1, &shub_cdevsw);
	if (major >= 0) {
		(void)devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-sensors");
	}

	uint32_t os0 = rd32(g_sram, 0x1000u);
	volatile struct chub_ipc_buf *c2a = (volatile struct chub_ipc_buf *)(g_sram + CHUB_IPC_OFF);
	volatile struct chub_ipc_buf *a2c = (volatile struct chub_ipc_buf *)(g_sram + CHUB_IPC_OFF + sizeof(struct chub_ipc_buf));
	shub_say("a50s_shub: pre-load os[0]=0x%08x c2a(eq=%u,dq=%u) a2c(eq=%u,dq=%u)\n",
	    os0, c2a->eq, c2a->dq, a2c->eq, a2c->dq);

	if (os0 != 0x00032008u || en >= 2) {
		vm_offset_t pmu_rst = ml_io_map(CHUB_PMU_RST_PA, 0x1000);
		vm_offset_t cmu_qch = ml_io_map(CHUB_CMU_QCH_PA, 0x1000);
		if (pmu_rst && cmu_qch) {
			/* 1. Assert Cortex-M4 reset (0x11863D20 = 0) and wait STATUS (0x11863D24) bit 0 == 0 */
			uint32_t cfg = rd32(pmu_rst, CHUB_PMU_RST_OFF + 0x0u);
			wr32(pmu_rst, CHUB_PMU_RST_OFF + 0x0u, cfg & ~0x1u);
			for (int i = 0; i < 20 && (rd32(pmu_rst, CHUB_PMU_RST_OFF + 0x4u) & 0x1u) != 0; i++) {
				IOSleep(2);
			}
			uint32_t st_assert = rd32(pmu_rst, CHUB_PMU_RST_OFF + 0x4u);

			/* 2. Gate CM4 QCH (0x11003018 = 0x4 IGNORE_FORCE_PM_EN) */
			uint32_t qval = rd32(cmu_qch, CHUB_CMU_QCH_OFF + 0x8u);
			wr32(cmu_qch, CHUB_CMU_QCH_OFF + 0x8u, (qval & ~0x7u) | 0x4u);

			/* 2b. Configure CHUB BAAW (0x11100000) from a50s_live.dts baaw,baaw-p-apm-chub */
			vm_offset_t baaw = ml_io_map(CHUB_BAAW_PA, 0x1000);
			vm_offset_t dgpr = ml_io_map(CHUB_DUMPGPR_PA, 0x1000);
			if (baaw) {
				wr32(baaw, 0x00u, 0x40300u);
				wr32(baaw, 0x04u, 0x40800u);
				wr32(baaw, 0x08u, 0x11900u);
				wr32(baaw, 0x0Cu, 0x80000003u);
			}
			if (dgpr) {
				wr32(dgpr, 0x00u, 0x1u);
			}

			/* 3. Load bl (1008 B) + os (164864 B) + clear ipc_map */
			volatile uint8_t *sram_b = (volatile uint8_t *)g_sram;
			for (size_t i = 0; i < sizeof(a50s_shub_bl); i++) sram_b[i] = a50s_shub_bl[i];
			for (size_t i = sizeof(a50s_shub_bl); i < 0x1000u; i++) sram_b[i] = 0;
			for (size_t i = 0; i < sizeof(a50s_shub_os); i++) sram_b[0x1000u + i] = a50s_shub_os[i];
			for (size_t i = 0; i < CHUB_IPC_SIZE; i++) sram_b[CHUB_IPC_OFF + i] = 0;
			c2a->empty = 1;
			a2c->empty = 1;
			wr32(g_mbox, MBOX_INTCR0, 0xFFFF0000u);
			/* struct chub_bootargs at +0x100: chubclk (+0x44), bootmode (+0x48), kernel_log (+0x4A) */
			*(volatile uint32_t *)(g_sram + 0x100u + 68u) = 104005500u; /* live chub_bus Hz */
			*(volatile uint16_t *)(g_sram + 0x100u + 72u) = 0x7733u;    /* BOOTMODE_COLD */
			*(volatile uint16_t *)(g_sram + 0x100u + 74u) = 1u;         /* kernel_log = ON */
			__asm__ volatile("dmb sy" ::: "memory");

			/* 4. Release reset (OPTION bit 15 + CONFIGURATION = 1) and release QCH (0x6 -> 0x2) */
			wr32(g_mbox, MBOX_ISSR0, 1u); /* os_load=1: tell BL to jump to OS @ 0x1000 */
			uint32_t opt = rd32(pmu_rst, CHUB_PMU_RST_OFF + 0x8u);
			wr32(pmu_rst, CHUB_PMU_RST_OFF + 0x8u, opt | (1u << 15));
			wr32(pmu_rst, CHUB_PMU_RST_OFF + 0x0u, cfg | 0x1u);
			for (int i = 0; i < 20 && (rd32(pmu_rst, CHUB_PMU_RST_OFF + 0x4u) & 0x1u) == 0; i++) {
				IOSleep(2);
			}
			qval = rd32(cmu_qch, CHUB_CMU_QCH_OFF + 0x8u);
			wr32(cmu_qch, CHUB_CMU_QCH_OFF + 0x8u, (qval & ~0x7u) | 0x6u);
			wr32(cmu_qch, CHUB_CMU_QCH_OFF + 0x8u, (qval & ~0x7u) | 0x2u);
			shub_say("a50s_shub: cold-loaded fw (bl=%u, os=%u) st_assert=0x%08x st_rel=0x%08x\n",
			    (unsigned)sizeof(a50s_shub_bl), (unsigned)sizeof(a50s_shub_os),
			    st_assert, rd32(pmu_rst, CHUB_PMU_RST_OFF + 0x4u));
		}
		os0 = rd32(g_sram, 0x1000u);
	}

	/* Ping CHUB via ISSR3=0xAB + INTGR1 bit 15 every 50ms (AP=IPC_SRC -> INTGR1; CHUB->AP arrives in INTSR0[31:16]) */
	uint32_t issr3 = 0, sr0 = 0;
	const uint32_t alive_bit = 1u << (IRQ_EVT_CHUB_ALIVE + IRQ_EVT_CHUB_MAX);
	for (int i = 0; i < 20; i++) {
		wr32(g_mbox, MBOX_INTCR0, 0xFFFF0000u);
		wr32(g_mbox, MBOX_ISSR3, IPC_ALIVE_HELLO);
		wr32(g_mbox, MBOX_INTGR1, 1u << IRQ_EVT_CHUB_ALIVE);
		IOSleep(50);
		issr3 = rd32(g_mbox, MBOX_ISSR3);
		sr0 = rd32(g_mbox, MBOX_INTSR0);
		if (issr3 == IPC_ALIVE_OK || (sr0 & alive_bit)) {
			break;
		}
	}
	shub_say("a50s_shub: alive probe: ISSR3=0x%08x INTSR0=0x%08x INTSR1=0x%08x\n",
	    issr3, sr0, rd32(g_mbox, MBOX_INTSR1));
	if (issr3 != IPC_ALIVE_OK && !(sr0 & alive_bit)) {
		vm_offset_t dgpr = ml_io_map(CHUB_DUMPGPR_PA, 0x1000);
		shub_say("a50s_shub: diag: PCR=0x%08x SR0=0x%08x\n",
		    dgpr ? rd32(dgpr, 0x04u) : 0xDEADu, rd32(g_mbox, MBOX_ISSR0));
	}

	if ((issr3 == IPC_ALIVE_OK || (sr0 & alive_bit)) && os0 != 0) {
		/* Log any initial C2A packets from CHUB OS, then send SSP WHOAMI (0x55) */
		IOSleep(50);
		shub_say("a50s_shub: initial c2a(eq=%u,dq=%u) a2c(eq=%u,dq=%u)\n",
		    c2a->eq, c2a->dq, a2c->eq, a2c->dq);
		while (c2a->dq != c2a->eq && c2a->dq < IPC_CH_BUF_NUM) {
			volatile struct chub_channel_buf *rx = &c2a->ch[c2a->dq];
			shub_say("a50s_shub: init c2a[%u] size=%u hdr=%02x %02x %02x %02x %02x %02x\n",
			    c2a->dq, rx->size, rx->buf[0], rx->buf[1], rx->buf[2], rx->buf[3], rx->buf[4], rx->buf[5]);
			c2a->dq = (c2a->dq + 1u) % IPC_CH_BUF_NUM;
		}
		if (c2a->dq == c2a->eq) c2a->empty = 1;
		uint8_t whoami[1] = { 0x55u };
		bool sent = chub_send_a2c(a2c, whoami, sizeof(whoami));
		IOSleep(50);
		shub_say("a50s_shub: WHOAMI sent=%d c2a(eq=%u,dq=%u) INTSR0=0x%08x\n",
		    sent ? 1 : 0, c2a->eq, c2a->dq, rd32(g_mbox, MBOX_INTSR0));
		while (c2a->dq != c2a->eq && c2a->dq < IPC_CH_BUF_NUM) {
			volatile struct chub_channel_buf *rx = &c2a->ch[c2a->dq];
			shub_say("a50s_shub: c2a[%u] size=%u hdr=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
			    c2a->dq, rx->size, rx->buf[0], rx->buf[1], rx->buf[2], rx->buf[3],
			    rx->buf[4], rx->buf[5], rx->buf[6], rx->buf[7], rx->buf[8], rx->buf[9]);
			c2a->dq = (c2a->dq + 1u) % IPC_CH_BUF_NUM;
		}
	}
}

void hakios_a50s_shub_init(void);
void
hakios_a50s_shub_init(void)
{
	thread_t th;

	if (kernel_thread_start(a50s_shub_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	}
}

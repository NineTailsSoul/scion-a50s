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
#define CHUB_CMGP_PIN_PA    0x11C20000ULL
#define CHUB_GPM21_OFF      0x2A0u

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
#define IPC_EVT_NUM         30u
#define IPC_EVT_EQ          1u
#define IPC_EVT_INVAL       0xffu
#define PACKET_SIZE_MAX     769u

#define SSP_CMD_SIZE        64u
#define SSP_MSG_HDR_SIZE    13u

#define SSP_CMD_ADD         0u
#define SSP_CMD_REMOVE      1u
#define SSP_CMD_CHANGERATE  2u
#define SSP_CMD_SETVALUE    3u
#define SSP_CMD_GETVALUE    4u
#define SSP_CMD_REPORT      5u

#define SSP_SUB_WHOAMI      11u
#define SSP_SUB_VERSION     12u
#define SSP_SUB_SCAN_RESULT 27u
#define SSP_TYPE_MCU        255u

#define SSP_TYPE_ACCEL      1u
#define SSP_TYPE_MAG        2u
#define SSP_TYPE_GYRO       4u
#define SSP_TYPE_LIGHT      5u
#define SSP_TYPE_PROX       8u

#define SSP2AP_BYPASS_DATA  0x37u

#define HAKIOS_SENSOR_ACCEL     1u
#define HAKIOS_SENSOR_GYRO      2u
#define HAKIOS_SENSOR_MAG       3u
#define HAKIOS_SENSOR_PRESSURE  4u
#define HAKIOS_SENSOR_LIGHT     5u
#define HAKIOS_SENSOR_PROXIMITY 6u
#define HAKIOS_SENSOR_RATE_OFF  0u
#define HAKIOS_SENSOR_RATE_BOOT 0xffffffffu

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

struct chub_evt_buf {
	volatile uint32_t evt;
	volatile uint32_t irq;
	volatile uint32_t status;
};

struct chub_evt_ctrl {
	volatile uint32_t eq;
	volatile uint32_t dq;
	volatile uint32_t full;
	volatile uint32_t empty;
	volatile uint32_t irq;
};

struct chub_ipc_evt {
	struct chub_evt_buf data[IPC_EVT_NUM];
	struct chub_evt_ctrl ctrl;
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
static volatile uint32_t s_readers;
static uint32_t s_req_ms[8];
static uint32_t s_cur_ms[8];
static volatile uint32_t s_rate_dirty;
static uint32_t s_seen_mask;
static lck_grp_t *s_lck_grp;
static lck_mtx_t *s_mtx;
static vm_offset_t g_mbox, g_sram;

static inline uint32_t rd32(vm_offset_t b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static inline void wr32(vm_offset_t b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }
static inline uint16_t le16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t le32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t le64(const uint8_t *p) {
	return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

static uint32_t
boot_rate_ms(uint32_t htype)
{
	switch (htype) {
	case HAKIOS_SENSOR_ACCEL:
	case HAKIOS_SENSOR_GYRO:
	case HAKIOS_SENSOR_MAG:
		return 20u;
	case HAKIOS_SENSOR_LIGHT:
	case HAKIOS_SENSOR_PROXIMITY:
		return 200u;
	default:
		return 0u;
	}
}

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
	lck_mtx_lock(s_mtx);
	s_readers++;
	lck_mtx_unlock(s_mtx);
	return 0;
}

static int
sensors_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	lck_mtx_lock(s_mtx);
	if (s_readers > 0) {
		s_readers--;
	}
	if (s_readers == 0) {
		for (uint32_t t = 1; t <= HAKIOS_SENSOR_PROXIMITY; t++) {
			s_req_ms[t] = boot_rate_ms(t);
		}
		s_rate_dirty = 1;
		s_head = s_tail = 0;
	}
	lck_mtx_unlock(s_mtx);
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
		if (r.type >= 1 && r.type <= HAKIOS_SENSOR_PROXIMITY) {
			uint32_t ms = r.period_ms;
			if (ms == HAKIOS_SENSOR_RATE_BOOT) {
				ms = boot_rate_ms(r.type);
			} else if (ms != HAKIOS_SENSOR_RATE_OFF) {
				if (ms < 5u) ms = 5u;
				if (ms > 1000u) ms = 1000u;
			}
			lck_mtx_lock(s_mtx);
			s_req_ms[r.type] = ms;
			s_rate_dirty = 1;
			lck_mtx_unlock(s_mtx);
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
chub_send_a2c(volatile struct chub_ipc_buf *a2c, volatile struct chub_ipc_evt *evt_a2c,
    const uint8_t *pkt, uint32_t len)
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

	/* Enqueue IPC_EVT_A2C event matching chub_ipc.c:ipc_add_evt() */
	uint32_t eeq = evt_a2c->ctrl.eq;
	if (eeq < IPC_EVT_NUM && !evt_a2c->ctrl.full) {
		uint32_t eirq = evt_a2c->ctrl.irq;
		if (eirq >= 16u) eirq = IRQ_EVT_CH0;
		evt_a2c->data[eeq].evt = IRQ_EVT_CH0;
		evt_a2c->data[eeq].irq = eirq;
		evt_a2c->data[eeq].status = IPC_EVT_EQ;
		__asm__ volatile("dmb sy" ::: "memory");
		uint32_t enext = (eeq + 1u) % IPC_EVT_NUM;
		evt_a2c->ctrl.eq = enext;
		evt_a2c->ctrl.empty = 0;
		if (enext == evt_a2c->ctrl.dq) evt_a2c->ctrl.full = 1;
		__asm__ volatile("dmb sy" ::: "memory");
		for (int w = 0; w < 10 && (rd32(g_mbox, MBOX_INTSR1) & (1u << eirq)); w++) {
			IOSleep(1);
		}
		wr32(g_mbox, MBOX_INTGR1, 1u << eirq);
	} else {
		__asm__ volatile("dmb sy" ::: "memory");
		wr32(g_mbox, MBOX_INTGR1, 1u << IRQ_EVT_CH0);
	}
	return true;
}

static bool
ssp_send_cmd(volatile struct chub_ipc_buf *a2c, volatile struct chub_ipc_evt *evt_a2c,
    uint8_t cmd, uint8_t type, uint8_t subcmd, const uint8_t *payload, uint16_t payload_len)
{
	uint8_t pkt[SSP_CMD_SIZE];
	if (payload_len > SSP_CMD_SIZE - SSP_MSG_HDR_SIZE) {
		return false;
	}
	for (uint32_t i = 0; i < SSP_CMD_SIZE; i++) pkt[i] = 0;
	pkt[0] = cmd;
	pkt[1] = type;
	pkt[2] = subcmd;
	pkt[3] = (uint8_t)(payload_len & 0xFFu);
	pkt[4] = (uint8_t)((payload_len >> 8) & 0xFFu);
	for (uint16_t i = 0; i < payload_len; i++) {
		pkt[SSP_MSG_HDR_SIZE + i] = payload[i];
	}
	return chub_send_a2c(a2c, evt_a2c, pkt, SSP_CMD_SIZE);
}

static void
sensor_push(const struct hakios_sensor_sample *samp)
{
	if ((s_seen_mask & (1u << samp->type)) == 0 && samp->type < 8u) {
		s_seen_mask |= (1u << samp->type);
		shub_say("a50s_shub: first sample type=%u scale=%d v=(%d,%d,%d,%d)\n",
		    samp->type, samp->scale, samp->v[0], samp->v[1], samp->v[2], samp->v[3]);
	}
	lck_mtx_lock(s_mtx);
	if (s_readers > 0) {
		if (s_head - s_tail >= SENSOR_QUEUE_CAP) {
			s_tail = s_head - SENSOR_QUEUE_CAP + 1u;
		}
		s_queue[s_head++ % SENSOR_QUEUE_CAP] = *samp;
		wakeup((caddr_t)&s_head);
	}
	lck_mtx_unlock(s_mtx);
}

static void
ssp_parse_packet(const uint8_t *pkt, uint32_t pkt_len)
{
	if (pkt_len < SSP_MSG_HDR_SIZE) return;
	uint8_t cmd = pkt[0], type = pkt[1], subcmd = pkt[2];
	uint16_t msg_len = le16(pkt + 3);
	if (pkt_len < SSP_MSG_HDR_SIZE + (uint32_t)msg_len) {
		msg_len = (uint16_t)(pkt_len - SSP_MSG_HDR_SIZE);
	}
	const uint8_t *df = pkt + SSP_MSG_HDR_SIZE;
	if (cmd != SSP_CMD_REPORT) {
		shub_say("a50s_shub: ssp rsp cmd=%u type=%u sub=%u len=%u data=%02x %02x %02x %02x\n",
		    cmd, type, subcmd, msg_len,
		    msg_len > 0 ? df[0] : 0, msg_len > 1 ? df[1] : 0,
		    msg_len > 2 ? df[2] : 0, msg_len > 3 ? df[3] : 0);
		return;
	}
	uint32_t idx = 0;
	while (idx < msg_len) {
		uint8_t tag = df[idx++];
		if (tag != SSP2AP_BYPASS_DATA) {
			shub_say("a50s_shub: report tag=0x%02x len=%u d=%02x %02x %02x %02x\n",
			    tag, msg_len, idx < msg_len ? df[idx] : 0, idx + 1 < msg_len ? df[idx + 1] : 0,
			    idx + 2 < msg_len ? df[idx + 2] : 0, idx + 3 < msg_len ? df[idx + 3] : 0);
			break;
		}
		if (idx + 3u > msg_len) break;
		uint8_t stype = df[idx++];
		uint16_t cnt = le16(df + idx);
		idx += 2u;
		uint32_t dlen = 0;
		switch (stype) {
		case SSP_TYPE_ACCEL: dlen = 6u; break;
		case SSP_TYPE_MAG:   dlen = 7u; break;
		case SSP_TYPE_GYRO:  dlen = 6u; break;
		case SSP_TYPE_LIGHT: dlen = 28u; break;
		case SSP_TYPE_PROX:  dlen = 3u; break;
		default: dlen = 0u; break;
		}
		if (dlen == 0u) break;
		while (cnt > 0 && idx + dlen + 8u <= msg_len) {
			const uint8_t *d = df + idx;
			uint64_t hub_ns = le64(df + idx + dlen);
			idx += dlen + 8u;
			cnt--;
			struct hakios_sensor_sample samp;
			samp.time = mach_absolute_time();
			samp.hub_ns = hub_ns;
			samp.scale = 0;
			samp.v[0] = samp.v[1] = samp.v[2] = samp.v[3] = 0;
			if (stype == SSP_TYPE_ACCEL) {
				samp.type = HAKIOS_SENSOR_ACCEL;
				samp.scale = 8;
				samp.v[0] = (int16_t)le16(d);
				samp.v[1] = (int16_t)le16(d + 2);
				samp.v[2] = (int16_t)le16(d + 4);
				sensor_push(&samp);
			} else if (stype == SSP_TYPE_GYRO) {
				samp.type = HAKIOS_SENSOR_GYRO;
				samp.v[0] = (int32_t)(int16_t)le16(d) * 1000;
				samp.v[1] = (int32_t)(int16_t)le16(d + 2) * 1000;
				samp.v[2] = (int32_t)(int16_t)le16(d + 4) * 1000;
				sensor_push(&samp);
			} else if (stype == SSP_TYPE_MAG) {
				samp.type = HAKIOS_SENSOR_MAG;
				samp.v[0] = (int16_t)le16(d);
				samp.v[1] = (int16_t)le16(d + 2);
				samp.v[2] = (int16_t)le16(d + 4);
				samp.v[3] = d[6];
				sensor_push(&samp);
			} else if (stype == SSP_TYPE_LIGHT) {
				samp.type = HAKIOS_SENSOR_LIGHT;
				samp.v[0] = (int32_t)le32(d);
				samp.v[1] = (int32_t)le32(d + 4);
				sensor_push(&samp);
			} else if (stype == SSP_TYPE_PROX) {
				samp.type = HAKIOS_SENSOR_PROXIMITY;
				samp.v[0] = d[0];
				samp.v[1] = (int32_t)le16(d + 1);
				sensor_push(&samp);
			}
		}
	}
}

static uint8_t
ssp_type_of(uint32_t htype)
{
	switch (htype) {
	case HAKIOS_SENSOR_ACCEL: return SSP_TYPE_ACCEL;
	case HAKIOS_SENSOR_GYRO:  return SSP_TYPE_GYRO;
	case HAKIOS_SENSOR_MAG:   return SSP_TYPE_MAG;
	case HAKIOS_SENSOR_LIGHT: return SSP_TYPE_LIGHT;
	case HAKIOS_SENSOR_PROXIMITY: return SSP_TYPE_PROX;
	default: return 0u;
	}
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
	volatile struct chub_ipc_evt *evt_c2a = (volatile struct chub_ipc_evt *)(g_sram + CHUB_IPC_OFF + 2u * sizeof(struct chub_ipc_buf));
	volatile struct chub_ipc_evt *evt_a2c = (volatile struct chub_ipc_evt *)(g_sram + CHUB_IPC_OFF + 2u * sizeof(struct chub_ipc_buf) + sizeof(struct chub_ipc_evt));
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
			/* 2c. Enable sensor-ldo-en (gpm21-0 = 1 at 0x11C202A0) before CHUB probes sensors */
			vm_offset_t cmgp_pin = ml_io_map(CHUB_CMGP_PIN_PA, 0x1000);
			if (cmgp_pin) {
				uint32_t con = rd32(cmgp_pin, CHUB_GPM21_OFF + 0x00u);
				uint32_t dat = rd32(cmgp_pin, CHUB_GPM21_OFF + 0x04u);
				wr32(cmgp_pin, CHUB_GPM21_OFF + 0x00u, (con & ~0xFu) | 0x1u);
				wr32(cmgp_pin, CHUB_GPM21_OFF + 0x04u, dat | 0x1u);
				IOSleep(20);
			}

			/* 3. Load bl (1008 B) + os (164864 B) + clear ipc_map */
			volatile uint8_t *sram_b = (volatile uint8_t *)g_sram;
			for (size_t i = 0; i < sizeof(a50s_shub_bl); i++) sram_b[i] = a50s_shub_bl[i];
			for (size_t i = sizeof(a50s_shub_bl); i < 0x1000u; i++) sram_b[i] = 0;
			for (size_t i = 0; i < sizeof(a50s_shub_os); i++) sram_b[0x1000u + i] = a50s_shub_os[i];
			for (size_t i = 0; i < CHUB_IPC_SIZE; i++) sram_b[CHUB_IPC_OFF + i] = 0;
			c2a->empty = 1;
			a2c->empty = 1;
			evt_c2a->ctrl.empty = 1;
			evt_a2c->ctrl.empty = 1;
			for (uint32_t i = 0; i < IPC_EVT_NUM; i++) {
				evt_c2a->data[i].evt = IPC_EVT_INVAL;
				evt_c2a->data[i].irq = IPC_EVT_INVAL;
				evt_a2c->data[i].evt = IPC_EVT_INVAL;
				evt_a2c->data[i].irq = IPC_EVT_INVAL;
			}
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
		wr32(g_mbox, MBOX_INTCR0, 0xFFFF0000u);
		for (uint32_t t = 1; t <= HAKIOS_SENSOR_PROXIMITY; t++) {
			s_req_ms[t] = boot_rate_ms(t);
			s_cur_ms[t] = 0;
		}
		s_rate_dirty = 1;
		(void)ssp_send_cmd(a2c, evt_a2c, SSP_CMD_GETVALUE, SSP_TYPE_MCU, SSP_SUB_SCAN_RESULT, NULL, 0u);
		(void)ssp_send_cmd(a2c, evt_a2c, SSP_CMD_GETVALUE, SSP_TYPE_MCU, SSP_SUB_VERSION, NULL, 0u);
		shub_say("a50s_shub: SSP IPC active, streaming sensors\n");

		uint32_t loop_ticks = 0;
		for (;;) {
			if (s_rate_dirty) {
				s_rate_dirty = 0;
				for (uint32_t t = 1; t <= HAKIOS_SENSOR_PROXIMITY; t++) {
					uint8_t st = ssp_type_of(t);
					uint32_t want = s_req_ms[t], cur = s_cur_ms[t];
					if (st == 0u || want == cur) continue;
					uint8_t pl[8] = {
						(uint8_t)(want & 0xFFu), (uint8_t)((want >> 8) & 0xFFu),
						(uint8_t)((want >> 16) & 0xFFu), (uint8_t)((want >> 24) & 0xFFu),
						0, 0, 0, 0
					};
					if (want == 0u) {
						(void)ssp_send_cmd(a2c, evt_a2c, SSP_CMD_REMOVE, st, 0u, pl, 4u);
					} else if (cur == 0u) {
						(void)ssp_send_cmd(a2c, evt_a2c, SSP_CMD_ADD, st, 0u, pl, 8u);
					} else {
						(void)ssp_send_cmd(a2c, evt_a2c, SSP_CMD_CHANGERATE, st, 0u, pl, 8u);
					}
					s_cur_ms[t] = want;
				}
			}

			while (evt_c2a->ctrl.dq != evt_c2a->ctrl.eq && evt_c2a->ctrl.dq < IPC_EVT_NUM) {
				evt_c2a->data[evt_c2a->ctrl.dq].status = 0u;
				evt_c2a->ctrl.dq = (evt_c2a->ctrl.dq + 1u) % IPC_EVT_NUM;
				evt_c2a->ctrl.full = 0u;
			}
			if (evt_c2a->ctrl.dq == evt_c2a->ctrl.eq) evt_c2a->ctrl.empty = 1u;

			while (c2a->dq != c2a->eq && c2a->dq < IPC_CH_BUF_NUM) {
				volatile struct chub_channel_buf *rx = &c2a->ch[c2a->dq];
				uint32_t sz = rx->size;
				if (sz > PACKET_SIZE_MAX) sz = PACKET_SIZE_MAX;
				uint8_t local[PACKET_SIZE_MAX];
				for (uint32_t i = 0; i < sz; i++) local[i] = rx->buf[i];
				c2a->dq = (c2a->dq + 1u) % IPC_CH_BUF_NUM;
				c2a->full = 0u;
				ssp_parse_packet(local, sz);
			}
			if (c2a->dq == c2a->eq) c2a->empty = 1u;
			wr32(g_mbox, MBOX_INTCR0, 0xFFFF0000u);
			loop_ticks++;
			if (loop_ticks == 50u && s_seen_mask == 0u) {
				vm_offset_t dgpr = ml_io_map(CHUB_DUMPGPR_PA, 0x1000);
				shub_say("a50s_shub: diag 500ms: a2c(%u,%u) c2a(%u,%u) ea2c(%u,%u) ec2a(%u,%u) SR0=0x%08x SR1=0x%08x PCR=0x%08x\n",
				    a2c->eq, a2c->dq, c2a->eq, c2a->dq,
				    evt_a2c->ctrl.eq, evt_a2c->ctrl.dq, evt_c2a->ctrl.eq, evt_c2a->ctrl.dq,
				    rd32(g_mbox, MBOX_INTSR0), rd32(g_mbox, MBOX_INTSR1),
				    dgpr ? rd32(dgpr, 0x04u) : 0xDEADu);
			}
			IOSleep(10);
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

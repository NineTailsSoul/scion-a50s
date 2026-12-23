/*
 * Galaxy A50s (SM-A507FN / Exynos 9611) vibration motor driver (sec_vib).
 * Verified directly from a50s_live.dts + live /sys/firmware/devicetree/base/sec_vib:
 *   sec_vib,ldo_en = <0xad 0x01 0x00>  ->  pinctrl_0 (0x11850000) GPA2 (+0x060) pin 1
 *   sec_vib,ldo_type = <1>, max_timeout = <10000 ms>
 *
 * Gated on boot-arg a50s_vib=1.
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>
#include <miscfs/devfs/devfs.h>

#define PINCTRL_0_PA    0x11850000ULL
#define GPA2_OFF        0x060u
#define GPIO_CON        0x00u
#define GPIO_DAT        0x04u
#define VIB_PIN         1u

static vm_offset_t vib_pin_base;
static bool vib_on;

static inline uint32_t vib_rd32(uint32_t o) { return *(volatile uint32_t *)(vib_pin_base + o); }
static inline void vib_wr32(uint32_t o, uint32_t v) { *(volatile uint32_t *)(vib_pin_base + o) = v; }

static void
vib_say(const char *fmt, ...)
{
	va_list ap;
	char buf[160];

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	printf("%s", buf);
	loader_log_line(buf);
}

static void
vib_set(bool on)
{
	uint32_t dat;

	if (vib_pin_base == 0 || vib_on == on) {
		return;
	}
	dat = vib_rd32(GPA2_OFF + GPIO_DAT);
	if (on) {
		dat |= (1u << VIB_PIN);
	} else {
		dat &= ~(1u << VIB_PIN);
	}
	vib_wr32(GPA2_OFF + GPIO_DAT, dat);
	vib_on = on;
}

static void
vib_pulse_ms(uint32_t ms)
{
	if (ms > 1000) {
		ms = 1000;
	}
	vib_set(true);
	IOSleep(ms);
	vib_set(false);
}

static int
vib_open(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static int
vib_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static int
vib_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint8_t buf[64];
	int len = (int)MIN(uio_resid(uio), (user_ssize_t)sizeof(buf));
	int err;

	if (len <= 0) {
		return 0;
	}
	err = uiomove((caddr_t)buf, len, uio);
	if (err != 0) {
		return err;
	}
	/* Trigger a crisp 18 ms tactile pulse on any non-zero actuator sample write */
	for (int i = 0; i < len; i++) {
		if (buf[i] != 0) {
			vib_pulse_ms(18);
			break;
		}
	}
	return 0;
}

static const struct cdevsw vib_cdevsw = {
	.d_open = vib_open, .d_close = vib_close, .d_read = eno_rdwrt, .d_write = vib_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

static void
a50s_vib_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint32_t mode = 0;
	uint32_t con;
	int major;

	if (!PE_parse_boot_argn("a50s_vib", &mode, sizeof(mode)) || mode == 0) {
		return;
	}
	vib_pin_base = ml_io_map(PINCTRL_0_PA, 0x1000);
	if (vib_pin_base == 0) {
		vib_say("a50s_vib: ml_io_map failed\n");
		return;
	}
	/* Configure GPA2-1 as output (func 1), default LOW */
	con = vib_rd32(GPA2_OFF + GPIO_CON);
	con = (con & ~(0xFu << (VIB_PIN * 4u))) | (0x1u << (VIB_PIN * 4u));
	vib_wr32(GPA2_OFF + GPIO_CON, con);
	vib_wr32(GPA2_OFF + GPIO_DAT, vib_rd32(GPA2_OFF + GPIO_DAT) & ~(1u << VIB_PIN));

	major = cdevsw_add(-1, &vib_cdevsw);
	if (major >= 0) {
		(void)devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-haptic");
	}
	vib_say("a50s_vib: GPA2-1 ready (/dev/hakios-haptic), pulsing 80 ms self-test\n");
	vib_pulse_ms(80);
}

void
hakios_a50s_vib_init(void)
{
	thread_t th;

	if (kernel_thread_start(a50s_vib_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	}
}

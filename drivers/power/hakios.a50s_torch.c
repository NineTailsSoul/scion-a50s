/*
 * Galaxy A50s (SM-A507FN / Exynos 9611) rear flashlight / torch driver.
 * Verified directly from a50s_live.dts line 5641 (sm5713-fled@0):
 *   torch-en-gpio = <0xac 0x03 0x00>  ->  pinctrl_0 (0x11850000) GPA1 (+0x040) pin 3
 *
 * Gated on boot-arg a50s_torch=1.
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

#define PINCTRL_0_PA    0x11850000ULL
#define GPA1_OFF        0x040u
#define GPIO_CON        0x00u
#define GPIO_DAT        0x04u
#define TORCH_PIN       3u

static vm_offset_t torch_pin_base;
static bool torch_on;
extern bool hakios_sm5713_is_ready(void);
extern bool hakios_sm5713_fled_torch(bool on);

static inline uint32_t torch_rd32(uint32_t o) { return *(volatile uint32_t *)(torch_pin_base + o); }
static inline void torch_wr32(uint32_t o, uint32_t v) { *(volatile uint32_t *)(torch_pin_base + o) = v; }

static void
torch_say(const char *fmt, ...)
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
torch_set(bool on)
{
	uint32_t dat;

	if (torch_pin_base == 0 || torch_on == on) {
		return;
	}
	dat = torch_rd32(GPA1_OFF + GPIO_DAT);
	if (on) {
		(void)hakios_sm5713_fled_torch(true);
		dat |= (1u << TORCH_PIN);
		torch_wr32(GPA1_OFF + GPIO_DAT, dat);
	} else {
		dat &= ~(1u << TORCH_PIN);
		torch_wr32(GPA1_OFF + GPIO_DAT, dat);
		(void)hakios_sm5713_fled_torch(false);
	}
	torch_on = on;
}

static int
torch_open(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static int
torch_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static int
torch_read(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint32_t level = torch_on ? 1000u : 0u;

	if (uio_resid(uio) < (user_ssize_t)sizeof(level)) {
		return EINVAL;
	}
	return uiomove((caddr_t)&level, sizeof(level), uio);
}

static int
torch_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	if (uio_resid(uio) == (user_ssize_t)sizeof(uint32_t)) {
		uint32_t level = 0;
		int err = uiomove((caddr_t)&level, sizeof(level), uio);
		if (err != 0) {
			return err;
		}
		torch_set(level > 0);
		return 0;
	}
	char c = '0';
	int err = uiomove(&c, 1, uio);

	if (err != 0) {
		return err;
	}
	torch_set(c != '0' && c != '\n' && c != '\r' && c != '\0');
	return 0;
}

static const struct cdevsw torch_cdevsw = {
	.d_open = torch_open, .d_close = torch_close, .d_read = torch_read, .d_write = torch_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

static void
a50s_torch_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint32_t mode = 0;
	uint32_t con;
	int major;

	if (!PE_parse_boot_argn("a50s_torch", &mode, sizeof(mode)) || mode == 0) {
		return;
	}
	torch_pin_base = ml_io_map(PINCTRL_0_PA, 0x1000);
	if (torch_pin_base == 0) {
		torch_say("a50s_torch: ml_io_map failed\n");
		return;
	}
	/* Configure GPA1-3 as output (func 1), default LOW */
	con = torch_rd32(GPA1_OFF + GPIO_CON);
	con = (con & ~(0xFu << (TORCH_PIN * 4u))) | (0x1u << (TORCH_PIN * 4u));
	torch_wr32(GPA1_OFF + GPIO_CON, con);
	torch_wr32(GPA1_OFF + GPIO_DAT, torch_rd32(GPA1_OFF + GPIO_DAT) & ~(1u << TORCH_PIN));

	major = cdevsw_add(-1, &torch_cdevsw);
	if (major >= 0) {
		(void)devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-torch");
	}
	for (int i = 0; i < 20 && !hakios_sm5713_is_ready(); i++) {
		IOSleep(100);
	}
	torch_say("a50s_torch: GPA1-3 ready (/dev/hakios-torch), sm5713=%d, blinking 150 ms self-test\n",
	    hakios_sm5713_is_ready() ? 1 : 0);
	torch_set(true);
	IOSleep(150);
	torch_set(false);
}

void
hakios_a50s_torch_init(void)
{
	thread_t th;

	if (kernel_thread_start(a50s_torch_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	}
}

/*
 * Galaxy A50s (SM-A507FN / Exynos 9611) audio bring-up & speaker/mic driver:
 *   - DSP:         Samsung ABOX @ 0x14A50000 (CPU off / bypass mode, no firmware)
 *   - Clock block: DISPAUD CMU @ 0x14980000 (from universal9611 cmucal-sfr.c)
 *   - Pinmux:      pinctrl_2 @ 0x14A60000 (gpb0-1..4 UAIF0, gpb2-0..3 UAIF2)
 *   - Codec (mic): Realtek RT5665 @ 0x1b on i2c_6 (0x13890000, gpp1-4/gpp1-5)
 *   - Amp (spk):   Richtek RT5510 @ 0x34 on hsi2c_3 (0x11D10000)
 *
 * SAFETY: pd-dispaud (0x11864000) is SHARED with the OLED display (DECON/DSIM0).
 * This driver ONLY checks pd-dispaud status and NEVER powers it off.
 *
 * Gated on boot-arg:
 *   a50s_audio=0 (default): off
 *   a50s_audio=1:           safe read-only probe of DISPAUD/ABOX/pinctrl_2/RT5665/hsi2c_3
 *   a50s_audio=2:           probe + enable UAIF0/UAIF2 clocks/pins, RT5665 MICBIAS2/IN3,
 *                           RT5510 DEVID probe + register /dev/hakios-audio & /dev/hakios-mic
 */

#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.audio.h>
#include <sys/hakios.log.h>
#include <sys/hakios.xnu.h>
#include <sys/systm.h>

/* Verified from a50s_live.dts */
#define PMU_DISPAUD_PA          0x11864000ULL
#define PMU_DISPAUD_STATUS      0x04u
#define ABOX_SYSREG_PA          0x14810000ULL
#define ABOX_SFR_PA             0x14A50000ULL
#define ABOX_SFR_SIZE           0x3000
#define ABOX_PINCTRL2_PA        0x14A60000ULL
#define HSI2C3_PA               0x11D10000ULL

/* Verified from universal9611 cmucal-sfr.c (S5E9610) */
#define CMU_DISPAUD_PA          0x14980000ULL
#define CMU_DISPAUD_SIZE        0x4000
#define DISPAUD_PLL_CON0_AUD    0x0160u
#define DISPAUD_MUX_UAIF0       0x1010u
#define DISPAUD_MUX_UAIF2       0x1018u
#define DISPAUD_DIV_AUDIF       0x1800u
#define DISPAUD_DIV_UAIF0       0x1824u
#define DISPAUD_DIV_UAIF2       0x182Cu
#define DISPAUD_GAT_BCLK_UAIF0  0x2000u
#define DISPAUD_GAT_BCLK_UAIF2  0x2008u
#define DISPAUD_GAT_ABOX_ACLK   0x2020u

/* ABOX core offsets (verified from universal9611 sound/soc/samsung/abox/abox.h) */
#define ABOX_IP_INDEX           0x0000u
#define ABOX_IP_INDEX_VAL       0x41424F58u     /* "ABOX" */
#define ABOX_SYSPOWER_CTRL      0x0010u
#define ABOX_QCHANNEL_DISABLE   0x0038u
#define ABOX_ROUTE_CTRL0        0x0040u
#define ABOX_ROUTE_CTRL1        0x0044u
#define ABOX_SPUS_CTRL0         0x0200u
#define ABOX_SPUS_CTRL1         0x0204u
#define ABOX_SPUS_SBANK_RDMA0   0x0220u
#define ABOX_SPUS_SIFS_CNT0     0x0280u
#define ABOX_SPUS_SIFS_CNT1     0x0284u
#define ABOX_SPUM_CTRL0         0x0300u
#define ABOX_UAIF0_OFF          0x0500u
#define ABOX_UAIF2_OFF          0x0520u
#define ABOX_UAIF_STATUS_OFF    0x0Cu
#define ABOX_RDMA0_OFF          0x1000u
#define ABOX_RDMA_CTRL0         0x00u
#define ABOX_RDMA_BUF_STR       0x08u
#define ABOX_RDMA_BUF_END       0x0Cu
#define ABOX_RDMA_BUF_OFFSET    0x10u
#define ABOX_RDMA_STR_POINT     0x14u
#define ABOX_RDMA_VOL_FACTOR    0x18u
#define ABOX_RDMA_SBACK_LIMIT   0x20u
#define ABOX_RDMA_STATUS        0x30u
#define ABOX_WDMA1_OFF          0x2100u

/* Verified from a50s_live.dts: abox_rmem@0xE9400000 size 0x2800000 */
#define ABOX_RMEM_PA            0xE9400000ULL
#define ABOX_MIC_RMEM_PA        0xE9500000ULL
#define ABOX_RING_BYTES         16384u          /* 8 periods x 512 stereo 16-bit frames */
#define ABOX_PERIOD_BYTES       2048u           /* 512 frames @ 48 kHz = ~10.67 ms */

/* pinctrl_2 bank offsets (Exynos 9611 standard 0x20 stride) */
#define GPB0_OFF                0x000u          /* gpb0-1..4: UAIF0 */
#define GPB2_OFF                0x040u          /* gpb2-0..3: UAIF2 */
#define GPIO_CON                0x00u
#define GPIO_PUD                0x08u

/* i2c_6 for Realtek RT5665 @ 0x1b (verified live: VENDOR_ID=0x10ec DEVICE_ID=0x6451) */
#define CMU_PERI_PA             0x10030000ULL
#define CMU_PERI_SIZE           0x8000
#define CMU_GOUT_I2C6_PCLK      0x2064u
#define CMU_QCH_I2C6            0x3034u
#define PINCTRL_4_PA            0x139B0000ULL
#define GPP1_OFF                0x020u          /* gpp1-4 SDA, gpp1-5 SCL */
#define I2C6_PA                 0x13890000ULL
#define I2C6_SIZE               0x1000
#define IICCON                  0x00u
#define IICSTAT                 0x04u
#define IICDS                   0x0Cu
#define IICLC                   0x10u
#define IICCON_ACK_EN           (1u << 7)
#define IICCON_CLK_PCLK512      (1u << 6)
#define IICCON_IRQ_EN           (1u << 5)
#define IICCON_IRQPEND          (1u << 4)
#define IICCON_TX_ACK           (IICCON_ACK_EN | IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)
#define IICCON_NO_ACK           (IICCON_CLK_PCLK512 | IICCON_IRQ_EN | 0x03u)
#define IICSTAT_MTX_STOP        0xD0u
#define IICSTAT_MTX_START       0xF0u
#define IICSTAT_MRX_STOP        0x90u
#define IICSTAT_MRX_START       0xB0u
#define IICSTAT_BUSY            (1u << 5)
#define IICSTAT_NACK            (1u << 0)

#define RT5665_ADDR             0x1Bu
#define RT5665_IN3_IN4          0x000Du
#define RT5665_PWR_DIG_1        0x0061u
#define RT5665_PWR_DIG_2        0x0062u
#define RT5665_PWR_ANLG_1       0x0063u
#define RT5665_PWR_ANLG_2       0x0064u
#define RT5665_MICBIAS_2        0x0094u
#define RT5665_VENDOR_ID_1      0x00FEu
#define RT5665_DEVICE_ID        0x00FFu

static inline uint32_t aud_rd32(vm_offset_t b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static inline void aud_wr32(vm_offset_t b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }

static void
aud_say(const char *fmt, ...)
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
		if (aud_rd32(i2c, IICCON) & IICCON_IRQPEND) {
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
		if ((aud_rd32(i2c, IICSTAT) & IICSTAT_BUSY) == 0) {
			return true;
		}
		delay(5);
	}
	return false;
}

static bool
rt5665_rd16(vm_offset_t i2c, uint16_t reg, uint16_t *out)
{
	uint8_t b[2];

	if (!i2c6_wait_idle(i2c)) {
		return false;
	}
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	aud_wr32(i2c, IICSTAT, IICSTAT_MTX_START);
	aud_wr32(i2c, IICDS, (uint32_t)(RT5665_ADDR << 1));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_tx;

	aud_wr32(i2c, IICDS, (uint32_t)(reg >> 8));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_tx;

	aud_wr32(i2c, IICDS, (uint32_t)(reg & 0xFFu));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_tx;

	aud_wr32(i2c, IICSTAT, IICSTAT_MRX_START);
	aud_wr32(i2c, IICDS, (uint32_t)((RT5665_ADDR << 1) | 1u));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail_rx;

	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c)) goto fail_rx;
	b[0] = (uint8_t)(aud_rd32(i2c, IICDS) & 0xFFu);

	aud_wr32(i2c, IICCON, IICCON_NO_ACK);
	if (!i2c6_wait_pend(i2c)) goto fail_rx;
	b[1] = (uint8_t)(aud_rd32(i2c, IICDS) & 0xFFu);

	aud_wr32(i2c, IICSTAT, IICSTAT_MRX_STOP);
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	*out = (uint16_t)(((uint16_t)b[0] << 8) | b[1]);
	return true;

fail_rx:
	aud_wr32(i2c, IICSTAT, IICSTAT_MRX_STOP);
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	return false;
fail_tx:
	aud_wr32(i2c, IICSTAT, IICSTAT_MTX_STOP);
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	return false;
}

static bool
rt5665_wr16(vm_offset_t i2c, uint16_t reg, uint16_t val)
{
	if (!i2c6_wait_idle(i2c)) {
		return false;
	}
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	aud_wr32(i2c, IICSTAT, IICSTAT_MTX_START);
	aud_wr32(i2c, IICDS, (uint32_t)(RT5665_ADDR << 1));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail;

	aud_wr32(i2c, IICDS, (uint32_t)(reg >> 8));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail;

	aud_wr32(i2c, IICDS, (uint32_t)(reg & 0xFFu));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail;

	aud_wr32(i2c, IICDS, (uint32_t)(val >> 8));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail;

	aud_wr32(i2c, IICDS, (uint32_t)(val & 0xFFu));
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	if (!i2c6_wait_pend(i2c) || (aud_rd32(i2c, IICSTAT) & IICSTAT_NACK)) goto fail;

	aud_wr32(i2c, IICSTAT, IICSTAT_MTX_STOP);
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	return true;
fail:
	aud_wr32(i2c, IICSTAT, IICSTAT_MTX_STOP);
	aud_wr32(i2c, IICCON, IICCON_TX_ACK);
	return false;
}

/* Verified from scion-kernel hakios.exynos_hsi2c.c (Exynos HSI2C auto mode) */
#define HSI2C_CTL               0x00u
#define HSI2C_CTL_MASTER        (1u << 3)
#define HSI2C_CTL_RXCHON        (1u << 6)
#define HSI2C_CTL_TXCHON        (1u << 7)
#define HSI2C_FIFO_CTL          0x04u
#define HSI2C_TRAILING          0x08u
#define HSI2C_INT_EN            0x20u
#define HSI2C_INT_STAT          0x24u
#define HSI2C_INT_DONE          (1u << 7)
#define HSI2C_INT_ERRORS        (0xFu << 8)
#define HSI2C_FIFO_STAT         0x30u
#define HSI2C_TX_FULL           (1u << 7)
#define HSI2C_TX_EMPTY          (1u << 8)
#define HSI2C_RX_EMPTY          (1u << 24)
#define HSI2C_TX_DATA           0x34u
#define HSI2C_RX_DATA           0x38u
#define HSI2C_CONF              0x40u
#define HSI2C_CONF_AUTO         (1u << 31)
#define HSI2C_AUTO_CONF         0x44u
#define HSI2C_AUTO_READ         (1u << 16)
#define HSI2C_AUTO_STOP         (1u << 17)
#define HSI2C_AUTO_RUN          (1u << 31)
#define HSI2C_TIMEOUT           0x48u
#define HSI2C_TRANS_STATUS      0x50u
#define HSI2C_MASTER_BUSY       (1u << 17)
#define HSI2C_ADDR              0x70u
#define HSI2C_USI_CON           0xC4u
#define HSI2C_CTL_SW_RST        (1u << 31)

/* Verified from universal9611 rt5510.c / rt5510.h (smart speaker amp @ 0x34) */
#define RT5510_ADDR             0x34u
#define RT5510_REG_DEVID        0x00u
#define RT5510_REG_SYSTEM_CTRL  0x03u
#define RT5510_REG_SERIAL_CFG1  0x10u
#define RT5510_REG_TDM_CFG3     0x15u
#define RT5510_REG_VOL_CTRL     0x29u

static uint32_t
hsi2c3_msg(vm_offset_t r, uint8_t addr, bool reading, uint8_t *buf, uint32_t len, bool stop)
{
	uint32_t trigger = len < 8 ? len : 8, done = 0, status = 0;

	aud_wr32(r, HSI2C_INT_STAT, aud_rd32(r, HSI2C_INT_STAT));
	aud_wr32(r, HSI2C_FIFO_CTL, 0x3u | (trigger << 4) | (trigger << 16));
	aud_wr32(r, HSI2C_CTL, HSI2C_CTL_MASTER | (reading ? HSI2C_CTL_RXCHON : HSI2C_CTL_TXCHON));
	aud_wr32(r, HSI2C_ADDR, (uint32_t)addr << 10);
	aud_wr32(r, HSI2C_INT_EN, HSI2C_INT_DONE | HSI2C_INT_ERRORS);
	aud_wr32(r, HSI2C_AUTO_CONF, len | (reading ? HSI2C_AUTO_READ : 0u) | (stop ? HSI2C_AUTO_STOP : 0u));
	aud_wr32(r, HSI2C_AUTO_CONF, aud_rd32(r, HSI2C_AUTO_CONF) | HSI2C_AUTO_RUN);

	bool got_done = false;

	for (int i = 0; i < 100000; i++) {
		uint32_t fifo = aud_rd32(r, HSI2C_FIFO_STAT);
		status = aud_rd32(r, HSI2C_INT_STAT);
		if (status & HSI2C_INT_ERRORS) {
			return status & HSI2C_INT_ERRORS;
		}
		if (reading) {
			while (done < len && !(fifo & HSI2C_RX_EMPTY)) {
				buf[done++] = (uint8_t)aud_rd32(r, HSI2C_RX_DATA);
				fifo = aud_rd32(r, HSI2C_FIFO_STAT);
			}
			if (done == len) {
				got_done = true;
				break;
			}
		} else {
			while (done < len && !(fifo & HSI2C_TX_FULL)) {
				aud_wr32(r, HSI2C_TX_DATA, buf[done++]);
				fifo = aud_rd32(r, HSI2C_FIFO_STAT);
			}
			if (done == len && (status & HSI2C_INT_DONE) && (fifo & HSI2C_TX_EMPTY)) {
				got_done = true;
				break;
			}
		}
		delay(1);
	}
	for (int i = 0; stop && (aud_rd32(r, HSI2C_TRANS_STATUS) & HSI2C_MASTER_BUSY) && i < 10000; i++) {
		delay(1);
	}
	return got_done ? 0u : 0xDEADu;
}

static uint32_t
rt5510_wr_bytes(vm_offset_t r, uint8_t reg, const uint8_t *data, uint32_t len)
{
	uint8_t pkt[5];

	if (len > 4) {
		return 1u;
	}
	pkt[0] = reg;
	memcpy(pkt + 1, data, len);
	return hsi2c3_msg(r, RT5510_ADDR, false, pkt, 1u + len, true);
}

static uint32_t
rt5510_rd_bytes(vm_offset_t r, uint8_t reg, uint8_t *out, uint32_t len)
{
	uint32_t err = hsi2c3_msg(r, RT5510_ADDR, false, &reg, 1u, true);

	if (err) {
		return err;
	}
	delay(50);
	err = hsi2c3_msg(r, RT5510_ADDR, true, out, len, true);
	if (err) {
		aud_say("a50s_audio: rt5510 rd(0x%02x) err=%u INT=%08x FIFO=%08x TRANS=%08x\n",
		    reg, err, aud_rd32(r, HSI2C_INT_STAT), aud_rd32(r, HSI2C_FIFO_STAT),
		    aud_rd32(r, HSI2C_TRANS_STATUS));
	}
	return err;
}

static uint32_t a50s_sink_frames;
#define SOFT_RING_FRAMES        16384u
static int16_t a50s_soft_ring[SOFT_RING_FRAMES * 2];
static volatile uint32_t a50s_soft_wr, a50s_soft_rd;

static uint32_t
a50s_audio_sink(const int16_t *samples, uint32_t frames)
{
	uint32_t wr = a50s_soft_wr;
	uint32_t rd = a50s_soft_rd;
	uint32_t space = SOFT_RING_FRAMES - (wr - rd);
	uint32_t take = frames < space ? frames : space;

	for (uint32_t i = 0; i < take; i++) {
		uint32_t idx = ((wr + i) & (SOFT_RING_FRAMES - 1u)) * 2u;
		a50s_soft_ring[idx] = samples[i * 2u];
		a50s_soft_ring[idx + 1u] = samples[i * 2u + 1u];
	}
	a50s_soft_wr = wr + take;
	a50s_sink_frames += take;
	return take;
}

/* Simple 16-entry quarter-wave sine table for gentle 440 Hz startup beep (-18 dBFS) */
static int16_t
beep_sample(uint32_t idx)
{
	static const int16_t q[16] = {
		0, 392, 780, 1161, 1530, 1885, 2222, 2537,
		2828, 3092, 3326, 3528, 3696, 3827, 3922, 3977
	};
	uint32_t ph = idx & 63u;
	if (ph < 16u) return q[ph];
	if (ph < 32u) return q[31u - ph];
	if (ph < 48u) return (int16_t)-q[ph - 32u];
	return (int16_t)-q[63u - ph];
}

static void
a50s_spk_stream_loop(vm_offset_t abox)
{
	vm_offset_t ring = ml_io_map(ABOX_RMEM_PA, ABOX_RING_BYTES);
	volatile int16_t *dma = (volatile int16_t *)ring;
	uint32_t wr_period = 0;
	uint32_t r0_ctrl0;

	if (ring == 0) {
		aud_say("a50s_audio: failed to map ABOX_RMEM_PA\n");
		return;
	}
	/* Fill ring with gentle 440 Hz test tone (~0.34 s) */
	for (uint32_t i = 0; i < ABOX_RING_BYTES / 4u; i++) {
		int16_t s = beep_sample(i);
		dma[i * 2u] = s;
		dma[i * 2u + 1u] = s;
	}

	/* Verified from a50s_live.dts line 2686: sysmmu_abox@14920000 (disable translation -> bypass) */
	{
		vm_offset_t smmu = ml_io_map(0x14920000ULL, 0x1000);
		if (smmu != 0) {
			uint32_t sctrl = aud_rd32(smmu, 0x00u);
			aud_say("a50s_audio: sysmmu_abox@14920000 CTRL=%08x -> 0\n", sctrl);
			aud_wr32(smmu, 0x00u, 0u);
			aud_say("a50s_audio: sysmmu_abox CTRL now=%08x\n", aud_rd32(smmu, 0x00u));
		}
	}

	/* Power DRAM path & hold ACLK + BCLK_UAIF2 Q-channels on */
	aud_wr32(abox, ABOX_SYSPOWER_CTRL, 1u);
	aud_wr32(abox, ABOX_QCHANNEL_DISABLE, aud_rd32(abox, ABOX_QCHANNEL_DISABLE) | (1u << 0) | (1u << 4));

	/* Route RDMA0 -> SPUS OUT0 -> SIFS1 -> UAIF2 (broken headphone jack completely ignored!) */
	aud_wr32(abox, ABOX_SPUS_SBANK_RDMA0, (aud_rd32(abox, ABOX_SPUS_SBANK_RDMA0) & ~(0x3FFu << 20)) | (32u << 20));
	aud_wr32(abox, ABOX_SPUS_CTRL0, aud_rd32(abox, ABOX_SPUS_CTRL0) & ~0xFu);
	aud_wr32(abox, ABOX_SPUS_CTRL1, aud_rd32(abox, ABOX_SPUS_CTRL1) & ~(0x7u << 16));
	aud_wr32(abox, ABOX_ROUTE_CTRL0, (aud_rd32(abox, ABOX_ROUTE_CTRL0) & ~(0xFu << 8)) | (2u << 8));

	/* Program RDMA0 ring in abox_rmem (below 4 GB) */
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_BUF_STR, (uint32_t)ABOX_RMEM_PA);
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_BUF_END, (uint32_t)(ABOX_RMEM_PA + ABOX_RING_BYTES));
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_BUF_OFFSET, ABOX_PERIOD_BYTES);
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_STR_POINT, (uint32_t)ABOX_RMEM_PA);
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_VOL_FACTOR, 0x00800000u);
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_SBACK_LIMIT, (4u << 4)); /* 512 bytes / 128 = 4 */

	/* Set DISPAUD DIV_AUDIF (1179.648 / 16 = 73.728 MHz) & DIV_UAIF2 (73.728 / 48 = 1.536 MHz BCLK) */
	{
		vm_offset_t dcmu = ml_io_map(CMU_DISPAUD_PA, CMU_DISPAUD_SIZE);
		if (dcmu != 0) {
			uint32_t d_aud = aud_rd32(dcmu, DISPAUD_DIV_AUDIF);
			uint32_t d_u2 = aud_rd32(dcmu, DISPAUD_DIV_UAIF2);
			aud_wr32(dcmu, DISPAUD_DIV_AUDIF, (d_aud & ~0x3Fu) | 15u);
			aud_wr32(dcmu, DISPAUD_DIV_UAIF2, (d_u2 & ~0xFFu) | 47u);
			/* Force manual clock enable (bit 20 | bit 21) on ACLK & BCLK_UAIF2 */
			aud_wr32(dcmu, DISPAUD_GAT_ABOX_ACLK, aud_rd32(dcmu, DISPAUD_GAT_ABOX_ACLK) | (3u << 20));
			aud_wr32(dcmu, DISPAUD_GAT_BCLK_UAIF2, aud_rd32(dcmu, DISPAUD_GAT_BCLK_UAIF2) | (3u << 20));
			aud_say("a50s_audio: BCLK DIV_AUDIF %08x->%08x DIV_UAIF2 %08x->%08x GAT_ACLK=%08x GAT_U2=%08x\n",
			    d_aud, aud_rd32(dcmu, DISPAUD_DIV_AUDIF),
			    d_u2, aud_rd32(dcmu, DISPAUD_DIV_UAIF2),
			    aud_rd32(dcmu, DISPAUD_GAT_ABOX_ACLK),
			    aud_rd32(dcmu, DISPAUD_GAT_BCLK_UAIF2));
		}
	}

	/* Match hakios.exynos_abox.c:855-857 order:
	 * 1) Configure UAIF0 (mic) + WDMA1 (built-in RT5665 mic -> /dev/hakios-mic)
	 * 2) Configure RDMA0 BURST_LEN=8 + BUF_UPDATE with ENABLE=0 first
	 * 3) Start UAIF2 (spk) & UAIF0 (mic), THEN set RDMA0/WDMA1 ENABLE=1
	 */
	aud_wr32(abox, ABOX_QCHANNEL_DISABLE,
	    aud_rd32(abox, ABOX_QCHANNEL_DISABLE) | (1u << 0) | (1u << 2) | (1u << 4));
	aud_wr32(abox, ABOX_ROUTE_CTRL1, (aud_rd32(abox, ABOX_ROUTE_CTRL1) & ~0xFu) | 8u); /* NSRC0 = UAIF0 */
	aud_wr32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_BUF_STR, (uint32_t)ABOX_MIC_RMEM_PA);
	aud_wr32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_BUF_END, (uint32_t)(ABOX_MIC_RMEM_PA + ABOX_RING_BYTES));
	aud_wr32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_BUF_OFFSET, ABOX_PERIOD_BYTES);
	aud_wr32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_STR_POINT, (uint32_t)ABOX_MIC_RMEM_PA);
	aud_wr32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_CTRL0, (8u << 19) | (1u << 29));
	aud_wr32(abox, ABOX_UAIF0_OFF + 4u, 0x0984F000u);
	aud_wr32(abox, ABOX_UAIF0_OFF, 0x01000016u);   /* master, I2S, MIC_ENABLE (bit 1) */

	r0_ctrl0 = aud_rd32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_CTRL0);
	r0_ctrl0 = (r0_ctrl0 & ~1u) | (8u << 19) | (1u << 29); /* BURST_LEN=8 + BUF_UPDATE, ENABLE=0 */
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_CTRL0, r0_ctrl0);
	aud_wr32(abox, ABOX_UAIF2_OFF, 0x01000015u);   /* master, I2S, SPK_ENABLE (bit 0) */
	delay(50);
	aud_wr32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_CTRL0, (r0_ctrl0 & ~(1u << 29)) | 1u);
	aud_wr32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_CTRL0, (8u << 19) | 1u);

	IOSleep(50);
	/* Sample GPB2 DAT (0x14A60044) to prove whether BCLK/LRCLK toggle at physical pins */
	{
		vm_offset_t pin2 = ml_io_map(ABOX_PINCTRL2_PA, 0x1000);
		uint32_t seen_lo = 0xFu, seen_hi = 0u;
		if (pin2 != 0) {
			for (int i = 0; i < 400; i++) {
				uint32_t d = aud_rd32(pin2, GPB2_OFF + 0x04u) & 0xFu;
				seen_lo &= d;
				seen_hi |= d;
			}
			aud_say("a50s_audio: GPB2 pins toggled=%x (lo=%x hi=%x) UAIF2_ST=%08x UAIF0_ST=%08x\n",
			    (seen_lo ^ seen_hi), seen_lo, seen_hi,
			    aud_rd32(abox, ABOX_UAIF2_OFF + ABOX_UAIF_STATUS_OFF),
			    aud_rd32(abox, ABOX_UAIF0_OFF + ABOX_UAIF_STATUS_OFF));
		}
	}
	aud_say("a50s_audio: STREAM ON (50ms): RDMA0=%08x/%08x WDMA1=%08x/%08x SIFS_CNT0=%08x ROUTE0=%08x ROUTE1=%08x\n",
	    aud_rd32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_CTRL0),
	    aud_rd32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_STATUS),
	    aud_rd32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_CTRL0),
	    aud_rd32(abox, ABOX_WDMA1_OFF + ABOX_RDMA_STATUS),
	    aud_rd32(abox, ABOX_SPUS_SIFS_CNT0),
	    aud_rd32(abox, ABOX_ROUTE_CTRL0),
	    aud_rd32(abox, ABOX_ROUTE_CTRL1));

	/* Play 440 Hz demo beep for ~2.0 s at startup, then feed live iOS audio from /dev/hakios-audio */
	IOSleep(2000);
	aud_say("a50s_audio: STREAM (2s): STATUS=%08x sink_frames=%u\n",
	    aud_rd32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_STATUS), a50s_sink_frames);
	for (uint32_t tick = 0;; tick++) {
		uint32_t status = aud_rd32(abox, ABOX_RDMA0_OFF + ABOX_RDMA_STATUS);
		/* Verified from universal9611 abox.h: RBUF_OFFSET is bits [28:16] */
		uint32_t rbuf_off = (status >> 16) & 0x1FFFu;
		uint32_t hw_period = rbuf_off / ABOX_PERIOD_BYTES;
		uint32_t p_off = (wr_period & 7u) * (ABOX_PERIOD_BYTES / 2u);
		uint32_t rd = a50s_soft_rd;
		uint32_t wr = a50s_soft_wr;

		if (hw_period != (wr_period & 7u)) {
			for (uint32_t i = 0; i < ABOX_PERIOD_BYTES / 4u; i++) {
				if (rd != wr) {
					uint32_t sidx = (rd & (SOFT_RING_FRAMES - 1u)) * 2u;
					dma[p_off + i * 2u] = a50s_soft_ring[sidx];
					dma[p_off + i * 2u + 1u] = a50s_soft_ring[sidx + 1u];
					rd++;
				} else {
					dma[p_off + i * 2u] = 0;
					dma[p_off + i * 2u + 1u] = 0;
				}
			}
			a50s_soft_rd = rd;
			wr_period++;
		}
		if ((tick % 1000u) == 0u && tick > 0u) {
			aud_say("a50s_audio: tick=%u STATUS=%08x hw_p=%u wr_p=%u sink=%u\n",
			    tick, status, hw_period, wr_period, a50s_sink_frames);
		}
		IOSleep(5);
	}
}

static void
a50s_audio_thread(__unused void *arg, __unused wait_result_t wr)
{
	uint32_t mode = 0;
	vm_offset_t pmu, cmu, abox, pin2, hsi2c3, peri, pin4, i2c6;
	uint32_t pd_stat, ip_idx;
	uint16_t vid = 0, did = 0, pwrd1 = 0, pwrd2 = 0, pwra1 = 0, pwra2 = 0, mb2 = 0, in34 = 0;

	if (!PE_parse_boot_argn("a50s_audio", &mode, sizeof(mode)) || mode == 0) {
		return;
	}
	IOSleep(500);
	aud_say("a50s_audio: start (mode=%u)\n", mode);

	pmu = ml_io_map(PMU_DISPAUD_PA, 0x1000);
	cmu = ml_io_map(CMU_DISPAUD_PA, CMU_DISPAUD_SIZE);
	abox = ml_io_map(ABOX_SFR_PA, ABOX_SFR_SIZE);
	pin2 = ml_io_map(ABOX_PINCTRL2_PA, 0x1000);
	hsi2c3 = ml_io_map(HSI2C3_PA, 0x1000);
	if (pmu == 0 || cmu == 0 || abox == 0 || pin2 == 0 || hsi2c3 == 0) {
		aud_say("a50s_audio: ml_io_map failed\n");
		return;
	}

	pd_stat = aud_rd32(pmu, PMU_DISPAUD_STATUS);
	aud_say("a50s_audio: pd-dispaud status=%08x\n", pd_stat);
	if ((pd_stat & 0xFu) == 0) {
		aud_say("a50s_audio: pd-dispaud appears off; stopping safely\n");
		return;
	}

	aud_say("a50s_audio: DISPAUD PLL_AUD=%08x MUX0=%08x MUX2=%08x DIV0=%08x DIV2=%08x GAT0=%08x GAT2=%08x ACLK=%08x\n",
	    aud_rd32(cmu, DISPAUD_PLL_CON0_AUD),
	    aud_rd32(cmu, DISPAUD_MUX_UAIF0), aud_rd32(cmu, DISPAUD_MUX_UAIF2),
	    aud_rd32(cmu, DISPAUD_DIV_UAIF0), aud_rd32(cmu, DISPAUD_DIV_UAIF2),
	    aud_rd32(cmu, DISPAUD_GAT_BCLK_UAIF0), aud_rd32(cmu, DISPAUD_GAT_BCLK_UAIF2),
	    aud_rd32(cmu, DISPAUD_GAT_ABOX_ACLK));

	ip_idx = aud_rd32(abox, ABOX_IP_INDEX);
	aud_say("a50s_audio: ABOX IP_INDEX=%08x SYSPWR=%08x QCHDIS=%08x UAIF0=%08x/%08x UAIF2=%08x/%08x RDMA0=%08x WDMA1=%08x\n",
	    ip_idx,
	    aud_rd32(abox, ABOX_SYSPOWER_CTRL),
	    aud_rd32(abox, ABOX_QCHANNEL_DISABLE),
	    aud_rd32(abox, ABOX_UAIF0_OFF), aud_rd32(abox, ABOX_UAIF0_OFF + 4),
	    aud_rd32(abox, ABOX_UAIF2_OFF), aud_rd32(abox, ABOX_UAIF2_OFF + 4),
	    aud_rd32(abox, ABOX_RDMA0_OFF),
	    aud_rd32(abox, ABOX_WDMA1_OFF));

	aud_say("a50s_audio: pinctrl_2 GPB0 CON=%08x PUD=%08x | GPB2 CON=%08x PUD=%08x\n",
	    aud_rd32(pin2, GPB0_OFF + GPIO_CON), aud_rd32(pin2, GPB0_OFF + GPIO_PUD),
	    aud_rd32(pin2, GPB2_OFF + GPIO_CON), aud_rd32(pin2, GPB2_OFF + GPIO_PUD));

	aud_say("a50s_audio: hsi2c_3 CTL=%08x FIFO_CTL=%08x FIFO_STAT=%08x CONF=%08x\n",
	    aud_rd32(hsi2c3, 0x00), aud_rd32(hsi2c3, 0x04),
	    aud_rd32(hsi2c3, 0x10), aud_rd32(hsi2c3, 0x40));

	/* RT5665 @ 0x1b over i2c_6 */
	peri = ml_io_map(CMU_PERI_PA, CMU_PERI_SIZE);
	pin4 = ml_io_map(PINCTRL_4_PA, 0x1000);
	i2c6 = ml_io_map(I2C6_PA, I2C6_SIZE);
	if (peri != 0 && pin4 != 0 && i2c6 != 0) {
		uint32_t con, pud;

		aud_wr32(peri, CMU_GOUT_I2C6_PCLK, aud_rd32(peri, CMU_GOUT_I2C6_PCLK) | (1u << 21));
		aud_wr32(peri, CMU_QCH_I2C6, (aud_rd32(peri, CMU_QCH_I2C6) & ~0x3u) | 0x1u);
		con = aud_rd32(pin4, GPP1_OFF + GPIO_CON);
		con = (con & ~0x00FF0000u) | 0x00220000u;
		aud_wr32(pin4, GPP1_OFF + GPIO_CON, con);
		pud = aud_rd32(pin4, GPP1_OFF + GPIO_PUD);
		pud = (pud & ~0x00000F00u) | 0x00000F00u;
		aud_wr32(pin4, GPP1_OFF + GPIO_PUD, pud);
		aud_wr32(i2c6, IICLC, 0x04u);
		aud_wr32(i2c6, IICCON, IICCON_TX_ACK);
		delay(50);

		if (rt5665_rd16(i2c6, RT5665_VENDOR_ID_1, &vid) &&
		    rt5665_rd16(i2c6, RT5665_DEVICE_ID, &did)) {
			(void)rt5665_rd16(i2c6, RT5665_PWR_DIG_1, &pwrd1);
			(void)rt5665_rd16(i2c6, RT5665_PWR_DIG_2, &pwrd2);
			(void)rt5665_rd16(i2c6, RT5665_PWR_ANLG_1, &pwra1);
			(void)rt5665_rd16(i2c6, RT5665_PWR_ANLG_2, &pwra2);
			(void)rt5665_rd16(i2c6, RT5665_MICBIAS_2, &mb2);
			(void)rt5665_rd16(i2c6, RT5665_IN3_IN4, &in34);
			aud_say("a50s_audio: rt5665 VID=%04x DID=%04x PWR_D=%04x/%04x PWR_A=%04x/%04x MB2=%04x IN34=%04x\n",
			    vid, did, pwrd1, pwrd2, pwra1, pwra2, mb2, in34);
		} else {
			aud_say("a50s_audio: rt5665 read failed\n");
		}
	}

	if (mode < 2) {
		aud_say("a50s_audio: mode=1 probe done (no audio writes)\n");
		return;
	}

	/* mode >= 2: configure pinmux + UAIF clocks if ABOX responds, and register audio devices */
	if (ip_idx == ABOX_IP_INDEX_VAL) {
		uint32_t g0, g2;

		g0 = aud_rd32(pin2, GPB0_OFF + GPIO_CON);
		g0 = (g0 & ~0x000FFFF0u) | 0x00022220u;    /* gpb0-1..4 func 2: UAIF0 */
		aud_wr32(pin2, GPB0_OFF + GPIO_CON, g0);
		aud_wr32(pin2, GPB0_OFF + GPIO_PUD, (aud_rd32(pin2, GPB0_OFF + GPIO_PUD) & ~0x000003FCu) | 0x00000154u);

		g2 = aud_rd32(pin2, GPB2_OFF + GPIO_CON);
		g2 = (g2 & ~0x0000FFFFu) | 0x00002222u;    /* gpb2-0..3 func 2: UAIF2 */
		aud_wr32(pin2, GPB2_OFF + GPIO_CON, g2);
		aud_wr32(pin2, GPB2_OFF + GPIO_PUD, (aud_rd32(pin2, GPB2_OFF + GPIO_PUD) & ~0x000000FFu) | 0x00000055u);

		aud_wr32(cmu, DISPAUD_GAT_ABOX_ACLK, aud_rd32(cmu, DISPAUD_GAT_ABOX_ACLK) | (1u << 21));
		aud_wr32(cmu, DISPAUD_GAT_BCLK_UAIF0, aud_rd32(cmu, DISPAUD_GAT_BCLK_UAIF0) | (1u << 21));
		aud_wr32(cmu, DISPAUD_GAT_BCLK_UAIF2, aud_rd32(cmu, DISPAUD_GAT_BCLK_UAIF2) | (1u << 21));

		/* Configure UAIF2 (speaker I2S master 48 kHz 2x16-bit) & log ABOX route/SYSPWR */
		aud_wr32(abox, ABOX_UAIF2_OFF + 4u, 0x0984F000u);
		aud_wr32(abox, ABOX_UAIF2_OFF, 0x01000014u);
		aud_say("a50s_audio: ABOX UAIF0/UAIF2 pins & clocks enabled (UAIF2=%08x/%08x)\n",
		    aud_rd32(abox, ABOX_UAIF2_OFF), aud_rd32(abox, ABOX_UAIF2_OFF + 4u));
	} else {
		aud_say("a50s_audio: ABOX IP_INDEX=%08x != 'ABOX', skipping UAIF writes\n", ip_idx);
	}

	/* Probe & wake Richtek RT5510 speaker amp @ 0x34 over hsi2c_3 (verified from universal9611 rt5510.c) */
	{
		vm_offset_t cmgp_cmu = ml_io_map(0x11C00000ULL, 0x4000);
		vm_offset_t cmgp_pin = ml_io_map(0x11C20000ULL, 0x1000);
		uint8_t wake = 0x00u, id[2] = { 0, 0 };
		uint32_t e_wake, e_id;
		uint16_t devid;

		if (cmgp_cmu != 0) {
			/* Enable CMGP00 I2C (hsi2c_3 @ 0x11D10000) clocks + RSTNSYNC (cmucal-sfr.c) */
			aud_wr32(cmgp_cmu, 0x2018u, aud_rd32(cmgp_cmu, 0x2018u) | (3u << 20));
			aud_wr32(cmgp_cmu, 0x201Cu, aud_rd32(cmgp_cmu, 0x201Cu) | (3u << 20));
			aud_wr32(cmgp_cmu, 0x2044u, aud_rd32(cmgp_cmu, 0x2044u) | (3u << 20));
			aud_wr32(cmgp_cmu, 0x3014u, (aud_rd32(cmgp_cmu, 0x3014u) & ~0x3u) | 0x3u);
		}
		if (cmgp_pin != 0) {
			/* a50s_live.dts hsi2c3_bus: gpm2-0 (+0x40) & gpm3-0 (+0x60) func 3, pud 0 */
			aud_wr32(cmgp_pin, 0x040u, (aud_rd32(cmgp_pin, 0x040u) & ~0xFu) | 0x3u);
			aud_wr32(cmgp_pin, 0x048u, aud_rd32(cmgp_pin, 0x048u) & ~0x3u);
			aud_wr32(cmgp_pin, 0x060u, (aud_rd32(cmgp_pin, 0x060u) & ~0xFu) | 0x3u);
			aud_wr32(cmgp_pin, 0x068u, aud_rd32(cmgp_pin, 0x068u) & ~0x3u);
			aud_say("a50s_audio: hsi2c_3 pins gpm2-0=%08x gpm3-0=%08x\n",
			    aud_rd32(cmgp_pin, 0x040u), aud_rd32(cmgp_pin, 0x060u));
		}

		/* Match hakios.exynos_hsi2c.c init (keep existing working TIMING_FS1/2/3!) */
		aud_wr32(hsi2c3, HSI2C_USI_CON, 0u);
		aud_wr32(hsi2c3, HSI2C_INT_STAT, aud_rd32(hsi2c3, HSI2C_INT_STAT));
		aud_wr32(hsi2c3, HSI2C_CTL, aud_rd32(hsi2c3, HSI2C_CTL) | HSI2C_CTL_SW_RST);
		delay(20);
		aud_wr32(hsi2c3, HSI2C_CTL, aud_rd32(hsi2c3, HSI2C_CTL) & ~HSI2C_CTL_SW_RST);
		aud_wr32(hsi2c3, HSI2C_CTL, HSI2C_CTL_MASTER);
		aud_wr32(hsi2c3, HSI2C_TRAILING, 0xFFFFFFu);
		aud_wr32(hsi2c3, HSI2C_TIMEOUT, aud_rd32(hsi2c3, HSI2C_TIMEOUT) & ~(1u << 31));
		aud_wr32(hsi2c3, HSI2C_CONF, aud_rd32(hsi2c3, HSI2C_CONF) | HSI2C_CONF_AUTO);

		e_wake = rt5510_wr_bytes(hsi2c3, RT5510_REG_SYSTEM_CTRL, &wake, 1u);
		delay(500);
		e_id = e_wake ? e_wake : rt5510_rd_bytes(hsi2c3, RT5510_REG_DEVID, id, 2u);
		devid = (uint16_t)(((uint16_t)id[0] << 8) | id[1]);

		aud_say("a50s_audio: rt5510@0x34 wake=0x%x id_err=0x%x DEVID=0x%04x INT=%08x FIFO=%08x\n",
		    e_wake, e_id, devid, aud_rd32(hsi2c3, HSI2C_INT_STAT), aud_rd32(hsi2c3, HSI2C_FIFO_STAT));
		if (e_id == 0u && ((devid & 0x0FF0u) == 0x00E0u || (devid & 0x0FF0u) == 0x01E0u)) {
			/* Exact e4_reg_inits[] from universal9611 sound/soc/codecs/rt5510.c (lines 36-63) */
			static const struct { uint8_t reg; uint8_t len; uint8_t data[4]; } rt5510_init[] = {
				{ 0x20u, 1u, { 0x00u } },                         /* WDT_CTRL */
				{ 0x30u, 1u, { 0x00u } },                         /* SPS_CTRL */
				{ 0x50u, 1u, { 0x04u } },                         /* AUDIO_IN2_SEL */
				{ 0xB1u, 1u, { 0x00u } },                         /* RESV11 */
				{ 0xD3u, 1u, { 0x03u } },                         /* RESV31 */
				{ 0xE0u, 1u, { 0x00u } },                         /* RESV40 */
				{ 0x98u, 1u, { 0x04u } },                         /* RESV0 */
				{ 0xB9u, 1u, { 0x82u } },                         /* RESV19 */
				{ 0xB7u, 2u, { 0x72u, 0x73u } },                  /* RESV17 */
				{ 0xB6u, 1u, { 0x03u } },                         /* RESV16 */
				{ 0x6Bu, 1u, { 0x20u } },                         /* DRE_CORASE */
				{ 0x07u, 1u, { 0x70u } },                         /* ADDA_CLOCK */
				{ 0xBBu, 1u, { 0x20u } },                         /* RESV21 */
				{ 0x69u, 1u, { 0x40u } },                         /* DRE_THDMODE */
				{ 0xBDu, 2u, { 0x17u, 0xF8u } },                  /* RESV23 */
				{ 0x70u, 1u, { 0x15u } },                         /* PWM_CTRL */
				{ 0x7Cu, 1u, { 0x00u } },                         /* ADC_USB_MODE */
				{ 0x46u, 1u, { 0x1Du } },                         /* PROTECTION_CFG */
				{ 0x1Au, 4u, { 0x7Fu, 0xDBu, 0x7Fu, 0xFEu } },    /* HPF1_COEF */
				{ 0x1Bu, 4u, { 0x7Fu, 0xDBu, 0x7Fu, 0xFEu } },    /* HPF2_COEF */
				{ 0x51u, 1u, { 0x58u } },                         /* SIG_GAIN */
				{ 0xA2u, 1u, { 0xCEu } },                         /* RESV6 */
				{ 0x33u, 2u, { 0x7Fu, 0xFFu } },                  /* SIGMAX */
				{ 0x4Cu, 2u, { 0x01u, 0x16u } },                  /* DA_GAIN */
				{ 0x68u, 1u, { 0x07u } },                         /* DRE_CTRL */
				{ 0x10u, 1u, { 0x80u } },                         /* SERIAL_CFG1: 16-bit */
				{ 0x15u, 2u, { 0x09u, 0x00u } },                  /* TDM_CFG3: 16-bit word len */
				{ 0x29u, 1u, { 0x80u } },                         /* VOL_CTRL: moderate safe gain */
			};
			uint32_t ok_cnt = 0;
			uint8_t sstat = 0, irq1 = 0;

			for (unsigned i = 0; i < sizeof(rt5510_init) / sizeof(rt5510_init[0]); i++) {
				if (rt5510_wr_bytes(hsi2c3, rt5510_init[i].reg, rt5510_init[i].data, rt5510_init[i].len) == 0u) {
					ok_cnt++;
				}
			}
			(void)rt5510_rd_bytes(hsi2c3, 0x01u, &sstat, 1u);
			(void)rt5510_rd_bytes(hsi2c3, 0x05u, &irq1, 1u);
			aud_say("a50s_audio: rt5510@0x34 e4_reg_inits %u/%u OK (SERIAL_STAT=0x%02x IRQ1=0x%02x)\n",
			    ok_cnt, (unsigned)(sizeof(rt5510_init) / sizeof(rt5510_init[0])), sstat, irq1);
		}
	}

	if (vid == 0x10ECu && did == 0x6451u && i2c6 != 0) {
		/* Enable MICBIAS2 + differential IN3P/IN3N main mic (a50s_live.dts routing) */
		(void)rt5665_wr16(i2c6, RT5665_IN3_IN4, (uint16_t)(in34 | (1u << 15)));
		(void)rt5665_wr16(i2c6, RT5665_PWR_ANLG_2, (uint16_t)(pwra2 | (1u << 11)));
		aud_say("a50s_audio: rt5665 MICBIAS2+IN3_DF enabled\n");
	}

	hakios_audio_set_sink("a50s-abox-uaif2-rt5510 (speaker only, jack ignored)", a50s_audio_sink);
	(void)hakios_audio_input_create("a50s-abox-uaif0-rt5665 (built-in mic, jack ignored)");
	aud_say("a50s_audio: registered /dev/hakios-audio and /dev/hakios-mic (headphone jack permanently ignored)\n");

	if (ip_idx == ABOX_IP_INDEX_VAL) {
		a50s_spk_stream_loop(abox);
	}
}

void
hakios_a50s_audio_init(void)
{
	thread_t th;

	if (kernel_thread_start(a50s_audio_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	}
}

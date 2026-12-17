/*
 * Samsung Exynos 9611 (S5E9611) verified physical block map.
 * Source: live SM-A507FN FDT and /proc/iomem (HARDWARE_MAP.md).
 */
#ifndef _SYS_HAKIOS_EXYNOS9611_SOC_H_
#define _SYS_HAKIOS_EXYNOS9611_SOC_H_

/* SoC & PMU */
#define EXYNOS_SOC_BASE_PA                    0x10000000UL
#define EXYNOS_CHIPID_PA                      0x10000000UL
#define EXYNOS_PRODUCT_ID                     0xE9610000u
#define EXYNOS_GPIO_ALIVE_PA                  0x11850000UL
#define EXYNOS_PMU_PA                         0x11860000UL

/* Interrupts & Watchdogs */
#define EXYNOS_GIC_DIST_PA                    0x12301000UL
#define EXYNOS_GIC_CPU_PA                     0x12302000UL
#define EXYNOS_WDT_CL0_PA                     0x10050000UL
#define EXYNOS_WDT_CL1_PA                     0x10060000UL

/* Display */
#define EXYNOS_DECON_PA                       0x148B0000UL
#define EXYNOS_DSIM0_PA                       0x148E0000UL

/* Storage (UFS 2.1) */
#define EXYNOS_UFS_HCI_PA                     0x13520000UL /* D: a50s_live.dts ufs reg[0], /proc/iomem */
#define EXYNOS_UFS_VS_PA                      0x13521100UL /* D: a50s_live.dts ufs reg[1], /proc/iomem */
#define EXYNOS_UFS_UNIPRO_PA                  0x13510000UL /* D: a50s_live.dts ufs reg[2] 0x8000, /proc/iomem */
#define EXYNOS_UFS_PMA_PA                     0x13524000UL /* D: a50s_live.dts ufs-phy reg, /proc/iomem */
#define EXYNOS_UFS_PMU_PHY_PA                 0x11860724UL /* guess: PMU 0x11860000 + 0x724 (Exynos 9810 offset; pre-check checks 0x720 and 0x724) */
#define EXYNOS_UFS_SYSREG_COH_PA              0x13411010UL /* D: a50s_live.dts sysreg_fsys 0x13410000 + ufs-dma-coherency 0x1010 */
#define EXYNOS_UFS_EXY_SYSREG_COH_BITS        0x300u       /* D: a50s_live.dts ufs-dma-coherency mask/val 0x300 */

/* USB */
#define EXYNOS_USB_DWC3_PA                    0x13200000UL
#define EXYNOS_USB_PHY_PA                     0x131D0000UL

/* GPU */
#define EXYNOS_MALI_PA                        0x11500000UL

#endif /* _SYS_HAKIOS_EXYNOS9611_SOC_H_ */

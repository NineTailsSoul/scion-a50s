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
#define EXYNOS_KEYS_BANK_GPA0                 0x000
#define EXYNOS_KEYS_BANK_GPA1                 0x040        /* D: a50s.c GPA1 (+0x40): key-volup(5), key-voldown(6), key-power(7) */
#define EXYNOS_KEYS_BANK_GPA2                 0x080
#define EXYNOS_PMU_PA                         0x11860000UL
#define EXYNOS_POWEROFF_PMU_PS_HOLD_CONTROL   0x330C       /* S: universal9611 exynos-reboot.c PS_HOLD_CONTROL */

/* Interrupts & Watchdogs */
#define EXYNOS_GIC_DIST_PA                    0x12301000UL
#define EXYNOS_GIC_CPU_PA                     0x12302000UL
#define EXYNOS_WDT_CL0_PA                     0x10050000UL
#define EXYNOS_WDT_CL1_PA                     0x10060000UL

/* Display */
#define EXYNOS_DECON_PA                       0x148B0000UL /* D: a50s_live.dts decon_f@0x148B0000 */
#define EXYNOS_DPP_PA                         0x14880000UL /* D: a50s_live.dts dpp_0 reg[2] */
#define EXYNOS_DPU_DMA_PA                     0x14890000UL /* D: a50s_live.dts dpp_2 reg[1] 0x14891000 */
#define EXYNOS_DSIM0_PA                       0x148E0000UL /* D: a50s_live.dts dsim_0@0x148E0000 */
#define EXYNOS_DPU_FB_PA                      0xCA000000ULL /* D: HARDWARE_MAP.md bootloaderfb */
#define EXYNOS_DPU_FB_WIDTH                   1080u
#define EXYNOS_DPU_FB_HEIGHT                  2340u
#define EXYNOS_DPU_SCAN_PA                    0xC1000000ULL /* Clean Bank 1 RAM (seclog_mem ends 0xC0080000) */
#define EXYNOS_DPU_SCAN_END                   0xC4000000ULL /* 48 MB for fb_flip buffers */
#define EXYNOS_DPU_POOL_BASE                  0xC4000000ULL /* 4x 12 MB slots -> 0xC7000000 (< 0xCA000000) */

/* Storage (UFS 2.1) */
#define EXYNOS_UFS_HCI_PA                     0x13520000UL /* D: a50s_live.dts ufs reg[0], /proc/iomem */
#define EXYNOS_UFS_VS_PA                      0x13521100UL /* D: a50s_live.dts ufs reg[1], /proc/iomem */
#define EXYNOS_UFS_UNIPRO_PA                  0x13510000UL /* D: a50s_live.dts ufs reg[2] 0x8000, /proc/iomem */
#define EXYNOS_UFS_PMA_PA                     0x13524000UL /* D: a50s_live.dts ufs-phy reg, /proc/iomem */
#define EXYNOS_UFS_PMU_PHY_PA                 0x11860724UL /* D: stock_boot.img exynos_ufs_probe ufs-phy-iso default offset 0x724 */
#define EXYNOS_UFS_SYSREG_COH_PA              0x13411010UL /* D: a50s_live.dts sysreg_fsys 0x13410000 + ufs-dma-coherency 0x1010 */
#define EXYNOS_UFS_EXY_SYSREG_COH_BITS        0x300u       /* D: a50s_live.dts ufs-dma-coherency mask/val 0x300 */

/* USB */
#define EXYNOS_USB_DWC3_PA                    0x13200000UL /* D: a50s_live.dts usb@13200000 */
#define EXYNOS_USB_CON_PA                     0x131D0000UL /* D: a50s_live.dts phy@131D0000 */
#define EXYNOS_USB_PHY_PA                     0x131D0000UL
#define EXYNOS_USB_PMU_USB_PHY                0x704u       /* D: a50s_live.dts phy pmu_offset 0x704 (mask 0x3) */
#define EXYNOS_USB_PMU_USB_DP_PHY             0x704u
#define EXYNOS_CMU_TOP_PA                     0x12100000UL /* S: universal9611 cmucal-sfr.c TOP */
#define EXYNOS_CMU_FSYS0_PA                   0x13030000UL /* S: universal9611 cmucal-sfr.c USB */
#define EXYNOS_USB_TOP_MUX_USB30DRD           0x108Cu      /* S: cmucal-sfr.c CLK_CON_MUX_MUX_CLKCMU_USB_USB30DRD */
#define EXYNOS_USB_TOP_DIV_USB30DRD           0x1894u      /* S: cmucal-sfr.c CLK_CON_DIV_CLKCMU_USB_USB30DRD */
#define EXYNOS_USB_TOP_GATE_USB30DRD          0x2098u      /* S: cmucal-sfr.c CLK_CON_GAT_GATE_CLKCMU_USB_USB30DRD */
#define EXYNOS_USB_FSYS0_USER_MUX             0x0140u      /* S: cmucal-sfr.c PLL_CON0_MUX_CLKCMU_USB_USB30DRD_USER */
#define EXYNOS_USB_FSYS0_REFCLK_GATE          0x2044u      /* S: cmucal-sfr.c USB30DRD_IPCLKPORT_USB30DRD_REF_CLK */
#define EXYNOS_USB_FSYS0_QCH_CTRL             0x3028u      /* S: cmucal-sfr.c QCH_CON_USB30DRD_QCH_USB30 */
#define EXYNOS_USB_FSYS0_QCH_LINK             0x302Cu      /* S: cmucal-sfr.c QCH_CON_USB30DRD_QCH_USBPHY_20CTRL */
#define EXYNOS_USB_FSYS0_QCH_DPPHY            0x3030u      /* S: cmucal-sfr.c QCH_CON_USB30DRD_QCH_USBPHY_30CTRL_0 */
#define EXYNOS_USB_FSYS0_QCH_PCS              0x3034u      /* S: cmucal-sfr.c QCH_CON_USB30DRD_QCH_USBPHY_30CTRL_1 */
#define EXYNOS_USB_ANDROID_TOP_MUX            1u           /* S: cmucal-vclklut.c spl_clk_usb_usb30drd */
#define EXYNOS_USB_ANDROID_TOP_DIV            7u           /* S: cmucal-vclklut.c spl_clk_usb_usb30drd */

/* ACPM (Always-On Power Processor) */
#define EXYNOS_APM_MBOX_PA                    0x11900000UL /* D: a50s_live.dts acpm_ipc reg[0] */
#define EXYNOS_APM_SRAM_PA                    0x02039000UL /* D: a50s_live.dts acpm_ipc reg[1] */
#define EXYNOS_ACPM_SRAM_SIZE                 0x15000      /* D: a50s_live.dts acpm_ipc reg[1] size */
#define EXYNOS_ACPM_SRAM_FIRST                0x3000       /* D: a50s_live.dts acpm_ipc dump-base 0x203c000 */
#define EXYNOS_ACPM_INITDATA                  0x6F00       /* D: a50s_live.dts acpm_ipc initdata-base */
#define EXYNOS_ACPM_FVMAP_OFFSET              0x6000       /* D: a50s_live.dts acpm fvmap_offset */
#define EXYNOS_CMU_MIF_PA                     0UL          /* Guarded off until MIF scaling is added */

/* GPU (Mali-G72 MP3) */
#define EXYNOS_CMU_G3D_PA                     0x11430000UL /* S: universal9611 cmucal-sfr.c SFR_BLOCK(G3D) */
#define EXYNOS_MALI_PA                        0x11500000UL /* D: a50s_live.dts mali@11500000 */
#define EXYNOS_MALI_DTZPC_G3D                 0x11410204u  /* D: a50s_live.dts pd-g3d@11864060 need_smc */
#define EXYNOS_MALI_PMU_CONFIG                0x4060       /* S: pmucal_local_exynos9610.h G3D_CONFIGURATION */
#define EXYNOS_MALI_PMU_STATUS                0x4064       /* D: a50s_live.dts gpu_pmu_status_reg_offset */
#define EXYNOS_MALI_PMU_G3D_OFF_9611          1            /* S: pmucal_{local,system}_exynos9610.h g3d_off */
#define EXYNOS_MALI_CMU_PLL_CON0              0x120        /* S: cmucal-sfr.c PLL_CON0_PLL_G3D */
#define EXYNOS_MALI_CMU_PLL_CON2              0x128        /* S: pmucal_local_exynos9610.h PLL_CON2_PLL_G3D */
#define EXYNOS_MALI_CMU_MUX_BUSD              0x1004       /* S: cmucal-sfr.c CLK_CON_MUX_MUX_CLK_G3D_BUSD */
#define EXYNOS_MALI_PMIC_B_CTRL               0x20         /* S: s2mpu09-regulator.h S2MPU09_PMIC_REG_B5CTRL */
#define EXYNOS_MALI_PMIC_B_OUT                0x21         /* S: s2mpu09-regulator.h S2MPU09_PMIC_REG_B5OUT */

#endif /* _SYS_HAKIOS_EXYNOS9611_SOC_H_ */

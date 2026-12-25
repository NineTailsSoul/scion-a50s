#!/usr/bin/env python3
"""Patch scion-kernel Exynos DPU driver for Exynos 9611 (SM-A507FN).

Parameterizes DECON/DPP/IDMA channel map, register block offsets, boot
framebuffer geometry, and 32-bit scanout memory via <sys/hakios.exynos_soc.h>
while preserving Exynos 9810 defaults.
"""

import pathlib
import sys


def replace_exact(path: pathlib.Path, old: str, new: str, expected: int = 1) -> None:
    text = path.read_text(encoding="utf-8")
    count = text.count(old)
    if count != expected:
        raise AssertionError(
            f"{path}: expected {expected} occurrence(s) of snippet, found {count}:\n{old[:160]!r}"
        )
    path.write_text(text.replace(old, new), encoding="utf-8")


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <scion-kernel-dir>", file=sys.stderr)
        return 2

    dpu_c = pathlib.Path(sys.argv[1]) / "drivers" / "display" / "dpu" / "hakios.exynos_dpu.c"

    # 1. Channel map and DPP/IDMA block offsets for Exynos 9611 (cal_9610 + a50s_live.dts)
    replace_exact(
        dpu_c,
        (
            "#define IDMA_VGF0               4               /* the blocks' order: G0 G1 VG0 VG1 VGF0 VGF1 */\n"
            "#define CHANNEL_VGF0            1\n"
            "\n"
            "static const int type_of_channel[8] = { 2, 4, 5, 1, 3, 0, -1, -1 };\n"
            "static const char *const type_name[6] = { \"G0\", \"G1\", \"VG0\", \"VG1\", \"VGF0\", \"VGF1\" };\n"
            "\n"
            "static vm_offset_t decon, dpp, dma;\n"
            "static int probed;                      /* 0 until probed; 1 if the DECON is as expected; -1 if not (nothing written) */\n"
            "static unsigned win, boot_type;         /* the boot loader's window and its channel's block */\n"
            "static uint32_t boot_base, boot_data_path_1;\n"
            "static int mode;                        /* 0 the boot loader's, 1 flip on its channel, 2 VGF0's scaler */\n"
            "static unsigned channel_type;           /* the block whose base address the flips write */\n"
            "static uint64_t buffers[4];\n"
            "static unsigned nbuffers;\n"
            "\n"
            "static inline uint32_t rd(vm_offset_t base, uint32_t offset) { return *(volatile uint32_t *)(base + offset); }\n"
            "static inline void wr(vm_offset_t base, uint32_t offset, uint32_t value) { *(volatile uint32_t *)(base + offset) = value; }\n"
            "static inline vm_offset_t idma(unsigned type) { return dma + 0x1000 * (type + 1); }\n"
            "static inline vm_offset_t dppc(unsigned type) { return dpp + 0x1000 * (type + 1); }\n"
        ),
        (
            "#define IDMA_VGF0               4               /* the blocks' order: G0 G1 VG0 VG1 VGF0 VGF1 */\n"
            "#define CHANNEL_VGF0            1\n"
            "\n"
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "/* cal_9610 DPU_CH2DMA: ch0->IDMA_GF(2), ch1->IDMA_VG0(3), ch2->IDMA_G0(0), ch3->IDMA_G1(1) */\n"
            "static const int type_of_channel[8] = { 2, 3, 0, 1, -1, -1, -1, -1 };\n"
            "static const char *const type_name[6] = { \"G0\", \"G1\", \"GF\", \"VG0\", \"VGF0\", \"VGF1\" };\n"
            "#else\n"
            "static const int type_of_channel[8] = { 2, 4, 5, 1, 3, 0, -1, -1 };\n"
            "static const char *const type_name[6] = { \"G0\", \"G1\", \"VG0\", \"VG1\", \"VGF0\", \"VGF1\" };\n"
            "#endif\n"
            "\n"
            "static vm_offset_t decon, dpp, dma;\n"
            "static int probed;                      /* 0 until probed; 1 if the DECON is as expected; -1 if not (nothing written) */\n"
            "static unsigned win, boot_type;         /* the boot loader's window and its channel's block */\n"
            "static uint32_t boot_base, boot_data_path_1;\n"
            "static int mode;                        /* 0 the boot loader's, 1 flip on its channel, 2 VGF0's scaler */\n"
            "static unsigned channel_type;           /* the block whose base address the flips write */\n"
            "static uint64_t buffers[4];\n"
            "static unsigned nbuffers;\n"
            "\n"
            "static inline uint32_t rd(vm_offset_t base, uint32_t offset) { return *(volatile uint32_t *)(base + offset); }\n"
            "static inline void wr(vm_offset_t base, uint32_t offset, uint32_t value) { *(volatile uint32_t *)(base + offset) = value; }\n"
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "/* a50s_live.dts: dpp_2(G0) 14881000/14891000, dpp_3(G1) 14882000/14892000, dpp_0(GF) 14884000/14895000, dpp_1(VG0) 14883000/14896000 */\n"
            "static inline vm_offset_t idma(unsigned type) {\n"
            "\tstatic const uint32_t off[4] = { 0x1000, 0x2000, 0x5000, 0x6000 };\n"
            "\treturn dma + (type < 4 ? off[type] : 0x1000 * (type + 1));\n"
            "}\n"
            "static inline vm_offset_t dppc(unsigned type) {\n"
            "\tstatic const uint32_t off[4] = { 0x1000, 0x2000, 0x4000, 0x3000 };\n"
            "\treturn dpp + (type < 4 ? off[type] : 0x1000 * (type + 1));\n"
            "}\n"
            "#else\n"
            "static inline vm_offset_t idma(unsigned type) { return dma + 0x1000 * (type + 1); }\n"
            "static inline vm_offset_t dppc(unsigned type) { return dpp + 0x1000 * (type + 1); }\n"
            "#endif\n"
        ),
    )

    # 2. Boot framebuffer geometry check
    replace_exact(
        dpu_c,
        (
            "\tif (fb_phys != 0xCC000000ULL || width != 1440 || height != 2960 || rowbytes != 1440 * 4) {\n"
            "\t\tsay(\"exynos_dpu: the boot framebuffer is at %#llx, %ux%u, %u bytes a row: not the S9's (0xcc000000, \"\n"
            "\t\t    \"1440x2960): the DECON is left alone\\n\", fb_phys, width, height, rowbytes);\n"
            "\t\treturn -1;\n"
            "\t}\n"
        ),
        (
            "#ifdef EXYNOS_DPU_FB_PA\n"
            "\tif (fb_phys != EXYNOS_DPU_FB_PA || width != EXYNOS_DPU_FB_WIDTH || height != EXYNOS_DPU_FB_HEIGHT ||\n"
            "\t    rowbytes != EXYNOS_DPU_FB_WIDTH * 4) {\n"
            "#else\n"
            "\tif (fb_phys != 0xCC000000ULL || width != 1440 || height != 2960 || rowbytes != 1440 * 4) {\n"
            "#endif\n"
            "\t\tsay(\"exynos_dpu: the boot framebuffer is at %#llx, %ux%u, %u bytes a row: unexpected: the DECON is left alone\\n\",\n"
            "\t\t    fb_phys, width, height, rowbytes);\n"
            "\t\treturn -1;\n"
            "\t}\n"
        ),
    )

    # 2b. On Exynos 9611 (dpu20), shadowed IDMA_BASE_Y / IDMA_SRC_SIZE may read back 0
    #     even while actively scanning out bootloaderfb; gated behind fb_flip_zero=1.
    replace_exact(
        dpu_c,
        (
            "\tbase = rd(idma(boot_type), IDMA_BASE_Y);\n"
            "\timg = rd(idma(boot_type), IDMA_IMG_SIZE);\n"
            "\tif (base != (uint32_t)fb_phys || img != (height << 16 | width)) {\n"
            "\t\tsay(\"exynos_dpu: the channel reads %08x, %ux%u, not the boot framebuffer: the DECON is left alone\\n\", base,\n"
            "\t\t    img & 0x1fff, img >> 16 & 0x1fff);\n"
            "\t\treturn -1;\n"
            "\t}\n"
        ),
        (
            "\tbase = rd(idma(boot_type), IDMA_BASE_Y);\n"
            "\timg = rd(idma(boot_type), IDMA_IMG_SIZE);\n"
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\t{\n"
            "\t\tuint32_t fb_flip_zero = 0;\n"
            "\t\tPE_parse_boot_argn(\"fb_flip_zero\", &fb_flip_zero, sizeof(fb_flip_zero));\n"
            "\t\tif (((base != (uint32_t)fb_phys && !(fb_flip_zero != 0 && base == 0))) || img != (height << 16 | width)) {\n"
            "\t\t\tsay(\"exynos_dpu: the channel reads %08x, %ux%u, not the boot framebuffer: the DECON is left alone\\n\", base,\n"
            "\t\t\t    img & 0x1fff, img >> 16 & 0x1fff);\n"
            "\t\t\treturn -1;\n"
            "\t\t}\n"
            "\t\tif (base == 0) {\n"
            "\t\t\tbase = (uint32_t)fb_phys;\n"
            "\t\t}\n"
            "\t}\n"
            "#else\n"
            "\tif (base != (uint32_t)fb_phys || img != (height << 16 | width)) {\n"
            "\t\tsay(\"exynos_dpu: the channel reads %08x, %ux%u, not the boot framebuffer: the DECON is left alone\\n\", base,\n"
            "\t\t    img & 0x1fff, img >> 16 & 0x1fff);\n"
            "\t\treturn -1;\n"
            "\t}\n"
            "#endif\n"
        ),
    )

    replace_exact(
        dpu_c,
        (
            "\tif (want == 1) {\n"
            "\t\tif (width != (rd(idma(boot_type), IDMA_IMG_SIZE) & 0x1fff) || rowbytes != (rd(idma(boot_type), IDMA_SRC_SIZE) &\n"
            "\t\t    0xffff) * 4) {\n"
        ),
        (
            "\tif (want == 1) {\n"
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\t\tuint32_t fb_flip_zero = 0;\n"
            "\t\tuint32_t src_w = rd(idma(boot_type), IDMA_SRC_SIZE) & 0xffff;\n"
            "\t\tPE_parse_boot_argn(\"fb_flip_zero\", &fb_flip_zero, sizeof(fb_flip_zero));\n"
            "\t\tif (width != (rd(idma(boot_type), IDMA_IMG_SIZE) & 0x1fff) ||\n"
            "\t\t    (src_w != 0 ? rowbytes != src_w * 4 : (fb_flip_zero == 0 || rowbytes != width * 4))) {\n"
            "#else\n"
            "\t\tif (width != (rd(idma(boot_type), IDMA_IMG_SIZE) & 0x1fff) || rowbytes != (rd(idma(boot_type), IDMA_SRC_SIZE) &\n"
            "\t\t    0xffff) * 4) {\n"
            "#endif\n"
        ),
    )

    replace_exact(
        dpu_c,
        (
            "\t\tmode = 1;\n"
            "\t\tchannel_type = boot_type;\n"
        ),
        (
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\t\tif ((rd(idma(boot_type), IDMA_SRC_SIZE) & 0xffff) == 0) {\n"
            "\t\t\twr(idma(boot_type), IDMA_SRC_SIZE, (height << 16) | width);\n"
            "\t\t}\n"
            "#endif\n"
            "\t\tmode = 1;\n"
            "\t\tchannel_type = boot_type;\n"
        ),
    )

    # 3. 32-bit scanout memory and pool slots
    replace_exact(
        dpu_c,
        (
            "\tsay(\"exynos_dpu: memory: scan-out buffers %#llx-%#llx, fb_zc's pool four slots of 12 MB at %#llx %#llx %#llx %#llx \"\n"
            "\t    \"(all below %#llx)\\n\", EXYNOS9810_MEM_DPU_SCAN_PA, EXYNOS9810_MEM_DPU_SCAN_END - 1, EXYNOS9810_MEM_DPU_POOL2_PA,\n"
            "\t    EXYNOS9810_MEM_DPU_POOL0_PA, EXYNOS9810_MEM_DPU_POOL1_PA, EXYNOS9810_MEM_DPU_POOL1_PA + (12ULL << 20),\n"
            "\t    EXYNOS9810_MEM_DISPLAY_LIMIT);\n"
        ),
        (
            "#ifdef EXYNOS_DPU_SCAN_PA\n"
            "\tsay(\"exynos_dpu: memory: scan-out buffers %#llx-%#llx\\n\", EXYNOS_DPU_SCAN_PA, EXYNOS_DPU_SCAN_END - 1);\n"
            "#else\n"
            "\tsay(\"exynos_dpu: memory: scan-out buffers %#llx-%#llx\\n\", EXYNOS9810_MEM_DPU_SCAN_PA, EXYNOS9810_MEM_DPU_SCAN_END - 1);\n"
            "#endif\n"
        ),
    )

    replace_exact(
        dpu_c,
        (
            "#define SCAN_MEMORY_PA          EXYNOS9810_MEM_DPU_SCAN_PA      /* 0xD4000000 (sys/hakios.exynos9810_mem.h) */\n"
            "#define SCAN_MEMORY_END         EXYNOS9810_MEM_DPU_SCAN_END     /* 0xD7000000 */\n"
        ),
        (
            "#ifdef EXYNOS_DPU_SCAN_PA\n"
            "#define SCAN_MEMORY_PA          EXYNOS_DPU_SCAN_PA\n"
            "#define SCAN_MEMORY_END         EXYNOS_DPU_SCAN_END\n"
            "#else\n"
            "#define SCAN_MEMORY_PA          EXYNOS9810_MEM_DPU_SCAN_PA      /* 0xD4000000 (sys/hakios.exynos9810_mem.h) */\n"
            "#define SCAN_MEMORY_END         EXYNOS9810_MEM_DPU_SCAN_END     /* 0xD7000000 */\n"
            "#endif\n"
        ),
    )

    replace_exact(
        dpu_c,
        (
            "#define SCAN_SLOT               (12ULL << 20)\n"
            "static const uint64_t scan_slots[] = {\n"
            "\tEXYNOS9810_MEM_DPU_POOL2_PA,                    /* 0xDEC00000, the one slot below 0xE0000000 there */\n"
            "\tEXYNOS9810_MEM_DPU_POOL0_PA,                    /* 0xD7000000, between the scan-out buffers and the camera's */\n"
            "\tEXYNOS9810_MEM_DPU_POOL1_PA,                    /* 0xDA400000 and 0xDB000000, between UFS's and Wi-Fi's */\n"
            "\tEXYNOS9810_MEM_DPU_POOL1_PA + SCAN_SLOT,\n"
            "};\n"
            "#define SCAN_SLOTS              ((unsigned)(sizeof(scan_slots) / sizeof(scan_slots[0])))\n"
            "_Static_assert(EXYNOS9810_MEM_DPU_POOL2_PA + SCAN_SLOT <= EXYNOS9810_MEM_DPU_POOL2_END &&\n"
            "    EXYNOS9810_MEM_DPU_POOL0_PA + SCAN_SLOT <= EXYNOS9810_MEM_DPU_POOL0_END &&\n"
            "    EXYNOS9810_MEM_DPU_POOL1_PA + 2 * SCAN_SLOT <= EXYNOS9810_MEM_DPU_POOL1_END,\n"
            "    \"exynos_dpu: every slot inside its piece of the pool (and so below 0xE0000000)\");\n"
            "_Static_assert(SCAN_SLOTS == 4, \"exynos_dpu: the probe's line names four slots\");\n"
        ),
        (
            "#define SCAN_SLOT               (12ULL << 20)\n"
            "static const uint64_t scan_slots[] = {\n"
            "#ifdef EXYNOS_DPU_POOL_BASE\n"
            "\tEXYNOS_DPU_POOL_BASE,\n"
            "\tEXYNOS_DPU_POOL_BASE + SCAN_SLOT,\n"
            "\tEXYNOS_DPU_POOL_BASE + 2 * SCAN_SLOT,\n"
            "\tEXYNOS_DPU_POOL_BASE + 3 * SCAN_SLOT,\n"
            "#else\n"
            "\tEXYNOS9810_MEM_DPU_POOL2_PA,                    /* 0xDEC00000, the one slot below 0xE0000000 there */\n"
            "\tEXYNOS9810_MEM_DPU_POOL0_PA,                    /* 0xD7000000, between the scan-out buffers and the camera's */\n"
            "\tEXYNOS9810_MEM_DPU_POOL1_PA,                    /* 0xDA400000 and 0xDB000000, between UFS's and Wi-Fi's */\n"
            "\tEXYNOS9810_MEM_DPU_POOL1_PA + SCAN_SLOT,\n"
            "#endif\n"
            "};\n"
            "#define SCAN_SLOTS              ((unsigned)(sizeof(scan_slots) / sizeof(scan_slots[0])))\n"
            "#ifndef EXYNOS_DPU_POOL_BASE\n"
            "_Static_assert(EXYNOS9810_MEM_DPU_POOL2_PA + SCAN_SLOT <= EXYNOS9810_MEM_DPU_POOL2_END &&\n"
            "    EXYNOS9810_MEM_DPU_POOL0_PA + SCAN_SLOT <= EXYNOS9810_MEM_DPU_POOL0_END &&\n"
            "    EXYNOS9810_MEM_DPU_POOL1_PA + 2 * SCAN_SLOT <= EXYNOS9810_MEM_DPU_POOL1_END,\n"
            "    \"exynos_dpu: every slot inside its piece of the pool (and so below 0xE0000000)\");\n"
            "#endif\n"
        ),
    )

    print(f"Patched {dpu_c}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

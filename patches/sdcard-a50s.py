#!/usr/bin/env python3
"""Patch scion-kernel drivers/storage/sd/hakios.exynos_sd.c for Galaxy A50s (Exynos 9611).

Verified directly from a50s_live.dts + universal9611 cmucal-sfr.c:
  - dwmmc2 base:        0x13550000
  - CMU TOP gate:       0x12102000 + 0x048 (CLK_CON_GAT_GATE_CLKCMU_FSYS_MMC_CARD)
  - CMU FSYS gates:     0x13402000 + 0x020 (I_ACLK), + 0x024 (SDCLKIN)
  - Card-detect GPIO:   pinctrl_0 (0x11850000) GPA2 (+0x060) DAT (+0x064) pin 4 (active low)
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

    sd_c = pathlib.Path(sys.argv[1]) / "drivers" / "storage" / "sd" / "hakios.exynos_sd.c"

    replace_exact(
        sd_c,
        "#include <pexpert/pexpert.h>\n",
        "#include <pexpert/pexpert.h>\n#include <sys/hakios.exynos_soc.h>\n#include <sys/hakios.xnu.h>\n#include <sys/hakios.log.h>\n",
    )

    replace_exact(
        sd_c,
        (
            "#define SD_PHYS         0x11500000      /* dwmmc2 (DT reg 0x11500000 + 0x2000) */\n"
            "#define CMU_TOP_PAGE    0x1a242000      /* GATE_CLKCMU_FSYS1_MMC_CARD at +0x070 */\n"
            "#define CMU_FSYS1_PAGE  0x11402000      /* MMC_CARD ACLK +0x030, SDCLKIN +0x034 */\n"
            "#define ALIVE_GPIO_PA   0x14050000      /* GPA1 at +0x040: CON +0, DAT +4 */\n"
            "#define GPA1_DAT        0x044\n"
            "#define CD_PIN          5               /* gpa1-5, the card-detect, low with a card in */\n"
        ),
        (
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "#define SD_PHYS         0x13550000      /* a50s dwmmc2 (a50s_live.dts) */\n"
            "#define CMU_TOP_PAGE    0x12102000      /* GATE_CLKCMU_FSYS_MMC_CARD at +0x048 */\n"
            "#define CMU_FSYS1_PAGE  0x13402000      /* MMC_CARD I_ACLK +0x020, SDCLKIN +0x024 */\n"
            "#define ALIVE_GPIO_PA   0x11850000      /* pinctrl_0: GPA2 at +0x060, DAT +0x064 */\n"
            "#define GPA1_DAT        0x064\n"
            "#define CD_PIN          4               /* gpa2-4, active low */\n"
            "#define SD_GATE_TOP_OFF 0x048\n"
            "#define SD_GATE_ACLK_OFF 0x020\n"
            "#define SD_GATE_SDCLK_OFF 0x024\n"
            "#else\n"
            "#define SD_PHYS         0x11500000      /* dwmmc2 (DT reg 0x11500000 + 0x2000) */\n"
            "#define CMU_TOP_PAGE    0x1a242000      /* GATE_CLKCMU_FSYS1_MMC_CARD at +0x070 */\n"
            "#define CMU_FSYS1_PAGE  0x11402000      /* MMC_CARD ACLK +0x030, SDCLKIN +0x034 */\n"
            "#define ALIVE_GPIO_PA   0x14050000      /* GPA1 at +0x040: CON +0, DAT +4 */\n"
            "#define GPA1_DAT        0x044\n"
            "#define CD_PIN          5               /* gpa1-5, the card-detect, low with a card in */\n"
            "#define SD_GATE_TOP_OFF 0x070\n"
            "#define SD_GATE_ACLK_OFF 0x030\n"
            "#define SD_GATE_SDCLK_OFF 0x034\n"
            "#endif\n"
        ),
    )

    replace_exact(
        sd_c,
        (
            "\tg_top = sd_gate(top, 0x070, sd_mode >= 2);\n"
            "\tg_aclk = sd_gate(fsys1, 0x030, sd_mode >= 2);\n"
            "\tg_sdclk = sd_gate(fsys1, 0x034, sd_mode >= 2);\n"
        ),
        (
            "\tg_top = sd_gate(top, SD_GATE_TOP_OFF, sd_mode >= 2);\n"
            "\tg_aclk = sd_gate(fsys1, SD_GATE_ACLK_OFF, sd_mode >= 2);\n"
            "\tg_sdclk = sd_gate(fsys1, SD_GATE_SDCLK_OFF, sd_mode >= 2);\n"
        ),
    )

    replace_exact(
        sd_c,
        (
            "\tprintf(\"sdcard: sdcard=%u: card detect GPA1 DAT %#x (%s); gates top %#x, FSYS1 ACLK %#x SDCLKIN %#x%s\\n\", sd_mode, cd,\n"
            "\t    card ? \"a card\" : \"no card\", g_top, g_aclk, g_sdclk, sd_mode >= 2 ? \" (forced on where they were not)\" : \"\");\n"
        ),
        (
            "\t{\n"
            "\t\tchar sd_log[200];\n"
            "\t\tsnprintf(sd_log, sizeof(sd_log),\n"
            "\t\t    \"sdcard: sdcard=%u: card detect GPA2 DAT %#x (%s); gates top %#x, FSYS1 ACLK %#x SDCLKIN %#x%s\\n\",\n"
            "\t\t    sd_mode, cd, card ? \"a card\" : \"no card\", g_top, g_aclk, g_sdclk,\n"
            "\t\t    sd_mode >= 2 ? \" (forced on where they were not)\" : \"\");\n"
            "\t\tprintf(\"%s\", sd_log);\n"
            "\t\tloader_log_line(sd_log);\n"
            "\t}\n"
        ),
    )

    print(f"Patched {sd_c} for A50s dwmmc2 microSD (0x13550000, gpa2-4)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

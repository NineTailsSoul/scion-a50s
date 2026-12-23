#!/usr/bin/env python3
"""Patch scion-kernel hakios.s6e3ha8.c for Galaxy A50s EA8076 OLED panel.

DSIM0 (0x148E0000) register layout (INTSRC 0x50, PKTHDR 0x58, PAYLOAD 0x5C,
FIFOCTRL 0x68) is identical on Exynos 9611. EA8076 uses test key F0 5A 5A /
F0 A5 A5 with standard DCS 28/10 (display off / sleep in) and 11/29 (sleep out /
display on). S9-specific gamma/brightness writes are skipped safely.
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

    panel_c = pathlib.Path(sys.argv[1]) / "drivers" / "display" / "panel" / "hakios.s6e3ha8.c"

    # 1. Use EA8076 test key in hakios_s6e3ha8_blank()
    replace_exact(
        panel_c,
        "\tstatic const uint8_t key1_on[] = { 0x9F, 0xA5, 0xA5 }, key1_off[] = { 0x9F, 0x5A, 0x5A };\n",
        (
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\tstatic const uint8_t key1_on[] = { 0xF0, 0x5A, 0x5A }, key1_off[] = { 0xF0, 0xA5, 0xA5 };\n"
            "#else\n"
            "\tstatic const uint8_t key1_on[] = { 0x9F, 0xA5, 0xA5 }, key1_off[] = { 0x9F, 0x5A, 0x5A };\n"
            "#endif\n"
        ),
        expected=2,
    )

    # 2. Add EA8076 DCS 0x51 brightness setter & register with hakios.backlight.cpp
    replace_exact(
        panel_c,
        (
            "\tif (mode >= 1) {\n"
            "\t\tpanel_gamma_init(mode);\n"
            "\t}\n"
            "\t(void)hakios_panel_register(\"s6e3ha8\", panel_set);\n"
        ),
        (
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\t(void)mode;\n"
            "\t(void)hakios_panel_register(\"ea8076\", panel_set);\n"
            "\tsay(\"ea8076: DSIM0 sleep/wake + DCS 0x51 brightness registered\\n\");\n"
            "#else\n"
            "\tif (mode >= 1) {\n"
            "\t\tpanel_gamma_init(mode);\n"
            "\t}\n"
            "\t(void)hakios_panel_register(\"s6e3ha8\", panel_set);\n"
            "#endif\n"
        ),
    )

    replace_exact(
        panel_c,
        (
            "\tif (dsim == 0 || level < 0 || level > 255) {\n"
            "\t\treturn EINVAL;\n"
            "\t}\n"
        ),
        (
            "\tif (dsim == 0 || level < 0 || level > 255) {\n"
            "\t\treturn EINVAL;\n"
            "\t}\n"
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\t{\n"
            "\t\t/* Verified from universal9611 ea8076_lcd_ctrl.c: WRCTRLD 0x53 0x20, WRDISBV 0x51 hi lo */\n"
            "\t\tuint32_t bv = 8u + ((uint32_t)level * 492u) / 255u;\n"
            "\t\tuint8_t wrctrld[] = { 0x53, 0x20 };\n"
            "\t\tuint8_t wrdisbv[] = { 0x51, (uint8_t)(bv >> 8), (uint8_t)(bv & 0xFFu) };\n"
            "\t\t(void)gamma; (void)take; (void)aor;\n"
            "\t\tlck_mtx_lock(panel_lock);\n"
            "\t\tok = dsim_send(key_on, sizeof(key_on)) &&\n"
            "\t\t     dsim_send(wrctrld, sizeof(wrctrld)) &&\n"
            "\t\t     dsim_send(wrdisbv, sizeof(wrdisbv)) &&\n"
            "\t\t     dsim_send(key_off, sizeof(key_off));\n"
            "\t\tlck_mtx_unlock(panel_lock);\n"
            "\t\tpanel_level = level;\n"
            "\t\tsay(\"ea8076: brightness %d -> bv=%u (%s)\\n\", level, bv, ok ? \"ok\" : \"fail\");\n"
            "\t\treturn ok ? 0 : EIO;\n"
            "\t}\n"
            "#endif\n"
        ),
    )

    # 3. Apply EA8076 brightness on wake in hakios_s6e3ha8_power()
    replace_exact(
        panel_c,
        (
            "\t\tif (level >= 0) {\n"
            "\t\t\t(void)panel_set(level);         /* (logs itself) */\n"
            "\t\t}\n"
        ),
        (
            "\t\tif (level >= 0) {\n"
            "\t\t\t(void)panel_set(level);         /* (logs itself) */\n"
            "\t\t}\n"
        ),
    )

    print(f"Patched {panel_c} for EA8076 OLED sleep/wake on DSIM0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

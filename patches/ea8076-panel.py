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

    # 2. Skip S9-only gamma/brightness writes in hakios_s6e3ha8_init() on Exynos 9611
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
            "\tsay(\"ea8076: DSIM0 sleep/wake mode enabled (S9 gamma/brightness skipped)\\n\");\n"
            "#else\n"
            "\tif (mode >= 1) {\n"
            "\t\tpanel_gamma_init(mode);\n"
            "\t}\n"
            "\t(void)hakios_panel_register(\"s6e3ha8\", panel_set);\n"
            "#endif\n"
        ),
    )

    # 3. Skip panel_set() on wake in hakios_s6e3ha8_power() for EA8076
    replace_exact(
        panel_c,
        (
            "\t\tif (level >= 0) {\n"
            "\t\t\t(void)panel_set(level);         /* (logs itself) */\n"
            "\t\t}\n"
        ),
        (
            "#if !(defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u)\n"
            "\t\tif (level >= 0) {\n"
            "\t\t\t(void)panel_set(level);         /* (logs itself) */\n"
            "\t\t}\n"
            "#else\n"
            "\t\t(void)level;\n"
            "#endif\n"
        ),
    )

    print(f"Patched {panel_c} for EA8076 OLED sleep/wake on DSIM0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

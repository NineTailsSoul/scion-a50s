#!/usr/bin/env python3
"""Patch scion-kernel for A50s Part 2 drivers:
- Exynos 9611 GPIO keys on GPA1 (Vol+ pin 5, Vol- pin 6, Power pin 7)
- SM5713 battery/charger driver registration & hook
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


def patch_exynos_keys(keys_c: pathlib.Path) -> None:
    replace_exact(
        keys_c,
        (
            "static struct key {\n"
            "\tconst char *name;\n"
            "\tuint32_t bank, pin;\n"
            "\tuint32_t button;                /* HAKIOS_BUTTON_* */\n"
            "\tbool usable;                    /* the pin is an input or its interrupt */\n"
            "\tbool live;                      /* seen released: what it says is believed */\n"
            "\tbool held;                      /* as last reported */\n"
            "\tbool last;                      /* the previous look */\n"
            "\tuint32_t presses;\n"
            "} keys[] = {\n"
            "\t{ \"power\", BANK_GPA2, 4, HAKIOS_BUTTON_LOCK },\n"
            "\t{ \"volume-up\", BANK_GPA0, 3, HAKIOS_BUTTON_VOLUME_UP },\n"
            "\t{ \"volume-down\", BANK_GPA0, 4, HAKIOS_BUTTON_VOLUME_DOWN },\n"
            "\t{ \"bixby\", BANK_GPA0, 6, HAKIOS_BUTTON_HOME },\n"
            "};\n"
        ),
        (
            "static struct key {\n"
            "\tconst char *name;\n"
            "\tuint32_t bank, pin;\n"
            "\tuint32_t button;                /* HAKIOS_BUTTON_* */\n"
            "\tbool usable;                    /* the pin is an input or its interrupt */\n"
            "\tbool live;                      /* seen released: what it says is believed */\n"
            "\tbool held;                      /* as last reported */\n"
            "\tbool last;                      /* the previous look */\n"
            "\tuint32_t presses;\n"
            "} keys[] = {\n"
            "#ifdef EXYNOS_KEYS_BANK_GPA1\n"
            "\t{ \"power\", EXYNOS_KEYS_BANK_GPA1, 7, HAKIOS_BUTTON_LOCK },\n"
            "\t{ \"volume-up\", EXYNOS_KEYS_BANK_GPA1, 5, HAKIOS_BUTTON_VOLUME_UP },\n"
            "\t{ \"volume-down\", EXYNOS_KEYS_BANK_GPA1, 6, HAKIOS_BUTTON_VOLUME_DOWN },\n"
            "#else\n"
            "\t{ \"power\", BANK_GPA2, 4, HAKIOS_BUTTON_LOCK },\n"
            "\t{ \"volume-up\", BANK_GPA0, 3, HAKIOS_BUTTON_VOLUME_UP },\n"
            "\t{ \"volume-down\", BANK_GPA0, 4, HAKIOS_BUTTON_VOLUME_DOWN },\n"
            "\t{ \"bixby\", BANK_GPA0, 6, HAKIOS_BUTTON_HOME },\n"
            "#endif\n"
            "};\n"
        ),
    )

    replace_exact(
        keys_c,
        (
            "static bool\n"
            "key_held(const struct key *k, uint32_t gpa0, uint32_t gpa2)\n"
            "{\n"
            "\treturn (((k->bank == BANK_GPA0 ? gpa0 : gpa2) >> k->pin) & 1) == 0;\n"
            "}\n"
        ),
        (
            "static bool\n"
            "key_held(const struct key *k, uint32_t gpa0, uint32_t gpa2)\n"
            "{\n"
            "#ifdef EXYNOS_KEYS_BANK_GPA1\n"
            "\t(void)gpa0; (void)gpa2;\n"
            "\treturn ((rd(k->bank + BANK_DAT) >> k->pin) & 1) == 0;\n"
            "#else\n"
            "\treturn (((k->bank == BANK_GPA0 ? gpa0 : gpa2) >> k->pin) & 1) == 0;\n"
            "#endif\n"
            "}\n"
        ),
    )

    replace_exact(
        keys_c,
        (
            "\t\tif (tick % MINUTE_TICKS == 0) {\n"
            "\t\t\tsay(\"exynos_keys: a minute: presses power %u, volume-up %u, volume-down %u, bixby %u\\n\",\n"
            "\t\t\t    keys[0].presses, keys[1].presses, keys[2].presses, keys[3].presses);\n"
            "\t\t}\n"
        ),
        (
            "\t\tif (tick % MINUTE_TICKS == 0) {\n"
            "#ifdef EXYNOS_KEYS_BANK_GPA1\n"
            "\t\t\tsay(\"exynos_keys: a minute: presses power %u, volume-up %u, volume-down %u\\n\",\n"
            "\t\t\t    keys[0].presses, keys[1].presses, keys[2].presses);\n"
            "#else\n"
            "\t\t\tsay(\"exynos_keys: a minute: presses power %u, volume-up %u, volume-down %u, bixby %u\\n\",\n"
            "\t\t\t    keys[0].presses, keys[1].presses, keys[2].presses, keys[3].presses);\n"
            "#endif\n"
            "\t\t}\n"
        ),
    )


def patch_sm5713_hooks(root: pathlib.Path) -> None:
    input_c = root / "drivers" / "input" / "hakios.input.c"
    replace_exact(
        input_c,
        "extern void hakios_mms_ts_init(void);\n",
        (
            "extern void hakios_mms_ts_init(void);\n"
            "extern void hakios_sm5713_init(void);\n"
            "extern void hakios_exynos9611_cpufreq_init(void);\n"
            "extern void hakios_a50s_probes_init(void);\n"
            "extern void hakios_a50s_audio_init(void);\n"
            "extern void hakios_a50s_vib_init(void);\n"
            "extern void hakios_a50s_torch_init(void);\n"
            "extern void hakios_a50s_shub_init(void);\n"
        ),
    )
    replace_exact(
        input_c,
        "\thakios_mms_ts_init();\n",
        (
            "\thakios_mms_ts_init();\n"
            "\thakios_sm5713_init();\n"
            "\thakios_exynos9611_cpufreq_init();\n"
            "\thakios_a50s_probes_init();\n"
            "\thakios_a50s_audio_init();\n"
            "\thakios_a50s_vib_init();\n"
            "\thakios_a50s_torch_init();\n"
            "\thakios_a50s_shub_init();\n"
        ),
    )

    stubs_c = root / "drivers" / "core" / "hakios.stubs.c"
    replace_exact(
        stubs_c,
        "#ifndef HAKIOS_MMS_TS\nvoid hakios_mms_ts_init(void) {}\n#endif\n",
        (
            "#ifndef HAKIOS_MMS_TS\n"
            "void hakios_mms_ts_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_SM5713\n"
            "void hakios_sm5713_init(void) {}\n"
            "bool hakios_sm5713_is_ready(void) { return false; }\n"
            "bool hakios_sm5713_fled_torch(__unused bool on) { return false; }\n"
            "#endif\n\n"
            "#ifndef HAKIOS_EXYNOS9611_CPUFREQ\n"
            "void hakios_exynos9611_cpufreq_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_A50S_PROBES\n"
            "void hakios_a50s_probes_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_A50S_AUDIO\n"
            "void hakios_a50s_audio_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_A50S_VIB\n"
            "void hakios_a50s_vib_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_A50S_TORCH\n"
            "void hakios_a50s_torch_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_A50S_SHUB\n"
            "void hakios_a50s_shub_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_S6E3HA8\n"
            "bool hakios_s6e3ha8_is_asleep(void) { return false; }\n"
            "#endif\n"
        ),
    )


def patch_exynos_usb(usb_c: pathlib.Path) -> None:
    replace_exact(
        usb_c,
        "#define PMU_ISOL_BIT            (1u << 0)\n",
        (
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "#define PMU_ISOL_BIT            0x3u\n"
            "#else\n"
            "#define PMU_ISOL_BIT            (1u << 0)\n"
            "#endif\n"
        ),
    )
    replace_exact(
        usb_c,
        "static void\nsay_ldos(usb_glue_say_t say)\n{\n",
        (
            "static void\nsay_ldos(usb_glue_say_t say)\n{\n"
            "#if defined(EXYNOS_PRODUCT_ID) && EXYNOS_PRODUCT_ID == 0xE9610000u\n"
            "\t(void)say;\n"
            "\treturn;\n"
            "#endif\n"
        ),
    )


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <scion-kernel-dir>", file=sys.stderr)
        return 2

    root = pathlib.Path(sys.argv[1])
    patch_exynos_keys(root / "drivers" / "input" / "hakios.exynos_keys.c")
    patch_sm5713_hooks(root)
    patch_exynos_usb(root / "drivers" / "usb" / "hakios.exynos_usb.c")
    print(f"Patched {root} for A50s Part 2 drivers (keys + SM5713 + USB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

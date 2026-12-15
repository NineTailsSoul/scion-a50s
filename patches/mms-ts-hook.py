#!/usr/bin/env python3
"""Patch scion-kernel input subsystem and stubs to invoke hakios_mms_ts_init()."""

import pathlib
import sys


def replace_exact(path: pathlib.Path, old: str, new: str, expected: int) -> None:
    text = path.read_text(encoding="utf-8")
    count = text.count(old)
    if count != expected:
        raise AssertionError(
            f"{path}: expected {expected} occurrence(s) of {old!r}, found {count}"
        )
    path.write_text(text.replace(old, new), encoding="utf-8")
    print(f"Patched {path} ({count} replacement)")


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <scion-kernel-dir>", file=sys.stderr)
        return 2

    root = pathlib.Path(sys.argv[1])

    input_c = root / "drivers" / "input" / "hakios.input.c"
    replace_exact(
        input_c,
        "extern void hakios_exynos_dvfs_start(void);   /* drivers/soc/exynos/hakios.exynos_acpm.c */\n",
        (
            "extern void hakios_exynos_dvfs_start(void);   /* drivers/soc/exynos/hakios.exynos_acpm.c */\n"
            "extern void hakios_mms_ts_init(void);\n"
        ),
        1,
    )
    replace_exact(
        input_c,
        "\thakios_s6sy761_init();\n",
        "\thakios_s6sy761_init();\n\thakios_mms_ts_init();\n",
        1,
    )

    stubs_c = root / "drivers" / "core" / "hakios.stubs.c"
    replace_exact(
        stubs_c,
        "#ifndef HAKIOS_S6SY761\nvoid hakios_s6sy761_init(void) {}\n#endif\n",
        (
            "#ifndef HAKIOS_S6SY761\n"
            "void hakios_s6sy761_init(void) {}\n"
            "#endif\n\n"
            "#ifndef HAKIOS_MMS_TS\n"
            "void hakios_mms_ts_init(void) {}\n"
            "#endif\n"
        ),
        1,
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())

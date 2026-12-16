#!/usr/bin/env python3
"""Patch xnuloader/loader.c so a50s keeps XNU's boot window below 4 GB.

Exynos 9611 PSCI_CPU_ON (firmware) cannot boot secondary cores from physical
entry addresses >= 4 GB. Keeping the main window below 4 GB (0xA2000000) keeps
LowResetVectorBase below 4 GB while high RAM (0x0880000000..) is still passed
through hakios-extra-ram.
"""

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

    loader_c = pathlib.Path(sys.argv[1]) / "xnuloader" / "loader.c"

    old = (
        "\t\tlo = (lo + BASE_ALIGN - 1) & ~(BASE_ALIGN - 1);\n"
        "\t\thi &= ~(BASE_ALIGN - 1);\n"
        "\t\tif (hi > lo && hi - lo > best_size) {\n"
    )
    new = (
        "\t\tlo = (lo + BASE_ALIGN - 1) & ~(BASE_ALIGN - 1);\n"
        "\t\thi &= ~(BASE_ALIGN - 1);\n"
        "\t\tif (PLAT == &platform_a50s && lo >= 0x100000000ULL) {\n"
        "\t\t\tcontinue;\n"
        "\t\t}\n"
        "\t\tif (hi > lo && hi - lo > best_size) {\n"
    )
    replace_exact(loader_c, old, new, 1)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

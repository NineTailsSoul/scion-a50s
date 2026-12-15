#!/usr/bin/env python3
"""Patch xnuloader/loader.c to sign-extend 32-bit PSCI_AFFINITY_INFO returns."""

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

    replace_exact(
        loader_c,
        "\t\t\t\tstate = psci_call(PSCI_AFFINITY_INFO, mpidr, 0, 0);\n",
        "\t\t\t\tstate = (int64_t)(int32_t)psci_call(PSCI_AFFINITY_INFO, mpidr, 0, 0);\n",
        1,
    )

    replace_exact(
        loader_c,
        "\t\tint64_t state = psci_call(PSCI_AFFINITY_INFO, cpu_mpidr[i], 0, 0);\n",
        "\t\tint64_t state = (int64_t)(int32_t)psci_call(PSCI_AFFINITY_INFO, cpu_mpidr[i], 0, 0);\n",
        1,
    )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())

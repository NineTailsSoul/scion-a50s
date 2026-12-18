#!/usr/bin/env python3
"""Patch XNU arm_init.c so total RAM including hakios-extra-ram picks 16 KB pages.

low-window-32bit.py caps XNU's contiguous low boot window at 352 MB (<= 1 GB)
and passes the remaining ~4.5 GB via /chosen/hakios-extra-ram. Without this
fix, XNU checks only args->memSize (<= 1 GB) and sets PAGE_SHIFT_CONST = 12
(4 KB), causing cs_validate_codedirectory() to reject iOS 16.5 binaries and
dyld_shared_cache_arm64 with:
  disallowing unsupported code signature page shift: 14
"""

import pathlib
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <xnu-src-dir>", file=sys.stderr)
        return 2

    arm_init_c = pathlib.Path(sys.argv[1]) / "osfmk" / "arm" / "arm_init.c"
    text = arm_init_c.read_text(encoding="utf-8")

    old = (
        "\t\tif (args->memSize > 1ULL * 1024 * 1024 * 1024) {\n"
        "\t\t\t/*\n"
        "\t\t\t * arm64 device with > 1GB of RAM:\n"
        "\t\t\t * kernel uses 16KB pages.\n"
        "\t\t\t */\n"
        "\t\t\tPAGE_SHIFT_CONST = PAGE_MAX_SHIFT;\n"
        "\t\t} else {\n"
        "\t\t\t/*\n"
        "\t\t\t * arm64 device with <= 1GB of RAM:\n"
        "\t\t\t * kernel uses hardware page size\n"
        "\t\t\t * (4KB for H6/H7, 16KB for H8+).\n"
        "\t\t\t */\n"
        "\t\t\tPAGE_SHIFT_CONST = ARM_PGSHIFT;\n"
        "\t\t}\n"
    )

    new = (
        "\t\tuint64_t total_ram_bytes = args->memSize;\n"
        "\t\tvoid const *extra_ram_prop = NULL;\n"
        "\t\tif (SecureDTLookupEntry(NULL, \"/chosen\", &chosen) == kSuccess &&\n"
        "\t\t    SecureDTGetProperty(chosen, \"hakios-extra-ram\", &extra_ram_prop, &dt_entry_size) == kSuccess &&\n"
        "\t\t    dt_entry_size >= 16) {\n"
        "\t\t\tuint64_t const *ranges = (uint64_t const *)extra_ram_prop;\n"
        "\t\t\tunsigned int count = dt_entry_size / (2 * sizeof(uint64_t));\n"
        "\t\t\tfor (unsigned int i = 0; i < count; i++) {\n"
        "\t\t\t\ttotal_ram_bytes += ranges[2 * i + 1];\n"
        "\t\t\t}\n"
        "\t\t\tchosen = NULL;\n"
        "\t\t\tdt_entry_size = 0;\n"
        "\t\t}\n"
        "\t\tif (total_ram_bytes > 1ULL * 1024 * 1024 * 1024) {\n"
        "\t\t\t/*\n"
        "\t\t\t * arm64 device with > 1GB of RAM (including hakios-extra-ram):\n"
        "\t\t\t * kernel uses 16KB pages.\n"
        "\t\t\t */\n"
        "\t\t\tPAGE_SHIFT_CONST = PAGE_MAX_SHIFT;\n"
        "\t\t} else {\n"
        "\t\t\t/*\n"
        "\t\t\t * arm64 device with <= 1GB of RAM:\n"
        "\t\t\t * kernel uses hardware page size\n"
        "\t\t\t * (4KB for H6/H7, 16KB for H8+).\n"
        "\t\t\t */\n"
        "\t\t\tPAGE_SHIFT_CONST = ARM_PGSHIFT;\n"
        "\t\t}\n"
    )

    count = text.count(old)
    if count != 1:
        raise AssertionError(f"{arm_init_c}: expected 1 occurrence, found {count}")
    arm_init_c.write_text(text.replace(old, new, 1), encoding="utf-8")
    print(f"Patched {arm_init_c} (16 KB PAGE_SHIFT_CONST when total RAM > 1 GB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

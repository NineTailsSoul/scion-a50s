#!/usr/bin/env python3
"""Patch scion-kernel/drivers/storage/ufs/hakios.ufshc.c for Galaxy A50s (Exynos 9611).

Applies cleanly on top of Scion-Project/scion-kernel:
  1. Clears .carve_pa/.carve_size/.carve_wc and sets .read_only = true on Exynos 9611
     (0x13520000 HCI PA) because S9's 0xDA000000 carve-out overlaps live A50s RAM, while
     A50s already keeps XNU's boot window below 4 GB so hc_dma_alloc() works natively.
  2. Reads verified PMU UFS_PHY_CONTROL (+0x724) before mapping/reading UFSHCI 0x13520000
     so XNU skips UFSHCI safely if S-Boot/UEFI left the UFS PHY isolated.
"""
from pathlib import Path
import sys


def patch_ufshc(root: Path) -> None:
    p = root / "drivers" / "storage" / "ufs" / "hakios.ufshc.c"
    text = p.read_text(encoding="utf-8")

    # 1. Clear S9 0xDA000000 carveout & enforce read-only on Exynos 9611
    old_adopt = (
        "#if HAKIOS_SOC_RUNTIME\n"
        "\t\t\tif (hc_soc_own.adopt == exynos_adopt) {\n"
        "\t\t\t\thc_soc_own.pa = EXYNOS_UFS_HCI_PA;\n"
        "\t\t\t\thc_soc_own.vs_pa = EXYNOS_UFS_VS_PA;\n"
        "\t\t\t}\n"
        "#endif"
    )
    new_adopt = (
        "#if HAKIOS_SOC_RUNTIME\n"
        "\t\t\tif (hc_soc_own.adopt == exynos_adopt) {\n"
        "\t\t\t\thc_soc_own.pa = EXYNOS_UFS_HCI_PA;\n"
        "\t\t\t\thc_soc_own.vs_pa = EXYNOS_UFS_VS_PA;\n"
        "\t\t\t}\n"
        "#endif\n"
        "\t\t\tif (hc_soc_own.adopt == exynos_adopt && EXYNOS_UFS_HCI_PA == 0x13520000UL) {\n"
        "\t\t\t\thc_soc_own.carve_pa = 0;\n"
        "\t\t\t\thc_soc_own.carve_size = 0;\n"
        "\t\t\t\thc_soc_own.carve_wc = 0;\n"
        "\t\t\t\thc_soc_own.dma_lo = 0;\n"
        "\t\t\t\thc_soc_own.dma_hi = 0;\n"
        "\t\t\t\thc_soc_own.read_only = true;\n"
        "\t\t\t}"
    )
    if old_adopt not in text:
        raise SystemExit("ufs-a50s: hc_soc_own exynos_adopt block not found")
    text = text.replace(old_adopt, new_adopt, 1)

    # 2. Safe PMU +0x724 pre-check before mapping/reading 0x13520000
    old_map = (
        "\tif (hc_soc->pa == 0) {\n"
        "\t\tpa = hc_pci_find();\n"
        "\t} else {\n"
        "\t\tpa = hc_soc->pa;\n"
        "\t\thc = ml_io_map(hc_soc->pa, hc_soc->size);"
    )
    new_map = (
        "\tif (hc_soc->adopt == exynos_adopt && EXYNOS_UFS_HCI_PA == 0x13520000UL) {\n"
        "\t\tuint32_t pmu724 = exy_peek(EXY_PMU_PHY_PA);\n"
        "\t\thc_say(\"ufs: own: a50s: PMU +0x724=%08x\\n\", pmu724);\n"
        "\t\tif ((pmu724 & 1u) == 0) {\n"
        "\t\t\thc_not_used(\"a50s: UFS PHY isolated in PMU (+0x724 bit 0 clear); skipping UFSHCI safely\");\n"
        "\t\t\treturn false;\n"
        "\t\t}\n"
        "\t}\n"
        "\tif (hc_soc->pa == 0) {\n"
        "\t\tpa = hc_pci_find();\n"
        "\t} else {\n"
        "\t\tpa = hc_soc->pa;\n"
        "\t\thc = ml_io_map(hc_soc->pa, hc_soc->size);"
    )
    if old_map not in text:
        raise SystemExit("ufs-a50s: hc_own_probe map block not found")
    text = text.replace(old_map, new_map, 1)

    p.write_text(text, encoding="utf-8")
    print(f"Patched {p} for A50s read-only UFS probe (+0x724)")


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(f"usage: {sys.argv[0]} <scion-kernel-dir>")
    patch_ufshc(Path(sys.argv[1]))


if __name__ == "__main__":
    main()

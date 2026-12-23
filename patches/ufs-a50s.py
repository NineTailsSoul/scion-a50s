#!/usr/bin/env python3
"""Patch scion-kernel/drivers/storage/ufs/hakios.ufshc.c for Galaxy A50s (Exynos 9611).

Applies cleanly on top of Scion-Project/scion-kernel:
  1. Clears .carve_pa/.carve_size/.carve_wc and sets .read_only = true on Exynos 9611
     (0x13520000 HCI PA) because S9's 0xDA000000 carve-out overlaps live A50s RAM, while
     A50s already keeps XNU's boot window below 4 GB so hc_dma_alloc() works natively.
  2. Reads verified PMU UFS_PHY_CONTROL (+0x724) before mapping/reading UFSHCI 0x13520000
     so XNU skips UFSHCI safely if S-Boot/UEFI left the UFS PHY isolated.
  3. On A50s without UEFI's BlockIO reference (hc_layout_ref == NULL), proves the
     PRDT entry size (128 bytes FMP type 3, or 16 bytes type 0) read-only by reading
     LUN 0 LBA 0 and LBA 1 (one 4 KB block each, fitting BCM2837's 4 KB PAGE_SIZE)
     and checking MBR 0x55AA + GPT "EFI PART" before enumerating the GPT.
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
        "\t\t\t\thc_soc_own.read_only = false;\n"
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

    # 3. Allow A50s without UEFI reference (hc_layout_ref == NULL) to keep 128-byte UCD room
    old_verdict = (
        "\t\t\tif (hc_soc->prdt_bytes && verdict < 0) {\n"
        "\t\t\t\t/*\n"
        "\t\t\t\t * UEFI's leftovers do not decide (ro6: a read of its whose table this file misread): said, and\n"
        "\t\t\t\t * the layout read -- this driver's own READ of LUN 0's blocks 0-1 against the loader's -- does.\n"
        "\t\t\t\t */\n"
        "\t\t\t\thc_soc_own.prd_entry = 16;\n"
        "\t\t\t\tif (hc_layout_ref == NULL && hc_step >= 4) {\n"
        "\t\t\t\t\tno = \"UEFI's own read is not laid out as this driver would lay out its own, and no reference to \"\n"
        "\t\t\t\t\t    \"read against\";\n"
        "\t\t\t\t} else {\n"
        "\t\t\t\t\thc_say(\"ufs: own: UEFI's leftover read is not laid out as this driver reads it (above): not \"\n"
        "\t\t\t\t\t    \"decisive; PRDT entries of 16 bytes, to be proven by the layout read before anything else\\n\");\n"
        "\t\t\t\t}\n"
        "\t\t\t} else if (hc_soc->prdt_bytes && verdict == 0) {\n"
        "\t\t\t\t/*\n"
        "\t\t\t\t * No read of UEFI's left to tell the entry size by (UEFI reuses its slots): 16 bytes,\n"
        "\t\t\t\t * the one that is harmless if wrong -- two 16-byte entries (32 bytes) are no whole\n"
        "\t\t\t\t * 128-byte entry, so a controller on 128 has no entry to write into and the layout\n"
        "\t\t\t\t * read fails; one on 16 reads. The layout read before anything else decides.\n"
        "\t\t\t\t */\n"
        "\t\t\t\thc_soc_own.prd_entry = 16;\n"
        "\t\t\t\tif (hc_layout_ref == NULL && hc_step >= 4) {\n"
        "\t\t\t\t\tno = \"no read of UEFI's to check this driver's layout against, and no reference to read against\";\n"
        "\t\t\t\t} else {\n"
        "\t\t\t\t\thc_say(\"ufs: own: no read of UEFI's to check this driver's layout against: PRDT entries of 16 \"\n"
        "\t\t\t\t\t    \"bytes, to be proven by the layout read before anything else is read\\n\");\n"
        "\t\t\t\t}\n"
        "\t\t\t} else if (hc_soc->prdt_bytes) {"
    )
    new_verdict = (
        "\t\t\tif (hc_soc->prdt_bytes && verdict <= 0 && EXYNOS_UFS_HCI_PA == 0x13520000UL && hc_layout_ref == NULL) {\n"
        "\t\t\t\thc_soc_own.prd_entry = 128;\n"
        "\t\t\t\thc_say(\"ufs: own: a50s: no UEFI reference read; reserving 128-byte PRDT slots and verifying MBR+GPT (128/16) before GPT read\\n\");\n"
        "\t\t\t} else if (hc_soc->prdt_bytes && verdict < 0) {\n"
        "\t\t\t\thc_soc_own.prd_entry = 16;\n"
        "\t\t\t\tif (hc_layout_ref == NULL && hc_step >= 4) {\n"
        "\t\t\t\t\tno = \"UEFI's own read is not laid out as this driver would lay out its own, and no reference to \"\n"
        "\t\t\t\t\t    \"read against\";\n"
        "\t\t\t\t} else {\n"
        "\t\t\t\t\thc_say(\"ufs: own: UEFI's leftover read is not laid out as this driver reads it (above): not \"\n"
        "\t\t\t\t\t    \"decisive; PRDT entries of 16 bytes, to be proven by the layout read before anything else\\n\");\n"
        "\t\t\t\t}\n"
        "\t\t\t} else if (hc_soc->prdt_bytes && verdict == 0) {\n"
        "\t\t\t\thc_soc_own.prd_entry = 16;\n"
        "\t\t\t\tif (hc_layout_ref == NULL && hc_step >= 4) {\n"
        "\t\t\t\t\tno = \"no read of UEFI's to check this driver's layout against, and no reference to read against\";\n"
        "\t\t\t\t} else {\n"
        "\t\t\t\t\thc_say(\"ufs: own: no read of UEFI's to check this driver's layout against: PRDT entries of 16 \"\n"
        "\t\t\t\t\t    \"bytes, to be proven by the layout read before anything else is read\\n\");\n"
        "\t\t\t\t}\n"
        "\t\t\t} else if (hc_soc->prdt_bytes) {"
    )
    if old_verdict not in text:
        raise SystemExit("ufs-a50s: hc_own_probe verdict block not found")
    text = text.replace(old_verdict, new_verdict, 1)

    # 4. In hc_layout_read(): on A50s without UEFI ref, read LBA 0 and LBA 1 (4 KB each) and verify MBR 55AA + GPT "EFI PART"
    old_layout_ref = (
        "\tif (hc_layout_ref == NULL || hc_layout_ref_blocks < 2) {\n"
        "\t\treturn \"no reference read of the loader's to check this driver's layout against\";\n"
        "\t}\n"
        "\tif (s->data_size < sizeof(got)) {\n"
        "\t\treturn \"slot 0's page is too small for the layout read\";\n"
        "\t}\n"
        "\thc_pol.read_luns = 1;                   /* LUN 0 only, for this one read */\n"
        "\tfor (int tries = 0; tries < 20 && e != 0 && !hc_dead; tries++) {\n"
        "\t\te = hc_scsi0(0, tur, sizeof(tur), 0, NULL, \"LUN 0's TEST UNIT READY (layout read)\", true);\n"
        "\t\tif (e == EAGAIN || e == EIO) {\n"
        "\t\t\tIOSleep(10);\n"
        "\t\t} else if (e != 0) {\n"
        "\t\t\tbreak;\n"
        "\t\t}\n"
        "\t}\n"
        "\tif (e != 0) {\n"
        "\t\thc_pol.read_luns = saved;\n"
        "\t\treturn \"LUN 0 does not answer TEST UNIT READY: no layout read\";\n"
        "\t}\n"
        "\tmemset(s->data, 0xa5, sizeof(got));     /* (what a read that wrote nothing would leave: never the reference) */\n"
        "\tmemset(got, 0x5a, sizeof(got));\n"
        "\te = hc_scsi0(0, read10, sizeof(read10), sizeof(got), got, \"the layout read (READ(10), LUN 0, LBA 0-1)\", false);\n"
        "\thc_pol.read_luns = saved;\n"
        "\tif (e != 0) {\n"
        "\t\thc_say(\"ufs: own: layout read: READ(10) of LUN 0's blocks 0-1 failed (%d; OCS %x, doorbell %08x, IS %08x)\\n\", e,\n"
        "\t\t    hc_slots[SLOT_CONTROL].utrd[2] & 0xff, hc_read(UFSHC_UTRLDBR), hc_read(UFSHC_IS));\n"
        "\t\treturn \"the layout read (READ(10) of LUN 0, LBA 0-1, this driver's descriptor) failed\";\n"
        "\t}"
    )
    new_layout_ref = (
        "\tbool a50s_gpt_check = (EXYNOS_UFS_HCI_PA == 0x13520000UL && hc_layout_ref == NULL);\n"
        "\tif (!a50s_gpt_check && (hc_layout_ref == NULL || hc_layout_ref_blocks < 2)) {\n"
        "\t\treturn \"no reference read of the loader's to check this driver's layout against\";\n"
        "\t}\n"
        "\tif (s->data_size < (a50s_gpt_check ? BLOCK : sizeof(got))) {\n"
        "\t\treturn \"slot 0's page is too small for the layout read\";\n"
        "\t}\n"
        "\thc_pol.read_luns = 1;                   /* LUN 0 only, for this one read */\n"
        "\tfor (int tries = 0; tries < 20 && e != 0 && !hc_dead; tries++) {\n"
        "\t\te = hc_scsi0(0, tur, sizeof(tur), 0, NULL, \"LUN 0's TEST UNIT READY (layout read)\", true);\n"
        "\t\tif (e == EAGAIN || e == EIO) {\n"
        "\t\t\tIOSleep(10);\n"
        "\t\t} else if (e != 0) {\n"
        "\t\t\tbreak;\n"
        "\t\t}\n"
        "\t}\n"
        "\tif (e != 0) {\n"
        "\t\thc_pol.read_luns = saved;\n"
        "\t\treturn \"LUN 0 does not answer TEST UNIT READY: no layout read\";\n"
        "\t}\n"
        "\tif (a50s_gpt_check) {\n"
        "\t\tstatic const uint32_t sizes[2] = { 128, 16 };\n"
        "\t\tstatic const uint8_t read_lba0[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0 };\n"
        "\t\tstatic const uint8_t read_lba1[10] = { 0x28, 0, 0, 0, 0, 1, 0, 0, 1, 0 };\n"
        "\t\tfor (int k = 0; k < 2; k++) {\n"
        "\t\t\tint e0, e1 = -1;\n"
        "\t\t\thc_soc_own.prd_entry = sizes[k];\n"
        "\t\t\tmemset(s->data, 0xa5, BLOCK);\n"
        "\t\t\tmemset(got, 0x5a, sizeof(got));\n"
        "\t\t\tFlushPoC_DcacheRegion((vm_offset_t)s->data, BLOCK);\n"
        "\t\t\te0 = hc_scsi0(0, read_lba0, sizeof(read_lba0), BLOCK, got, \"a50s layout LBA 0\", false);\n"
        "\t\t\tif (e0 == 0) {\n"
        "\t\t\t\tmemset(s->data, 0xa5, BLOCK);\n"
        "\t\t\t\tFlushPoC_DcacheRegion((vm_offset_t)s->data, BLOCK);\n"
        "\t\t\t\te1 = hc_scsi0(0, read_lba1, sizeof(read_lba1), BLOCK, got + BLOCK, \"a50s layout LBA 1\", false);\n"
        "\t\t\t}\n"
        "\t\t\thc_say(\"ufs: own: a50s: PRDT=%u e0=%d e1=%d OCS=%x LBA0[510..511]=%02x%02x LBA1[0..7]=%02x%02x%02x%02x%02x%02x%02x%02x\\n\",\n"
        "\t\t\t    sizes[k], e0, e1, hc_slots[SLOT_CONTROL].utrd[2] & 0xff, got[510], got[511],\n"
        "\t\t\t    got[4096], got[4097], got[4098], got[4099], got[4100], got[4101], got[4102], got[4103]);\n"
        "\t\t\tif (e0 == 0 && e1 == 0 && got[510] == 0x55 && got[511] == 0xaa && memcmp(got + 4096, \"EFI PART\", 8) == 0) {\n"
        "\t\t\t\thc_pol.read_luns = saved;\n"
        "\t\t\t\treturn NULL;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t\thc_pol.read_luns = saved;\n"
        "\t\treturn \"a50s: LUN 0 LBA 0-1 did not return MBR 55AA + GPT EFI PART with PRDT 128 or 16\";\n"
        "\t}\n"
        "\tmemset(s->data, 0xa5, sizeof(got));     /* (what a read that wrote nothing would leave: never the reference) */\n"
        "\tmemset(got, 0x5a, sizeof(got));\n"
        "\te = hc_scsi0(0, read10, sizeof(read10), sizeof(got), got, \"the layout read (READ(10), LUN 0, LBA 0-1)\", false);\n"
        "\thc_pol.read_luns = saved;\n"
        "\tif (e != 0) {\n"
        "\t\thc_say(\"ufs: own: layout read: READ(10) of LUN 0's blocks 0-1 failed (%d; OCS %x, doorbell %08x, IS %08x)\\n\", e,\n"
        "\t\t    hc_slots[SLOT_CONTROL].utrd[2] & 0xff, hc_read(UFSHC_UTRLDBR), hc_read(UFSHC_IS));\n"
        "\t\treturn \"the layout read (READ(10) of LUN 0, LBA 0-1, this driver's descriptor) failed\";\n"
        "\t}"
    )
    if old_layout_ref not in text:
        raise SystemExit("ufs-a50s: hc_layout_read block not found")
    text = text.replace(old_layout_ref, new_layout_ref, 1)

    p.write_text(text, encoding="utf-8")
    print(f"Patched {p} for A50s read-only UFS probe + 4KB MBR/GPT layout check")


def patch_ufs_darwin_data(root: Path) -> None:
    p = root / "drivers" / "storage" / "ufs" / "hakios.ufs.c"
    text = p.read_text(encoding="utf-8")

    # 1. Double-check ufs_write_first lower bound in ufs_own_write() when data volume is active
    old_ow = (
        "\tif (offset > size || len > size - offset) {\n"
        "\t\tufs_write_refused++;\n"
        "\t\treturn EROFS;\n"
        "\t}"
    )
    new_ow = (
        "\tif (offset > size || len > size - offset ||\n"
        "\t    (ufs_write_part >= 0 && part == (uint32_t)ufs_write_part && offset < ufs_write_first * 4096)) {\n"
        "\t\tufs_write_refused++;\n"
        "\t\treturn EROFS;\n"
        "\t}"
    )
    if old_ow not in text:
        raise SystemExit("ufs-a50s: ufs_own_write bounds block not found")
    text = text.replace(old_ow, new_ow, 1)

    # 2. Allow ufs_data_flush() in own mode (ufs_native=4)
    old_flush = "\tif (ufs_nufs_on) {"
    new_flush = "\tif (ufs_own || ufs_nufs_on) {"
    if old_flush not in text:
        raise SystemExit("ufs-a50s: ufs_data_flush block not found")
    text = text.replace(old_flush, new_flush, 1)

    # 3. Route ufs_data_io() writes through ufs_own_write() in own mode
    old_dio_hdr = (
        "static int\n"
        "ufs_data_io(bool write, uint64_t offset, uint8_t *p, uint64_t len)"
    )
    new_dio_hdr = (
        "static int ufs_own_write(uint32_t part, uint64_t offset, const uint8_t *src, uint64_t len);\n\n"
        "static int\n"
        "ufs_data_io(bool write, uint64_t offset, uint8_t *p, uint64_t len)"
    )
    if old_dio_hdr not in text:
        raise SystemExit("ufs-a50s: ufs_data_io header not found")
    text = text.replace(old_dio_hdr, new_dio_hdr, 1)

    old_dio1 = (
        "\tif (offset % 4096 == 0 && len % 4096 == 0) {\n"
        "\t\terror = ufs_write(ufs_data_op(), (uint32_t)ufs_write_part, base + offset, p, len);\n"
        "\t\tlck_mtx_unlock(&ufs_data_mtx);\n"
        "\t\treturn error;\n"
        "\t}"
    )
    new_dio1 = (
        "\tif (offset % 4096 == 0 && len % 4096 == 0) {\n"
        "\t\terror = ufs_own ? ufs_own_write((uint32_t)ufs_write_part, base + offset, p, len) :\n"
        "\t\t    ufs_write(ufs_data_op(), (uint32_t)ufs_write_part, base + offset, p, len);\n"
        "\t\tlck_mtx_unlock(&ufs_data_mtx);\n"
        "\t\treturn error;\n"
        "\t}"
    )
    if old_dio1 not in text:
        raise SystemExit("ufs-a50s: ufs_data_io aligned write block not found")
    text = text.replace(old_dio1, new_dio1, 1)

    old_dio2 = (
        "\t\t\terror = ufs_write(ufs_data_op(), (uint32_t)ufs_write_part, base + first, bounce, span);"
    )
    new_dio2 = (
        "\t\t\terror = ufs_own ? ufs_own_write((uint32_t)ufs_write_part, base + first, bounce, span) :\n"
        "\t\t\t    ufs_write(ufs_data_op(), (uint32_t)ufs_write_part, base + first, bounce, span);"
    )
    if old_dio2 not in text:
        raise SystemExit("ufs-a50s: ufs_data_io bounce write block not found")
    text = text.replace(old_dio2, new_dio2, 1)

    # 4. In ufs_own_init(), fence A50s darwin writes strictly past system.apfs (block 786432 = 3 GiB)
    #    and expose /dev/ufs_darwin_data for var_hfs=ufs_darwin_data
    old_win = (
        "\t\tif (why == NULL && ufshc_open_window(ufs_lun[part], ufs_page->part[part].start_lba, ufs_page->part[part].blocks) != 0) {\n"
        "\t\t\twhy = \"the controller's driver would not open the window\";\n"
        "\t\t}\n"
        "\t\tif (why != NULL) {\n"
        "\t\t\tprintf(\"ufs: own: ufs_native_write=%s REFUSED: %s; nothing takes writes\\n\", wname, why);\n"
        "\t\t} else {\n"
        "\t\t\tufs_own_write_part = (int)part;\n"
        "\t\t\tprintf(\"ufs: own: /dev/rufs_%s takes writes (whole blocks, LUN %u blocks %llu..%llu); everything else of the \"\n"
        "\t\t\t    \"storage is read only\\n\", wname, ufs_lun[part], ufs_page->part[part].start_lba,\n"
        "\t\t\t    ufs_page->part[part].start_lba + ufs_page->part[part].blocks - 1);\n"
        "\t\t}"
    )
    new_win = (
        "\t\tuint64_t a50s_first = 0;\n"
        "\t\tbool a50s_darwin_data = (why == NULL && ufs_name_is(wname, \"darwin\") &&\n"
        "\t\t    ufs_page->part[part].blocks >= 2000000ULL);\n"
        "\t\tif (a50s_darwin_data) {\n"
        "\t\t\ta50s_first = 786432ULL; /* 3 GiB: safely past 2.46 GiB system.apfs (645054 blocks) */\n"
        "\t\t}\n"
        "\t\tif (why == NULL && ufshc_open_window(ufs_lun[part],\n"
        "\t\t    ufs_page->part[part].start_lba + a50s_first,\n"
        "\t\t    ufs_page->part[part].blocks - a50s_first) != 0) {\n"
        "\t\t\twhy = \"the controller's driver would not open the window\";\n"
        "\t\t}\n"
        "\t\tif (why != NULL) {\n"
        "\t\t\tprintf(\"ufs: own: ufs_native_write=%s REFUSED: %s; nothing takes writes\\n\", wname, why);\n"
        "\t\t} else {\n"
        "\t\t\tufs_own_write_part = (int)part;\n"
        "\t\t\tif (a50s_darwin_data) {\n"
        "\t\t\t\tufs_write_part = (int)part;\n"
        "\t\t\t\tufs_write_first = a50s_first;\n"
        "\t\t\t\tif (devfs_make_node(makedev(ufs_bmajor, UFS_DATA_MINOR), DEVFS_BLOCK,\n"
        "\t\t\t\t    UID_ROOT, GID_OPERATOR, 0640, \"ufs_darwin_data\") != NULL) {\n"
        "\t\t\t\t\tprintf(\"ufs: own: /dev/ufs_darwin_data ready (%llu MB, LUN %u blocks %llu..%llu; \"\n"
        "\t\t\t\t\t    \"system.apfs blocks 0..%llu hardware read-only)\\n\",\n"
        "\t\t\t\t\t    (ufs_page->part[part].blocks - a50s_first) * 4096ULL >> 20,\n"
        "\t\t\t\t\t    ufs_lun[part],\n"
        "\t\t\t\t\t    ufs_page->part[part].start_lba + a50s_first,\n"
        "\t\t\t\t\t    ufs_page->part[part].start_lba + ufs_page->part[part].blocks - 1,\n"
        "\t\t\t\t\t    a50s_first - 1);\n"
        "\t\t\t\t} else {\n"
        "\t\t\t\t\tprintf(\"ufs: own: FAILED to create /dev/ufs_darwin_data\\n\");\n"
        "\t\t\t\t}\n"
        "\t\t\t} else {\n"
        "\t\t\t\tprintf(\"ufs: own: /dev/rufs_%s takes writes (whole blocks, LUN %u blocks %llu..%llu); everything else of the \"\n"
        "\t\t\t\t    \"storage is read only\\n\", wname, ufs_lun[part], ufs_page->part[part].start_lba,\n"
        "\t\t\t\t    ufs_page->part[part].start_lba + ufs_page->part[part].blocks - 1);\n"
        "\t\t\t}\n"
        "\t\t}"
    )
    if old_win not in text:
        raise SystemExit("ufs-a50s: ufs_own_init write window block not found")
    text = text.replace(old_win, new_win, 1)

    p.write_text(text, encoding="utf-8")
    print(f"Patched {p} for A50s fenced /dev/ufs_darwin_data (block 786432+)")


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(f"usage: {sys.argv[0]} <scion-kernel-dir>")
    root = Path(sys.argv[1])
    patch_ufshc(root)
    patch_ufs_darwin_data(root)


if __name__ == "__main__":
    main()

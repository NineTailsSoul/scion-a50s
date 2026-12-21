#!/usr/bin/env python3
"""Patch scion-kernel ACPM and Mali drivers for Exynos 9611 (SM-A507FN).

Parameterizes the 9810-only register offsets via <sys/hakios.exynos_soc.h>
overrides defined in socs/exynos9611/include/hakios.exynos9611_soc.h while
preserving Exynos 9810 defaults cleanly.
"""

import pathlib
import sys


def replace_exact(path: pathlib.Path, old: str, new: str, expected: int = 1) -> None:
    text = path.read_text(encoding="utf-8")
    count = text.count(old)
    if count != expected:
        raise AssertionError(
            f"{path}: expected {expected} occurrence(s) of snippet, found {count}:\n{old[:120]!r}"
        )
    path.write_text(text.replace(old, new), encoding="utf-8")


def patch_acpm(acpm_c: pathlib.Path) -> None:
    # 1. Support standard framework.h APSHARE_BUILDINFO_OFFSET (0x64, 24-byte strings)
    #    as well as 9810's 0x6C (25-byte strings) during acpm_setup().
    replace_exact(
        acpm_c,
        (
            "\tif (!printable(INITDATA + ID_BUILD, 25)) {\n"
            "\t\tsay(\"acpm: no firmware's table at SRAM +%#x (its version string is not text): not used\\n\", INITDATA);\n"
            "\t\tfor (uint32_t o = 0; o < 0x80; o += 0x20) {\n"
            "\t\t\tsay(\"acpm: SRAM +%#x: %08x %08x %08x %08x %08x %08x %08x %08x\\n\", INITDATA + o, srd(INITDATA + o),\n"
            "\t\t\t    srd(INITDATA + o + 4), srd(INITDATA + o + 8), srd(INITDATA + o + 12), srd(INITDATA + o + 16),\n"
            "\t\t\t    srd(INITDATA + o + 20), srd(INITDATA + o + 24), srd(INITDATA + o + 28));\n"
            "\t\t}\n"
            "\t\treturn false;\n"
            "\t}\n"
            "\tcopy_string(INITDATA + ID_BUILD, version, sizeof(version));\n"
            "\tcopy_string(INITDATA + ID_BUILD + 25, built, sizeof(built));\n"
        ),
        (
            "\tuint32_t build_off = ID_BUILD, build_step = 25;\n"
            "\tif (!printable(INITDATA + build_off, 25)) {\n"
            "\t\tif (printable(INITDATA + 0x64, 24)) {\n"
            "\t\t\tbuild_off = 0x64;\n"
            "\t\t\tbuild_step = 24;\n"
            "\t\t} else {\n"
            "\t\t\tsay(\"acpm: no firmware's table at SRAM +%#x (its version string is not text): not used\\n\", INITDATA);\n"
            "\t\t\tfor (uint32_t o = 0; o < 0x80; o += 0x20) {\n"
            "\t\t\t\tsay(\"acpm: SRAM +%#x: %08x %08x %08x %08x %08x %08x %08x %08x\\n\", INITDATA + o, srd(INITDATA + o),\n"
            "\t\t\t\t    srd(INITDATA + o + 4), srd(INITDATA + o + 8), srd(INITDATA + o + 12), srd(INITDATA + o + 16),\n"
            "\t\t\t\t    srd(INITDATA + o + 20), srd(INITDATA + o + 24), srd(INITDATA + o + 28));\n"
            "\t\t\t}\n"
            "\t\t\treturn false;\n"
            "\t\t}\n"
            "\t}\n"
            "\tcopy_string(INITDATA + build_off, version, sizeof(version));\n"
            "\tcopy_string(INITDATA + build_off + build_step, built, sizeof(built));\n"
        ),
    )

    # 2. Allow SoC headers to override or disable CMU_MIF_PA safely.
    replace_exact(
        acpm_c,
        "#define CMU_MIF_PA              0x1B800000u     /* Apollo cal-if exynos9810 cmucal-sfr.c: CMU_MIF; PLL_CON0_PLL_MIF +0x120 */\n",
        (
            "#ifdef EXYNOS_CMU_MIF_PA\n"
            "#define CMU_MIF_PA              EXYNOS_CMU_MIF_PA\n"
            "#else\n"
            "#define CMU_MIF_PA              0x1B800000u     /* Apollo cal-if exynos9810 cmucal-sfr.c: CMU_MIF; PLL_CON0_PLL_MIF +0x120 */\n"
            "#endif\n"
        ),
    )
    replace_exact(
        acpm_c,
        "\tif (cmu_mif == 0 && (cmu_mif = ml_io_map(CMU_MIF_PA, 0x1000)) == 0) {\n",
        "\tif (CMU_MIF_PA == 0 || (cmu_mif == 0 && (cmu_mif = ml_io_map(CMU_MIF_PA, 0x1000)) == 0)) {\n",
    )

    # 3. Log ACPM channel setup via loader_log_line in hakios_exynos_dvfs_start()
    #    and abort immediately on first DVFS timeout instead of hammering APM.
    replace_exact(
        acpm_c,
        (
            "void hakios_exynos_dvfs_start(void);\n"
            "void\n"
            "hakios_exynos_dvfs_start(void)\n"
        ),
        (
            "static int\n"
            "dvfs_say(const char *fmt, ...)\n"
            "{\n"
            "\tva_list ap;\n"
            "\tchar buf[256];\n"
            "\tva_start(ap, fmt);\n"
            "\tvsnprintf(buf, sizeof(buf), fmt, ap);\n"
            "\tva_end(ap);\n"
            "\tprintf(\"%s\", buf);\n"
            "\tloader_log_line(buf);\n"
            "\treturn 0;\n"
            "}\n"
            "\n"
            "void hakios_exynos_dvfs_start(void);\n"
            "void\n"
            "hakios_exynos_dvfs_start(void)\n"
        ),
    )
    replace_exact(
        acpm_c,
        (
            "\t\tif (!hakios_acpm_init(printf)) {\n"
            "\t\t\tprintf(\"dvfs: no ACPM: %s left as they are\\n\", doms[i].name);\n"
            "\t\t\treturn;\n"
            "\t\t}\n"
            "\t\theld = doms[i].index == 3 ? ceil_big(want, ceil_why(&(struct ceil_in){ .guard = 0 })) : want;\n"
            "\t\te1 = hakios_acpm_dvfs_get(doms[i].index, &before);\n"
            "\t\te2 = hakios_acpm_dvfs_set(doms[i].index, held);\n"
            "\t\te3 = hakios_acpm_dvfs_get(doms[i].index, &after);\n"
            "\t\tsnprintf(line, sizeof(line), \"dvfs: %s: %u kHz (%d) -> asked %u kHz (%d) -> now %u kHz (%d)%s\\n\", doms[i].name, before,\n"
            "\t\t    e1, held, e2, after, e3, held < want ? \"; cpufreq_big= held at 1794 MHz: needs ocp_guard=4 (docs/ios27/OCP.md)\" : \"\");\n"
            "\t\tprintf(\"%s\", line);\n"
            "\t\tloader_log_line(line);\n"
        ),
        (
            "\t\tif (!hakios_acpm_init(dvfs_say)) {\n"
            "\t\t\tdvfs_say(\"dvfs: no ACPM: %s left as they are\\n\", doms[i].name);\n"
            "\t\t\treturn;\n"
            "\t\t}\n"
            "\t\theld = doms[i].index == 3 ? ceil_big(want, ceil_why(&(struct ceil_in){ .guard = 0 })) : want;\n"
            "\t\te1 = hakios_acpm_dvfs_get(doms[i].index, &before);\n"
            "\t\tif (e1 != 0) {\n"
            "\t\t\tdvfs_say(\"dvfs: %s: get failed (%d); aborting DVFS to protect ACPM\\n\", doms[i].name, e1);\n"
            "\t\t\treturn;\n"
            "\t\t}\n"
            "\t\te2 = hakios_acpm_dvfs_set(doms[i].index, held);\n"
            "\t\te3 = hakios_acpm_dvfs_get(doms[i].index, &after);\n"
            "\t\tsnprintf(line, sizeof(line), \"dvfs: %s: %u kHz (%d) -> asked %u kHz (%d) -> now %u kHz (%d)%s\\n\", doms[i].name, before,\n"
            "\t\t    e1, held, e2, after, e3, held < want ? \"; cpufreq_big= held at 1794 MHz: needs ocp_guard=4 (docs/ios27/OCP.md)\" : \"\");\n"
            "\t\tprintf(\"%s\", line);\n"
            "\t\tloader_log_line(line);\n"
        ),
    )


def patch_mali(mali_c: pathlib.Path) -> None:
    # 1. Parameterize PMU G3D configuration/status offsets + g3d_off low-power table.
    replace_exact(
        mali_c,
        (
            "#define PMU_G3D_CONFIGURATION   0x4040          /* 0x14064040: [3:0] = 0xF asks for pd-embedded_g3d on, 0 off */\n"
            "#define PMU_G3D_STATUS          0x4044          /* 0x14064044: [3:0] = 0xF when it is on */\n"
            "#define G3D_ON                  0xfu\n"
            "#define G3D_WAIT_US             100000u         /* the S9+ port waits 10 ms */\n"
            "/*\n"
            " * The G3D's low-power settings from Samsung's pmucal_lpm_init, written before the domain goes off (offset, mask, value).\n"
            " * Without them the S9+ domain stopped half off (STATUS 0x002F000E) and the next GPU access was an SError.\n"
            " */\n"
            "static const struct { uint32_t at, mask, value; const char *name; } g3d_lpm[] = {\n"
            "\t{ 0x4690, 0x3u, 0x2u, \"MEMORY_EMBEDDED_G3D_OPTION\" },\n"
            "\t{ 0x4680, 0x2u, 0x0u, \"PWR_EMBEDDED_G3D_OPTION\" },\n"
            "\t{ 0x4684, 0xfffu, 0x363u, \"PWR_EMBEDDED_G3D_DURATION\" },\n"
            "\t{ 0x15a8, 0x1u, 0x1u, \"SCI_CRPPORTPWRDN\" },\n"
            "\t{ 0x15ac, 0x1u, 0x1u, \"PWR_EMBEDDED_G3D\" },\n"
            "};\n"
        ),
        (
            "#ifdef EXYNOS_MALI_PMU_CONFIG\n"
            "#define PMU_G3D_CONFIGURATION   EXYNOS_MALI_PMU_CONFIG\n"
            "#define PMU_G3D_STATUS          EXYNOS_MALI_PMU_STATUS\n"
            "#else\n"
            "#define PMU_G3D_CONFIGURATION   0x4040          /* 0x14064040: [3:0] = 0xF asks for pd-embedded_g3d on, 0 off */\n"
            "#define PMU_G3D_STATUS          0x4044          /* 0x14064044: [3:0] = 0xF when it is on */\n"
            "#endif\n"
            "#define G3D_ON                  0xfu\n"
            "#define G3D_WAIT_US             100000u         /* the S9+ port waits 10 ms */\n"
            "/*\n"
            " * The G3D's low-power settings from Samsung's pmucal, written before the domain goes off (offset, mask, value).\n"
            " * Without them the S9+ domain stopped half off (STATUS 0x002F000E) and the next GPU access was an SError.\n"
            " */\n"
            "static const struct { uint32_t at, mask, value; const char *name; } g3d_lpm[] = {\n"
            "#ifdef EXYNOS_MALI_PMU_G3D_OFF_9611\n"
            "\t{ 0x4068, 0x1u, 0x1u, \"G3D_OPTION\" },\n"
            "\t{ 0x4a68, 0x3u, 0x2u, \"MEMORY_G3D_OPTION\" },\n"
            "\t{ 0x13cc, 0x3u, 0x3u, \"CLKSTOP_OPEN_CMU_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x144c, 0x1u, 0x0u, \"FORCE_AUTOCLKGATE_CMU_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x148c, 0x1u, 0x1u, \"CLKSTOP_CMU_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x14cc, 0x1u, 0x0u, \"DISABLE_PLL_CMU_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x150c, 0x3u, 0x0u, \"RESET_LOGIC_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x154c, 0x3u, 0x0u, \"MEMORY_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x158c, 0x3u, 0x0u, \"RESET_CMU_G3D_SYS_PWR_REG\" },\n"
            "\t{ 0x160c, 0x1u, 0x0u, \"LPI_RESIDUAL_CMU_G3D_SYS_PWR_REG\" },\n"
            "#else\n"
            "\t{ 0x4690, 0x3u, 0x2u, \"MEMORY_EMBEDDED_G3D_OPTION\" },\n"
            "\t{ 0x4680, 0x2u, 0x0u, \"PWR_EMBEDDED_G3D_OPTION\" },\n"
            "\t{ 0x4684, 0xfffu, 0x363u, \"PWR_EMBEDDED_G3D_DURATION\" },\n"
            "\t{ 0x15a8, 0x1u, 0x1u, \"SCI_CRPPORTPWRDN\" },\n"
            "\t{ 0x15ac, 0x1u, 0x1u, \"PWR_EMBEDDED_G3D\" },\n"
            "#endif\n"
            "};\n"
        ),
    )

    # 2. Parameterize CMU_G3D PLL_CON0 / PLL_CON2 / MUX_CLK_G3D_BUSD offsets.
    replace_exact(
        mali_c,
        (
            "#define PLL_CON0                0x140           /* PLL_G3D */\n"
            "#define PLL_CON2                0x148           /* PLL_CON2_LOCK while the PLL locks and the domain is on, _OFF after */\n"
            "#define MUX_CLK_G3D_BUSD        0x1000\n"
        ),
        (
            "#ifdef EXYNOS_MALI_CMU_PLL_CON0\n"
            "#define PLL_CON0                EXYNOS_MALI_CMU_PLL_CON0\n"
            "#define PLL_CON2                EXYNOS_MALI_CMU_PLL_CON2\n"
            "#define MUX_CLK_G3D_BUSD        EXYNOS_MALI_CMU_MUX_BUSD\n"
            "#else\n"
            "#define PLL_CON0                0x140           /* PLL_G3D */\n"
            "#define PLL_CON2                0x148           /* PLL_CON2_LOCK while the PLL locks and the domain is on, _OFF after */\n"
            "#define MUX_CLK_G3D_BUSD        0x1000\n"
            "#endif\n"
        ),
    )

    # 3. Parameterize PMIC BUCK control/output registers (S2MPS18 BUCK6 vs S2MPU09 BUCK5).
    replace_exact(
        mali_c,
        (
            "#define B6CTRL                  0x2a            /* [7:6]: 11 always on, 10 the G3D power pin's (g3d_en), 00 off */\n"
            "#define B6OUT                   0x2b            /* 300 mV + 6.25 mV a step */\n"
        ),
        (
            "#ifdef EXYNOS_MALI_PMIC_B_CTRL\n"
            "#define B6CTRL                  EXYNOS_MALI_PMIC_B_CTRL\n"
            "#define B6OUT                   EXYNOS_MALI_PMIC_B_OUT\n"
            "#else\n"
            "#define B6CTRL                  0x2a            /* [7:6]: 11 always on, 10 the G3D power pin's (g3d_en), 00 off */\n"
            "#define B6OUT                   0x2b            /* 300 mV + 6.25 mV a step */\n"
            "#endif\n"
        ),
    )


def patch_userland_build(build_sh: pathlib.Path) -> None:
    # Keep libOSMesa.8.dylib (with panfrost, ~15 MB raw / ~6 MB compressed in root.apfs)
    # inside root.apfs instead of moving >4 MB files to system.apfs (/usr/local/redwood),
    # so boot-only builds deliver the updated Panfrost Mesa without rebuilding 2.5 GB system.apfs.
    replace_exact(
        build_sh,
        "for f in $(cd root && find lib bin -type f -size +4M 2>/dev/null); do\n",
        "for f in $(cd root && find lib bin -type f -size +25M 2>/dev/null); do\n",
    )


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <scion-kernel-dir>", file=sys.stderr)
        return 2

    root = pathlib.Path(sys.argv[1])
    acpm_c = root / "drivers" / "soc" / "exynos" / "hakios.exynos_acpm.c"
    mali_c = root / "drivers" / "gpu" / "mali" / "hakios.mali.c"
    build_sh = root / "userland" / "build.sh"

    patch_acpm(acpm_c)
    patch_mali(mali_c)
    patch_userland_build(build_sh)
    print(f"Patched {acpm_c}, {mali_c}, and {build_sh} for Exynos 9611 Mali-G72 + root.apfs Panfrost")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

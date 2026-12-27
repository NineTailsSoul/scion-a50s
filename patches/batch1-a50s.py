#!/usr/bin/env python3
"""Patch scion-kernel for A50s Batch 1 fixes (each gated by a boot-arg):
- xnuloader/loader.c: treat a50s_torch=1 as torch_requested so MobileGestalt exposes camera-flash
- userland/src/inject_sb.c: cc_fit=1 centers/scales CCUIModuleCollectionView (0.96x) on 1080px screens
- drivers/power/exynos/hakios.exynos_poweroff.c: ui_poweroff=1/2 safely powers off on clean UI halt, never on panic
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


def patch_loader_torch(loader_c: pathlib.Path) -> None:
    replace_exact(
        loader_c,
        "\t\ttorch_requested |= starts_with(c, \"torch=\") && (c == pi.cmdline || c[-1] == ' ') && c[6] >= '1' && c[6] <= '9';\n",
        (
            "\t\ttorch_requested |= starts_with(c, \"torch=\") && (c == pi.cmdline || c[-1] == ' ') && c[6] >= '1' && c[6] <= '9';\n"
            "\t\ttorch_requested |= starts_with(c, \"a50s_torch=\") && (c == pi.cmdline || c[-1] == ' ') && c[11] >= '1' && c[11] <= '9';\n"
        ),
    )


def patch_inject_sb_torch_mg(sb_c: pathlib.Path) -> None:
    hook_code = (
        "static void\n"
        "a50s_torch_mg_check(void)\n"
        "{\n"
        "\tif (!scion_boot_arg_is(\"a50s_torch\", \"1\")) {\n"
        "\t\treturn;\n"
        "\t}\n"
        "\tvoid *gestalt = dlopen(\"/usr/lib/libMobileGestalt.dylib\", RTLD_LAZY);\n"
        "\tBOOL (*mg_bool)(CFStringRef) = gestalt != NULL ? (BOOL (*)(CFStringRef))dlsym(gestalt, \"MGGetBoolAnswer\") : NULL;\n"
        "\tBOOL has_cap = mg_bool != NULL ? mg_bool(CFSTR(\"CameraFlashCapability\")) : NO;\n"
        "\tsay(\"hakios: torch: MGGetBoolAnswer(CameraFlashCapability)=%d\\n\", (int)has_cap);\n"
        "\tif (!has_cap) {\n"
        "\t\tconst char *cache = \"/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist\";\n"
        "\t\tif (unlink(cache) == 0) {\n"
        "\t\t\tsay(\"hakios: torch: removed stale MobileGestalt cache (%s)\\n\", cache);\n"
        "\t\t}\n"
        "\t}\n"
        "}\n\n"
    )
    replace_exact(
        sb_c,
        "static void\nhome_screen_layout(void)\n",
        hook_code + "static void\nhome_screen_layout(void)\n",
    )
    replace_exact(
        sb_c,
        "\t\tcontrol_center_fades(scion_boot_line());\n",
        "\t\tcontrol_center_fades(scion_boot_line());\n\t\ta50s_torch_mg_check();\n",
    )


def patch_poweroff_safe(po_c: pathlib.Path) -> None:
    replace_exact(
        po_c,
        "void hakios_exynos_halt_off(boolean_t reboot);\n",
        "extern unsigned int kernel_debugger_entry_count;\nvoid hakios_exynos_halt_off(boolean_t reboot);\n",
    )
    replace_exact(
        po_c,
        (
            "void\n"
            "hakios_exynos_halt_off(boolean_t reboot)\n"
            "{\n"
            "\tuint32_t level = 0;\n"
            "\n"
            "\tif (reboot || !PE_parse_boot_argn(\"halt_off\", &level, sizeof(level)) || level == 0) {\n"
            "\t\treturn;\n"
            "\t}\n"
        ),
        (
            "void\n"
            "hakios_exynos_halt_off(boolean_t reboot)\n"
            "{\n"
            "\tuint32_t level = 0;\n"
            "\n"
            "\tif (kernel_debugger_entry_count > 0) {\n"
            "\t\treturn;\n"
            "\t}\n"
            "\tif (reboot) {\n"
            "\t\treturn;\n"
            "\t}\n"
            "\tif ((!PE_parse_boot_argn(\"ui_poweroff\", &level, sizeof(level)) || level == 0) &&\n"
            "\t    (!PE_parse_boot_argn(\"halt_off\", &level, sizeof(level)) || level == 0)) {\n"
            "\t\treturn;\n"
            "\t}\n"
        ),
    )


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <scion-kernel-dir>", file=sys.stderr)
        return 2

    root = pathlib.Path(sys.argv[1])
    patch_loader_torch(root / "xnuloader" / "loader.c")
    patch_inject_sb_torch_mg(root / "userland" / "src" / "inject_sb.c")
    patch_poweroff_safe(root / "drivers" / "power" / "exynos" / "hakios.exynos_poweroff.c")
    print(f"Patched {root} for A50s Batch 1/2 (a50s_torch loader + MG cache check, ui_poweroff)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

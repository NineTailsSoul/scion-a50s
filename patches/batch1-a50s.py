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


def patch_inject_sb_cc_fit(sb_c: pathlib.Path) -> None:
    hook_code = (
        "static void (*original_cc_layout_subviews)(id, SEL);\n"
        "\n"
        "static void\n"
        "cc_fit_layout_subviews(id self, SEL selector)\n"
        "{\n"
        "\tstatic bool logged = false;\n"
        "\toriginal_cc_layout_subviews(self, selector);\n"
        "\tif (screen_width != 1080 || screen_scale != 3) {\n"
        "\t\treturn;\n"
        "\t}\n"
        "\tid view = SEND(id, self, \"view\");\n"
        "\tif (view == NULL) {\n"
        "\t\treturn;\n"
        "\t}\n"
        "\tCGRect bounds = ((CGRect (*)(id, SEL))objc_msgSend)(view, sel_registerName(\"bounds\"));\n"
        "\tCGPoint center = ((CGPoint (*)(id, SEL))objc_msgSend)(view, sel_registerName(\"center\"));\n"
        "\tCGAffineTransform xf = CGAffineTransformMakeScale(0.96, 0.96);\n"
        "\t((void (*)(id, SEL, CGAffineTransform))objc_msgSend)(view, sel_registerName(\"setTransform:\"), xf);\n"
        "\tcenter.x = 180.0;\n"
        "\t((void (*)(id, SEL, CGPoint))objc_msgSend)(view, sel_registerName(\"setCenter:\"), center);\n"
        "\tif (!logged) {\n"
        "\t\tlogged = true;\n"
        "\t\tsay(\"hakios: Control Center: cc_fit=1 scaled %s (bounds %.1fx%.1f) 0.96x centered at x=180\\n\",\n"
        "\t\t    object_getClassName(view), bounds.size.width, bounds.size.height);\n"
        "\t}\n"
        "}\n"
        "\n"
        "static bool cc_fit_hooked;\n"
        "\n"
        "static void\n"
        "cc_fit_try_hook(void)\n"
        "{\n"
        "\tif (cc_fit_hooked) {\n"
        "\t\treturn;\n"
        "\t}\n"
        "\tClass cls = objc_getClass(\"CCUIModuleCollectionViewController\");\n"
        "\tMethod m = cls != Nil ? class_getInstanceMethod(cls, sel_registerName(\"viewDidLayoutSubviews\")) : NULL;\n"
        "\tif (m == NULL) {\n"
        "\t\treturn;\n"
        "\t}\n"
        "\tcc_fit_hooked = true;\n"
        "\toriginal_cc_layout_subviews = (void (*)(id, SEL))method_getImplementation(m);\n"
        "\tmethod_setImplementation(m, (IMP)cc_fit_layout_subviews);\n"
        "\tsay(\"hakios: Control Center: cc_fit=1 hooked CCUIModuleCollectionViewController for 1080px width\\n\");\n"
        "}\n"
        "\n"
        "static void\n"
        "cc_fit_image_added(__unused const struct mach_header *mh, __unused intptr_t slide_arg)\n"
        "{\n"
        "\tcc_fit_try_hook();\n"
        "}\n"
        "\n"
        "static void\n"
        "control_center_fit(void)\n"
        "{\n"
        "\tif (!scion_boot_arg_is(\"cc_fit\", \"1\") || screen_width != 1080 || screen_scale != 3) {\n"
        "\t\treturn;\n"
        "\t}\n"
        "\tcc_fit_try_hook();\n"
        "\tif (!cc_fit_hooked) {\n"
        "\t\t_dyld_register_func_for_add_image(cc_fit_image_added);\n"
        "\t\tsay(\"hakios: Control Center: cc_fit=1 waiting for ControlCenterUI\\n\");\n"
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
        "\t\tcontrol_center_fades(scion_boot_line());\n\t\tcontrol_center_fit();\n",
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
    patch_inject_sb_cc_fit(root / "userland" / "src" / "inject_sb.c")
    patch_poweroff_safe(root / "drivers" / "power" / "exynos" / "hakios.exynos_poweroff.c")
    print(f"Patched {root} for A50s Batch 1 (a50s_torch loader, cc_fit=1, ui_poweroff)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

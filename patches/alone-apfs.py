#!/usr/bin/env python3
"""Patch userland/build.sh so ALONE=1 builds root.apfs without ../sysimage."""

import pathlib
import sys

VAR_SKEL_DIRS = [
    ("1777", 0, 0, "/private/var/tmp"),
    ("755", 0, 0, "/private/var/run"),
    ("755", 0, 0, "/private/var/run/lock"),
    ("755", 0, 0, "/private/var/vm"),
    ("755", 0, 0, "/private/var/log"),
    ("755", 0, 0, "/private/var/log/asl"),
    ("755", 0, 0, "/private/var/log/com.apple.xpc.launchd"),
    ("755", 0, 0, "/private/var/log/DiagnosticMessages"),
    ("755", 0, 0, "/private/var/empty"),
    ("755", 0, 0, "/private/var/folders"),
    ("755", 0, 0, "/private/var/spool"),
    ("755", 0, 0, "/private/var/spool/cups"),
    ("755", 0, 0, "/private/var/cache"),
    ("755", 0, 0, "/private/var/lib"),
    ("755", 0, 0, "/private/var/preferences"),
    ("755", 0, 0, "/private/var/preferences/SystemConfiguration"),
    ("755", 0, 0, "/private/var/networkd"),
    ("755", 0, 0, "/private/var/select"),
    ("755", 0, 0, "/private/var/backups"),
    ("755", 0, 0, "/private/var/audit"),
    ("755", 0, 0, "/private/var/msgs"),
    ("755", 0, 0, "/private/var/installd"),
    ("755", 0, 0, "/private/var/hardware"),
    ("755", 0, 0, "/private/var/Keychains"),
    ("755", 0, 0, "/private/var/db"),
    ("755", 0, 0, "/private/var/db/caches"),
    ("755", 272, 272, "/private/var/db/diagnostics"),
    ("755", 272, 272, "/private/var/db/diagnostics/timesync"),
    ("755", 272, 272, "/private/var/db/diagnostics/Persist"),
    ("755", 272, 272, "/private/var/db/diagnostics/Special"),
    ("755", 272, 272, "/private/var/db/uuidtext"),
    ("755", 0, 0, "/private/var/db/timezone"),
    ("755", 0, 0, "/private/var/db/timezone/zoneinfo"),
    ("1777", 0, 0, "/private/var/db/hakios-metal-cache"),
    ("700", 0, 0, "/private/var/db/sudo"),
    ("755", 0, 0, "/private/var/db/dslocal"),
    ("755", 0, 0, "/private/var/containers"),
    ("755", 0, 0, "/private/var/containers/Data"),
    ("755", 0, 0, "/private/var/containers/Shared"),
    ("755", 0, 0, "/private/var/containers/Bundle"),
    ("755", 0, 0, "/private/var/containers/Temp"),
    ("711", 501, 501, "/private/var/mobile"),
    ("700", 501, 501, "/private/var/mobile/tmp"),
    ("755", 501, 501, "/private/var/mobile/Documents"),
    ("755", 501, 501, "/private/var/mobile/Downloads"),
    ("755", 501, 501, "/private/var/mobile/Library"),
    ("755", 501, 501, "/private/var/mobile/Library/Caches"),
    ("755", 501, 501, "/private/var/mobile/Library/Preferences"),
    ("755", 501, 501, "/private/var/mobile/Library/Logs"),
    ("755", 501, 501, "/private/var/mobile/Library/Keychains"),
    ("755", 501, 501, "/private/var/mobile/Library/Cookies"),
    ("755", 501, 501, "/private/var/mobile/Containers"),
    ("755", 501, 501, "/private/var/mobile/Containers/Data"),
    ("755", 501, 501, "/private/var/mobile/Containers/Shared"),
    ("750", 0, 0, "/private/var/root"),
    ("700", 0, 0, "/private/var/root/Documents"),
    ("700", 0, 0, "/private/var/root/Library"),
    ("700", 0, 0, "/private/var/root/Library/Caches"),
    ("700", 0, 0, "/private/var/root/Library/Preferences"),
    ("700", 0, 0, "/private/var/root/Library/Logs"),
]


def build_var_skel() -> str:
    seen = set()
    lines = []
    for mode, uid, gid, path in VAR_SKEL_DIRS:
        assert path.startswith("/private/var/") and path not in seen, path
        parent = path.rsplit("/", 1)[0]
        assert parent == "/private/var" or parent in seen, f"missing parent for {path}"
        seen.add(path)
        lines.append(f"d\t{mode}\t{uid}\t{gid}\t{path}")
    assert len(lines) > 50, len(lines)
    return "\n".join(lines) + "\n"


def replace_exact(path: pathlib.Path, old: str, new: str, expected: int = 1) -> None:
    text = path.read_text(encoding="utf-8")
    count = text.count(old)
    if count != expected:
        raise AssertionError(
            f"{path}: expected {expected} occurrence(s) of {old!r}, found {count}"
        )
    path.write_text(text.replace(old, new), encoding="utf-8")


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <scion-kernel-dir>", file=sys.stderr)
        return 2

    build_sh = pathlib.Path(sys.argv[1]) / "userland" / "build.sh"
    skel_text = build_var_skel()

    anchor1 = (
        '\t[ -n "$DARWIN_JOBS" ] && OSLOG=${OSLOG-com.apple.backboardd} '
        "./mkjobs.py ${REST:+--rest} $VOLUME $DARWIN/rootfs root/LaunchDaemons $DARWIN_JOBS\n"
        "fi\n"
    )
    elif_block = (
        '\t[ -n "$DARWIN_JOBS" ] && OSLOG=${OSLOG-com.apple.backboardd} '
        "./mkjobs.py ${REST:+--rest} $VOLUME $DARWIN/rootfs root/LaunchDaemons $DARWIN_JOBS\n"
        'elif [ -n "$ALONE" ]; then\n'
        "\tmkdir -p root/dev root/private/var\n"
        '\tcp "${RC:-rc.alone}" root/etc/rc\n'
        "\tcat > root/etc/var.skel <<'VAR_SKEL_EOF'\n"
        f"{skel_text}"
        "VAR_SKEL_EOF\n"
        "fi\n"
    )
    replace_exact(build_sh, anchor1, elif_block, 1)

    anchor2 = (
        "[ -d root/lib/HakiosAudio.driver ] && "
        "ln -s /redwood/lib/HakiosAudio.driver root/hal/HakiosAudio.driver\n"
    )
    hal_guard = anchor2 + (
        'if [ -n "$ALONE" ] && [ ! -d "$DARWIN/rootfs/usr/lib" ] && '
        "[ ! -d root/lib/HakiosAudio.driver ]; then rmdir root/hal; fi\n"
    )
    replace_exact(build_sh, anchor2, hal_guard, 1)

    print(f"Patched {build_sh} ({len(VAR_SKEL_DIRS)} var.skel dirs)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

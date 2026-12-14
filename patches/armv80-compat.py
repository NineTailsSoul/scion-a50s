#!/usr/bin/env python3
# Replace ARMv8.1/8.2 PAN and UAO instructions with nop (Cortex-A53 is ARMv8.0-A).
import sys
from pathlib import Path

root = Path(sys.argv[1])
expected = {"xnuloader/loader.c": 2, "xnuloader/smp.c": 4}
for rel, want in expected.items():
    p = root / rel
    s = p.read_text()
    n = s.count(".inst 0xd500409f") + s.count(".inst 0xd500407f")
    assert n == want, f"{rel}: expected {want} PAN/UAO insts, found {n}"
    s = s.replace(".inst 0xd500409f", "nop").replace(".inst 0xd500407f", "nop")
    p.write_text(s)
    print(f"{rel}: replaced {n}")

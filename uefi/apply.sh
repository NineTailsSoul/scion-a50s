#!/bin/bash
set -euo pipefail

MU_DIR="${1:-Mu-Silicium}"
REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"

# Copy structural boilerplate from S5E7885Pkg and a7Pkg
rm -rf "$MU_DIR/Silicon/Samsung/S5E9611Pkg" "$MU_DIR/Platforms/Samsung/a50sPkg"
cp -r "$MU_DIR/Silicon/Samsung/S5E7885Pkg" "$MU_DIR/Silicon/Samsung/S5E9611Pkg"
cp -r "$MU_DIR/Platforms/Samsung/a7Pkg" "$MU_DIR/Platforms/Samsung/a50sPkg"

# Rename a7 -> a50s and S5E7885 -> S5E9611 in boilerplate files
rm -f "$MU_DIR/Silicon/Samsung/S5E9611Pkg/S5E7885Pkg.dsc.inc"
mv "$MU_DIR/Platforms/Samsung/a50sPkg/a7.dec" "$MU_DIR/Platforms/Samsung/a50sPkg/a50s.dec"
mv "$MU_DIR/Platforms/Samsung/a50sPkg/a7.fdf" "$MU_DIR/Platforms/Samsung/a50sPkg/a50s.fdf"
rm -f "$MU_DIR/Platforms/Samsung/a50sPkg/a7.dsc"

sed -i 's/a7Pkg/a50sPkg/g; s/a7\.dsc/a50s.dsc/g; s/"a7"/"a50s"/g; s/\x27a7\x27/\x27a50s\x27/g' \
  "$MU_DIR/Platforms/Samsung/a50sPkg/DeviceBuild.py"
sed -i 's/S5E7885/S5E9611/g' \
  "$MU_DIR/Silicon/Samsung/S5E9611Pkg/Library/PlatformSecLib/PlatformSecLib.inf" \
  "$MU_DIR/Silicon/Samsung/S5E9611Pkg/Library/GpioBankLib/GpioBankLib.inf"
sed -i 's/a7/a50s/g' \
  "$MU_DIR/Platforms/Samsung/a50sPkg/Library/MemoryMapLib/MemoryMapLib.inf" \
  "$MU_DIR/Platforms/Samsung/a50sPkg/Library/KeypadDeviceLib/KeypadDeviceLib.inf"

# Overlay verified SM-A507FN / Exynos 9611 source files
cp -rv "$REPO_DIR/uefi/files/"* "$MU_DIR/"
echo "Applied S5E9611Pkg & a50sPkg overlay to $MU_DIR"

#!/bin/bash
set -e
IMG=/mnt/d/op13-woa/winpe_hybridswap.img
SRC=/mnt/d/op13-woa/winpe-esp
MNT=/tmp/winpe_mnt
mkdir -p "$MNT"
LOOP=$(losetup -b 4096 -f --show "$IMG")
cleanup() {
  umount "$MNT" 2>/dev/null || true
  losetup -d "$LOOP" 2>/dev/null || true
}
trap cleanup EXIT
mount -t vfat "$LOOP" "$MNT"
cp -r "$SRC"/* "$MNT"/
sync
df -h "$MNT"
ls -la "$MNT/sources/boot.wim"
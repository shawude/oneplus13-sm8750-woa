#!/bin/bash
set -e
IMG="/mnt/c/Users/30807/.gemini/antigravity/scratch/oneplus13-woa/winpe_hybridswap.img"
SRC="/mnt/c/Users/30807/.gemini/antigravity/scratch/oneplus13-woa/winpe-esp"
which mkfs.vfat || { echo "NO_MKFS_VFAT"; exit 2; }
rm -f "$IMG"
truncate -s 1024M "$IMG"
mkfs.vfat -F 32 -S 4096 -n WINPE "$IMG"
mkdir -p /tmp/mnt_winpe
mount -o loop "$IMG" /tmp/mnt_winpe
cp -r "$SRC"/* /tmp/mnt_winpe/
sync
ls -la /tmp/mnt_winpe
ls -la /tmp/mnt_winpe/efi/boot
df -h /tmp/mnt_winpe
umount /tmp/mnt_winpe
ls -lh "$IMG"

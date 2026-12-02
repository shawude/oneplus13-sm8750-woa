import struct

IMG = r"C:\Users\30807\.gemini\antigravity\scratch\oneplus13-woa\winpe_hybridswap.img"

# 1024 MiB = 262144 sectors of 4096 bytes
BPS = 4096
TOTAL_SECTORS = (1024 * 1024 * 1024) // BPS  # 262144
SPC = 1                # 1 sector per cluster = 4KB clusters (~261k clusters -> valid FAT32!)
RESERVED = 32          # 32 reserved sectors
NUM_FATS = 2
# Each FAT entry is 4 bytes -> 1024 entries per 4096-byte sector
# Total clusters ~ 262144 -> FAT size = ceil(262144 / 1024) = 256 sectors
FAT_SZ = 256

# Boot sector (VBR) at sector 0 (and backup at sector 6)
vbr = bytearray(BPS)
vbr[0:3] = b"\xEB\x58\x90"
vbr[3:11] = b"MSDOS5.0"
struct.pack_into("<H", vbr, 11, BPS)
vbr[13] = SPC
struct.pack_into("<H", vbr, 14, RESERVED)
vbr[16] = NUM_FATS
struct.pack_into("<H", vbr, 17, 0)       # RootEntCnt = 0 for FAT32
struct.pack_into("<H", vbr, 19, 0)       # TotSec16 = 0
vbr[21] = 0xF8                           # Media = fixed disk
struct.pack_into("<H", vbr, 22, 0)       # FATSz16 = 0
struct.pack_into("<H", vbr, 24, 63)      # SecPerTrk
struct.pack_into("<H", vbr, 26, 255)     # NumHeads
struct.pack_into("<I", vbr, 28, 0)       # HiddSec
struct.pack_into("<I", vbr, 32, TOTAL_SECTORS)
struct.pack_into("<I", vbr, 36, FAT_SZ)  # FATSz32
struct.pack_into("<H", vbr, 40, 0)       # ExtFlags
struct.pack_into("<H", vbr, 42, 0)       # FSVer
struct.pack_into("<I", vbr, 44, 2)       # RootClus = 2
struct.pack_into("<H", vbr, 48, 1)       # FSInfo = sector 1
struct.pack_into("<H", vbr, 50, 6)       # BkBootSec = sector 6
vbr[64] = 0x80                           # DrvNum
vbr[66] = 0x29                           # BootSig
struct.pack_into("<I", vbr, 67, 0x20261202)  # VolID
vbr[71:82] = b"WINPE      "              # VolLab
vbr[82:90] = b"FAT32   "                 # FilSysType
vbr[510:512] = b"\x55\xAA"

# FSInfo at sector 1 (and backup at sector 7)
fsinfo = bytearray(BPS)
struct.pack_into("<I", fsinfo, 0, 0x41615252)    # LeadSig "RRaA"
struct.pack_into("<I", fsinfo, 484, 0x61417272)  # StrucSig "rrAa"
struct.pack_into("<I", fsinfo, 488, 0xFFFFFFFF)  # Free_Count (unknown)
struct.pack_into("<I", fsinfo, 492, 3)           # Nxt_Free
fsinfo[510:512] = b"\x55\xAA"

# First sector of FAT (entries 0, 1, 2 for root dir)
fat0 = bytearray(BPS)
struct.pack_into("<III", fat0, 0, 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)

# Root directory sector (volume label entry)
root = bytearray(BPS)
root[0:11] = b"WINPE      "
root[11] = 0x08  # Volume ID attribute

with open(IMG, "wb") as f:
    f.truncate(TOTAL_SECTORS * BPS)
    f.seek(0 * BPS); f.write(vbr)
    f.seek(1 * BPS); f.write(fsinfo)
    f.seek(6 * BPS); f.write(vbr)
    f.seek(7 * BPS); f.write(fsinfo)
    f.seek(RESERVED * BPS); f.write(fat0)
    f.seek((RESERVED + FAT_SZ) * BPS); f.write(fat0)
    f.seek((RESERVED + NUM_FATS * FAT_SZ) * BPS); f.write(root)

print(f"Created clean 1024MB 4K-sector FAT32 image: {IMG}")

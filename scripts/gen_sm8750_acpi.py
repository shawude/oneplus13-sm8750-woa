"""Generate ACPI for dodge. Use --repo for an isolated Mu-Silicium build."""
import argparse
import os
from pathlib import Path
import struct

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parent / "Mu-Silicium")
REPO = parser.parse_args().repo
OUT_DIR = os.path.join(REPO, "Silicium-ACPI", "Platforms", "OnePlus", "dodge")
KAILUA_DSDT = os.path.join(REPO, "Silicium-ACPI", "Silicon", "Qualcomm", "Kailua", "DSDT_Minimal.aml")

if not os.path.isfile(KAILUA_DSDT):
    parser.error("Missing Kailua template. Specify --repo <Mu-Silicium root>")
os.makedirs(OUT_DIR, exist_ok=True)


def fix_checksum(buf: bytearray) -> bytes:
    buf[9] = 0
    buf[9] = (-sum(buf)) & 0xFF
    assert (sum(buf) & 0xFF) == 0, "Checksum verification failed!"
    return bytes(buf)


def make_header(sig: bytes, length: int, rev: int, oem_id=b"QCOM  ", oem_tid=b"SM8750  ", oem_rev=0x00008750) -> bytearray:
    assert len(sig) == 4 and len(oem_id) == 6 and len(oem_tid) == 8
    return bytearray(struct.pack(
        "<4sIBB6s8sI4sI",
        sig, length, rev, 0, oem_id, oem_tid, oem_rev, b"QCOM", 1
    ))


def aml_pkg_length(payload_len: int) -> bytes:
    """Encode ACPI AML PkgLength (includes the length of the PkgLength field itself)."""
    if payload_len + 1 < 0x40:
        return bytes([payload_len + 1])
    total = payload_len + 2
    if total < 0x1000:
        return bytes([0x40 | (total & 0x0F), (total >> 4) & 0xFF])
    total = payload_len + 3
    if total < 0x100000:
        return bytes([0x80 | (total & 0x0F), (total >> 4) & 0xFF, (total >> 12) & 0xFF])
    raise ValueError(f"PkgLength too large: {payload_len}")


def build_usb0_xhci_aml() -> bytes:
    """Build AML Device (USB0) for SM8750 DWC3 xHCI (0x0A600000, GSIV 0xA5)."""
    # Name (_HID, "PNP0D10")
    hid = b"\x08_HID\x0dPNP0D10\x00"
    # Name (_UID, Zero)
    uid = b"\x08_UID\x00"
    # Name (_CCA, Zero)  -- Non-cache-coherent DMA (matching Qualcomm DSDT)
    cca = b"\x08_CCA\x00"
    # Method (_STA, 0, NotSerialized) { Return (0x0F) }
    sta = b"\x14\x09_STA\x00\xa4\x0a\x0f"
    # ResourceTemplate for _CRS:
    #   Memory32Fixed takes a byte count, not the inclusive last offset.
    #   dodge /soc/ssusb@a600000 core_base covers 0x0A600000..0x0A6FFFFF.
    #   Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000000A5 }
    #   EndTag
    mem32 = struct.pack("<BHBII", 0x86, 9, 0x01, 0x0A600000, 0x00100000)
    irq_ext = struct.pack("<BHBB I", 0x89, 6, 0x09, 1, 0x000000A5)
    end_tag = b"\x79\x00"
    res_bytes = mem32 + irq_ext + end_tag
    buf_payload = bytes([0x0A, len(res_bytes)]) + res_bytes
    crs = b"\x08_CRS\x11" + aml_pkg_length(len(buf_payload)) + buf_payload

    dev_body = b"USB0" + hid + uid + cca + sta + crs
    return b"\x5b\x82" + aml_pkg_length(len(dev_body)) + dev_body


def build_tpl0_touch_aml() -> bytes:
    """Build AML Device (TPL0) for OnePlus 13 Synaptics S3910 (OP13T001) using TLMM bit-bang SPI."""
    # Name (_HID, "OP13T001")
    hid = b"\x08_HID\x0dOP13T001\x00"
    # Name (_UID, Zero)
    uid = b"\x08_UID\x00"
    # Method (_STA, 0, NotSerialized) { Return (0x0F) }
    sta = b"\x14\x09_STA\x00\xa4\x0a\x0f"
    # ResourceTemplate for _CRS:
    #   Memory32Fixed (ReadWrite, 0x0F130000, 0x00004000) -- TLMM GPIO 48..51 (MISO/MOSI/SCLK/CS)
    #   Memory32Fixed (ReadWrite, 0x0F1A1000, 0x00001000) -- TLMM GPIO 161 (RST)
    #   Memory32Fixed (ReadWrite, 0x0F1A2000, 0x00001000) -- TLMM GPIO 162 (IRQ)
    #   EndTag
    mem_spi = struct.pack("<BHBII", 0x86, 9, 0x01, 0x0F130000, 0x00004000)
    mem_rst = struct.pack("<BHBII", 0x86, 9, 0x01, 0x0F1A1000, 0x00001000)
    mem_irq = struct.pack("<BHBII", 0x86, 9, 0x01, 0x0F1A2000, 0x00001000)
    end_tag = b"\x79\x00"
    res_bytes = mem_spi + mem_rst + mem_irq + end_tag
    buf_payload = bytes([0x0A, len(res_bytes)]) + res_bytes
    crs = b"\x08_CRS\x11" + aml_pkg_length(len(buf_payload)) + buf_payload

    dev_body = b"TPL0" + hid + uid + sta + crs
    return b"\x5b\x82" + aml_pkg_length(len(dev_body)) + dev_body


# 1. DSDT.aml (based on Kailua DSDT_Minimal.aml with 8x ACPI0007 CPUs + USB0 + TPL0)
with open(KAILUA_DSDT, "rb") as f:
    kailua_dsdt = f.read()
# Kailua DSDT_Minimal has 36-byte header + Scope(\_SB_) starting at offset 36: 10 4d 13 5c 5f 53 42 5f ...
assert kailua_dsdt[36] == 0x10 and kailua_dsdt[39:44] == b"\\_SB_", "Unexpected Kailua DSDT layout"
sb_children = kailua_dsdt[44:] + build_usb0_xhci_aml() + build_tpl0_touch_aml()
sb_payload = b"\\_SB_" + sb_children
scope_sb = b"\x10" + aml_pkg_length(len(sb_payload)) + sb_payload
dsdt = make_header(b"DSDT", 36 + len(scope_sb), 2) + scope_sb
dsdt_bytes = fix_checksum(dsdt)
with open(os.path.join(OUT_DIR, "DSDT.aml"), "wb") as f:
    f.write(dsdt_bytes)
print(f"Generated DSDT.aml ({len(dsdt_bytes)} bytes, with SM8750 USB0 xHCI PNP0D10 @ 0x0A600000 IRQ 0xA5)")

# 2. FACP.aml (FADT rev 5 matching Kailua Windows ACPI, 276 bytes = 0x114)
fadt = bytearray(0x114)
fadt[0:36] = make_header(b"FACP", 0x114, 5)
fadt[0x2D] = 0x08  # PM Profile = Tablet
struct.pack_into("<I", fadt, 0x70, 0x00300000)  # HW_REDUCED_ACPI (bit 20) | LOW_POWER_S0_IDLE (bit 21)
struct.pack_into("<H", fadt, 0x81, 0x0001)      # ARM_BOOT_ARCH: PSCI_COMPLIANT=1, PSCI_USE_HVC=0 (SMC)
fadt[0x83] = 0x00  # FADT Minor Revision (matching Kailua)
fadt_bytes = fix_checksum(fadt)
with open(os.path.join(OUT_DIR, "FACP.aml"), "wb") as f:
    f.write(fadt_bytes)
print(f"Generated FACP.aml ({len(fadt_bytes)} bytes)")

# 3. GTDT.aml (rev 2, 96 bytes = 0x60, SM8750 ARMv8 Generic Timer GSIVs from DTB)
gtdt = bytearray(0x60)
gtdt[0:36] = make_header(b"GTDT", 0x60, 2)
struct.pack_into("<Q", gtdt, 0x24, 0xFFFFFFFFFFFFFFFF)  # CntControlBase (not memory-mapped)
struct.pack_into("<I", gtdt, 0x2C, 0)                   # Reserved
struct.pack_into("<II", gtdt, 0x30, 0x1D, 0x04)         # Secure EL1: GSIV 29, Always-On
struct.pack_into("<II", gtdt, 0x38, 0x1E, 0x04)         # Non-Secure EL1: GSIV 30, Always-On
struct.pack_into("<II", gtdt, 0x40, 0x1B, 0x04)         # Virtual: GSIV 27, Always-On
struct.pack_into("<II", gtdt, 0x48, 0x1A, 0x04)         # Non-Secure EL2: GSIV 26, Always-On
struct.pack_into("<Q", gtdt, 0x50, 0xFFFFFFFFFFFFFFFF)  # CntReadBase
struct.pack_into("<II", gtdt, 0x58, 0, 0)               # Platform Timer Count = 0, Offset = 0
gtdt_bytes = fix_checksum(gtdt)
with open(os.path.join(OUT_DIR, "GTDT.aml"), "wb") as f:
    f.write(gtdt_bytes)
print(f"Generated GTDT.aml ({len(gtdt_bytes)} bytes)")

# 4. APIC.aml (MADT rev 5: 8x GICC + GICD + GICR + GIC ITS from OnePlus 13 DTB)
# SM8750 Oryon 6+2 topology:
#   Cluster 0 (6 cores): MPIDR 0x0, 0x100, 0x200, 0x300, 0x400, 0x500 (Efficiency 0)
#   Cluster 1 (2 cores): MPIDR 0x10000, 0x10100                       (Efficiency 1)
cpus = [
    (0, 0x00000000, 0),
    (1, 0x00000100, 0),
    (2, 0x00000200, 0),
    (3, 0x00000300, 0),
    (4, 0x00000400, 0),
    (5, 0x00000500, 0),
    (6, 0x00010000, 1),
    (7, 0x00010100, 1),
]

subtables = bytearray()

# 8x GICC (Type 0x0B, Length 0x50 = 80 bytes) - All 8 Oryon cores enabled (6+2 clusters)
for uid, mpidr, eff in cpus:
    gicc = bytearray(0x50)
    gicc[0] = 0x0B  # Type = GICC
    gicc[1] = 0x50  # Length = 80
    struct.pack_into("<I", gicc, 0x04, uid)         # CPU Interface Number
    struct.pack_into("<I", gicc, 0x08, uid)         # ACPI Processor UID
    struct.pack_into("<I", gicc, 0x0C, 1)           # Flags = Enabled (all 8 cores)
    struct.pack_into("<I", gicc, 0x10, 0)           # Parking Protocol Version
    struct.pack_into("<I", gicc, 0x14, 0x17)        # Performance Interrupt GSIV = 23 (PPI 7)
    struct.pack_into("<Q", gicc, 0x18, 0)           # Parked Address
    struct.pack_into("<Q", gicc, 0x20, 0)           # Physical Base Address (0 for GICv3 sysreg)
    struct.pack_into("<Q", gicc, 0x28, 0)           # GICV
    struct.pack_into("<Q", gicc, 0x30, 0)           # GICH
    struct.pack_into("<I", gicc, 0x38, 0x19)        # VGIC Maintenance Interrupt GSIV = 25 (PPI 9)
    struct.pack_into("<Q", gicc, 0x3C, 0x16080000 + uid * 0x40000)  # GICR Base (stride 0x40000 from DTB)
    struct.pack_into("<Q", gicc, 0x44, mpidr)       # ARM MPIDR
    gicc[0x4C] = eff                                # Processor Power Efficiency Class
    subtables += gicc

# GICD (Type 0x0C, Length 0x18 = 24 bytes) - No GIC ITS (matching Kailua Windows ACPI)
gicd = bytearray(0x18)
gicd[0] = 0x0C
gicd[1] = 0x18
struct.pack_into("<I", gicd, 0x04, 0)           # GIC ID
struct.pack_into("<Q", gicd, 0x08, 0x16000000)  # Physical Base Address (from DTB)
struct.pack_into("<I", gicd, 0x10, 0)           # System Vector Base
gicd[0x14] = 0x03                               # GIC Version = 3
subtables += gicd

madt_len = 36 + 8 + len(subtables)
madt = make_header(b"APIC", madt_len, 5)
madt += struct.pack("<II", 0, 0)  # Local Interrupt Controller Address, Flags
madt += subtables
madt_bytes = fix_checksum(madt)
with open(os.path.join(OUT_DIR, "APIC.aml"), "wb") as f:
    f.write(madt_bytes)
print(f"Generated APIC.aml ({len(madt_bytes)} bytes)")

# 5. AcpiTables.inf
inf = """[Defines]
  INF_VERSION                    = 0x00010005
  BASE_NAME                      = AcpiTables
  FILE_GUID                      = 7E374E25-8E01-4FEE-87F2-390C23C606CD
  MODULE_TYPE                    = USER_DEFINED
  VERSION_STRING                 = 1.0

[Binaries]
  ASL|DSDT.aml
  ASL|APIC.aml
  ASL|FACP.aml
  ASL|GTDT.aml
"""
with open(os.path.join(OUT_DIR, "AcpiTables.inf"), "w", encoding="utf-8") as f:
    f.write(inf)
print("Generated AcpiTables.inf")

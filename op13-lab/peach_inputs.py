"""Read only the expected local Peach resources. No ADB use during build."""
from pathlib import Path
import hashlib
from wifi_catalog import PROFILES

ROOT = Path(__file__).resolve().parent
STOCK_TAGS = frozenset(t for t,row in PROFILES.items() if row.stock)
# Hashes of the seven files on the PJZ110 used in the controlled test.
# No binaries or device-specific WLAN identity data belong in this tree.
STOCK = {
    "amss20.bin": "f89a5348a4076d4db062eb335ac97b5fb028397bd3d21c96a837fb138503d84e",
    "aux_ucode20.elf": "5360d1b26c3b2458f3df30a0c690a17bc0f4b6952f36b805810061ff9be7995b",
    "bdwlan.elf": "e77011975b55170ae3496e72b33097b091c228ecac38d27872331f74e4dfcb84",
    "phy_ucode20.elf": "fbe4ea920c38454b12d612f7c16e68a572a714aeca60d65c994abe1b516b24ba",
    "qdss_trace_config_v2.cfg": "17a855ff76656f3f8ea2571e2523a52a20d0ce036f42bd5728dcae49425ad889",
    "regdb.bin": "5b0f1c65cd9f7580a71913c8c21a746625924c66da1e9aaf7c095d3b659ec5e5",
    "tmel_peach_20.elf": "4814d33de80088dc3d79e8a08a3afabf193d33b0666a9d062fc4722546267774",
}

def firmware_bytes(tag, name, base, private=None):
    leaf = Path(name).name
    if leaf not in STOCK or name != "peach/"+leaf:
        raise ValueError("Unexpected Peach input")
    path = Path(base)/name
    if tag in STOCK_TAGS and leaf in ("bdwlan.elf", "regdb.bin"):
        path = (Path(private) if private else ROOT/"out"/"pjz110-local")/name
    data = path.read_bytes()
    if tag in STOCK_TAGS and hashlib.sha256(data).hexdigest() != STOCK[leaf]:
        raise ValueError(f"{tag} PJZ110 firmware mismatch: {leaf}")
    return data

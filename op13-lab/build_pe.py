"""Make a separate, locally verified OP13 PE image. Never runs adb or fastboot."""
import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import wifi_release as release

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
WIM = ROOT / "winpe-esp" / "sources" / "boot.wim"
BASE = ROOT / "winpe_hybridswap.img"
WIMLIB = ROOT / "downloads" / "wimlib" / "wimlib-imagex.exe"
AIDA = ROOT / "downloads" / "aida64-verify"
APP = release.APP
sys.path.insert(0,str(HERE/"usb-c"))
import transfer
SECTOR = 4096
FAT_SECTORS = 256
DATA = 544 * SECTOR
LAST = 262144 - 544 + 1


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def check(ok, message):
    if not ok:
        raise ValueError(message)


def verify_embedded_wim(image, expected):
    """Independently re-read the finished FAT image without another 1 GiB file."""
    with subprocess.Popen(["7z","e",str(image),r"sources\boot.wim","-so","-bsp0"],
                          stdout=subprocess.PIPE, stdin=subprocess.DEVNULL) as proc:
        actual=hashlib.file_digest(proc.stdout,"sha256").hexdigest()
        check(proc.wait()==0,"7-Zip failed to read embedded WIM")
    check(actual==expected,"WIM read-back mismatch")


def replace_wim(target, updated, original=WIM):
    """Only accepts this kit's 4 KiB FAT32 layout and a contiguous last boot.wim."""
    check(target != BASE and target.stat().st_size == 1024**3, "Unexpected output file")
    with target.open("r+b") as f, updated.open("rb") as source:
        def read(offset, count):
            f.seek(offset)
            return f.read(count)

        def put(offset, data):
            f.seek(offset)
            f.write(data)

        def pos(cluster):
            return DATA + SECTOR * (cluster - 2)

        def lookup(cluster, name):
            entries = read(pos(cluster), SECTOR)
            for i in range(0, SECTOR, 32):
                entry = entries[i:i+32]
                if entry[:11].upper() == name:
                    hi, lo, n = struct.unpack_from("<H4xHI", entry, 20)
                    return pos(cluster)+i, (hi << 16) | lo, n
            raise ValueError("Missing directory entry " + str(name))

        boot = read(0, SECTOR)
        check(struct.unpack_from("<HBHB", boot, 11) == (4096, 1, 32, 2) and
              struct.unpack_from("<III", boot, 32) == (262144, 256, 0) and
              struct.unpack_from("<IHH", boot, 44) == (2, 1, 6), "Unexpected FAT32 geometry")
        raw = read(32*SECTOR, SECTOR*FAT_SECTORS)
        check(raw == read((32+FAT_SECTORS)*SECTOR, len(raw)), "FAT copies disagree")
        fat = list(struct.unpack("<262144I", raw))
        _, directory, _ = lookup(2, b"SOURCES    ")
        entry, head, old_bytes = lookup(directory, b"BOOT    WIM")
        check(2 <= head <= LAST and old_bytes == original.stat().st_size, "Wrong base WIM")
        old_count = (old_bytes+SECTOR-1)//SECTOR
        old_end = head+old_count-1
        n = updated.stat().st_size
        new_end = head+(n+SECTOR-1)//SECTOR-1
        check(old_end <= new_end < LAST and fat[old_end] >= 0x0ffffff8, "Insufficient space")
        check(all(fat[c] == c+1 for c in range(head,old_end)), "WIM fragmented")
        check(all(fat[c] == 0 for c in range(old_end+1,new_end+1)), "Other files after WIM")
        f.seek(pos(head))
        with original.open("rb") as base:
            while chunk := base.read(4*1024*1024):
                check(f.read(len(chunk)) == chunk, "Base image and unpacked WIM differ")
        for c in range(old_end, new_end):
            fat[c] = c+1
        fat[new_end] = 0x0fffffff
        free = fat[2:LAST+1].count(0)
        raw = struct.pack("<262144I", *fat)
        for copy in (32, 32+FAT_SECTORS):
            put(copy*SECTOR, raw)
        for sector in (1, 7):
            check(read(sector*SECTOR, 4) == b"RRaA", "FSInfo signature mismatch")
            put(sector*SECTOR+488, struct.pack("<II", free, new_end+1))
        put(entry+28, struct.pack("<I", n))
        f.seek(pos(head))
        shutil.copyfileobj(source, f, 4*1024*1024)
        f.write(bytes((-n) % SECTOR))
        f.flush()
        check(f.tell() == pos(new_end+1), "Invalid final write offset")
        print(f"boot.wim: {n} bytes, free: {free*SECTOR//1024**2} MiB", flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--name", default="pe-offline-05")
    parser.add_argument("--from-01", action="store_true", help="Start from the verified local PE 01 WIM")
    parser.add_argument("--aida64", action="store_true", help="Include local portable trial for the user's own device")
    parser.add_argument("--wifi-bench", action="store_true", help="Dedicated hands-free cable test in a new RAM PE copy")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--usb-c11",action="store_true",help="Collect phone-side session milestones in a Wi-Fi bench")
    mode.add_argument("--usb-c10",action="store_true",help="Use C10 in a dedicated Wi-Fi bench only")
    mode.add_argument("--usb-retry",action="store_true",help="Use the C9 session retry in an isolated Wi-Fi bench only")
    opt = parser.parse_args()
    if (opt.usb_retry or opt.usb_c10 or opt.usb_c11) and not opt.wifi_bench:
        parser.error("The selected USB test requires --wifi-bench")
    if opt.wifi_bench and (not opt.from_01 or not opt.name.startswith("pe-bench-")):
        parser.error("Use --from-01 --name pe-bench-<tag> for the isolated test")
    if not opt.name.replace("-", "").isalnum():
        parser.error("Invalid output name")
    release.verify_release()
    usb=transfer.PACKAGE
    usb_hash=transfer.SHA
    usb_tag="C8"
    if opt.usb_retry:
        usb_tag="C9"
        usb=HERE/"out"/usb_tag/"C9.exe"
        usb_hash="03a49e0c7d046b8d5ea302bc85a91eaca742e825e4dabe50ce13811d89ca17cc"
    elif opt.usb_c10:
        usb_tag="C10"
        usb=HERE/"out"/usb_tag/"C10.exe"
        usb_hash="4d3466290540aaebf1de2f05903aa6930e2e9463695731093a418941786258c8"
    elif opt.usb_c11:
        usb_tag="C11"
        usb=HERE/"out"/usb_tag/"C11.exe"
        usb_hash="804f7a57e76b56b1bc506fcffe90461f2ed54fd3aa3d76c9ed27de7377f4dd1b"
    if release.PROFILE.display250 and opt.wifi_bench:
        check(opt.usb_c11, "Scaled bench requires the DPI-reporting C11 client")
        usb=HERE/"out"/"display250"/"C11"/"C11.exe"
        usb_hash="3c1d42e96fdec502c77eeb7aa774699e7e4758966f4bded7c1cfbea5823aeac1"
    usb_name=f"USB-{usb_tag}.exe"
    check(transfer.digest(usb)==usb_hash,"USB-C app checksum mismatch")
    original=WIM
    if opt.from_01:
        check(not opt.aida64,"PE 01 already includes the existing AIDA64 files")
        original=HERE/"out"/"pe-offline-01"/"boot.wim"
        check(digest(original)=="0f5587620853f545fba89c1d217e24740cbf36ae650b2def03076bfe362d93c7",
              "Wrong local WIM for PE 01")
    out = HERE / "out" / opt.name
    out.mkdir(parents=True, exist_ok=False)
    dest = out / "boot.wim"
    selected = out / "winpe-op13-offline.img"
    staging = out / "working.img"
    print("Making a separate WIM...",flush=True)
    shutil.copyfile(original, dest)
    shutil.copyfile(usb,out/usb_name)
    check(digest(out/usb_name)==usb_hash,"USB-C staging mismatch")
    def cmd(name, content):
        (out/name).write_bytes(("@echo off\n"+content.strip()+"\n").replace("\n","\r\n").encode("ascii"))
    cmd("StartOp13Wifi.cmd",r'''
if /i not "%SystemRoot%"=="X:\Windows" exit /b 1
start "" "X:\Op13Lab\OP13-WiFi.exe"
''')
    cmd("OP13-USB.cmd",r'''
if /i not "%SystemRoot%"=="X:\Windows" exit /b 1
echo [OP13] Refreshing USB devices - no storage changes.
pnputil /scan-devices
echo === Host controller ===
pnputil /enum-devices /connected /deviceid "ACPI\PNP0D10"
echo === USB devices ===
pnputil /enum-devices /connected /bus USB > X:\OP13-USB.txt
type X:\OP13-USB.txt
echo === Disks ===
pnputil /enum-devices /connected /class DiskDrive
echo === USB problems ===
pnputil /enum-devices /connected /bus USB /problem
echo Details: X:\OP13-USB.txt
pause
''')
    commands = [] if opt.from_01 else [
        r"delete \Users\Default\Desktop\StartOp13Wifi.cmd",
        r"delete \Users\Default\Desktop\LanRun.cmd",
    ]
    commands += [
        rf"add ..\{release.TAG}\arm64\OP13-WiFi.exe \Users\Default\Desktop\OP13-WiFi.exe",
        rf"add ..\{release.TAG}\arm64\OP13-WiFi.exe \Op13Lab\OP13-WiFi.exe",
        rf"add ..\{release.TAG}\arm64\101.bin \Op13Wifi\PianoWcn7860.sys",
        rf"add {usb_name} \Users\Default\Desktop\{usb_name}",
        r"add StartOp13Wifi.cmd \Op13Wifi\StartOp13Wifi.cmd",
        r"add OP13-USB.cmd \Users\Default\Desktop\OP13-USB.cmd",
    ]
    extract = {r"\Users\Default\Desktop\OP13-WiFi.exe": APP,
               rf"\Users\Default\Desktop\{usb_name}": usb,
               r"\Op13Wifi\StartOp13Wifi.cmd": out/"StartOp13Wifi.cmd",
               r"\Op13Wifi\PianoWcn7860.sys": APP.parent/"101.bin",
               r"\Users\Default\Desktop\OP13-USB.cmd":out/"OP13-USB.cmd"}
    if opt.aida64:
        check(digest(ROOT/"downloads"/"aida64extreme850.zip") ==
              "b6eeb4c7858d134d57ef2d1c203386371349b88f48cd82fb1d0ed97b6be72013", "Unexpected AIDA64 ZIP")
        cmd("AIDA64.cmd", r'''
if /i not "%SystemRoot%"=="X:\Windows" exit /b 1
cd /d X:\AIDA64
start "" /wait "X:\AIDA64\aida64.exe"
if errorlevel 1 (
    echo This x64 app requires Windows ARM64 x64 emulation.
    echo PE returned an error. Try X:\Program Files\Tools\cpuz.exe
    pause
)
''')
        commands.extend([r"add ..\..\..\downloads\aida64-verify \AIDA64",
                         r"add AIDA64.cmd \Users\Default\Desktop\AIDA64.cmd"])
        extract[r"\AIDA64\aida64.exe"]=AIDA/"aida64.exe"
    def run(*args, **kw):
        p=subprocess.run(args, cwd=out, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **kw)
        if p.returncode:
            print(p.stdout[-2100:].decode(errors="replace"))
            p.check_returncode()
        return p.stdout

    if release.PROFILE.rescan:
        check(opt.wifi_bench and opt.usb_c11 and opt.from_01, "Use the matching touch + Wi-Fi bench")
        from pe_touch import stage as stage_touch
        changes,touch_expected=stage_touch(out,original,WIMLIB)
        commands.extend(changes)
        extract.update(touch_expected)
    if release.PROFILE.station:
        check(opt.wifi_bench and opt.usb_c11 and opt.from_01, "Station is limited to the private PE 01 bench")
        from station_package import stage as stage_network
        additions,expected=stage_network(out)
        commands.extend(additions)
        extract.update(expected)
    if release.PROFILE.display250:
        check(opt.from_01, "Display settings require the checked PE 01")
        from pe_display import display_files
        changes,display_expected=display_files(out,original,WIMLIB)
        commands.extend(changes)
        extract.update(display_expected)
    if opt.wifi_bench:
        from wifi_bench import smoke_files
        additions,expected=smoke_files(out,original,WIMLIB,release,usb_tag,usb,usb_hash)
        commands.extend(additions)
        extract.update(expected)
    actions=("\r\n".join(commands)+"\r\n").encode("ascii")
    (out/"update.txt").write_bytes(actions)
    run(WIMLIB,"update","boot.wim","1","--threads=6","--no-acls",input=actions)
    print("Verifying WIM and embedded files...",flush=True)
    run(WIMLIB,"verify","boot.wim")
    verify=out/"verify"
    verify.mkdir()
    run(WIMLIB,"extract","boot.wim","1",*extract.keys(),"--dest-dir=verify","--no-acls","--no-attributes")
    for src,source_file in extract.items():
        check(digest(verify/Path(src).name)==digest(source_file),f"Mismatch: {src}")
    run(WIMLIB,"extract","boot.wim","1",r"\Op13Lab\OP13-WiFi.exe","--dest-dir=internal",
        "--no-acls","--no-attributes")
    check(digest(out/"internal"/APP.name)==release.APP_HASH,"Internal app mismatch")
    check(digest(verify/usb_name)==usb_hash and digest(verify/APP.name)==release.APP_HASH and
          digest(verify/"PianoWcn7860.sys")==release.DRIVER_HASH,"Version mismatch")
    if release.PROFILE.display250:
        from pe_display import Offline
        registry=Offline()
        for path in display_expected:
            registry.verify(verify/Path(path).name)
        print("Verified the final WIM: both desktop profiles set to 250%",flush=True)
    print("Updating a local image copy...",flush=True)
    shutil.copyfile(BASE,staging)
    replace_wim(staging,dest)
    run("7z","t","working.img")
    wim_digest=digest(dest)
    verify_embedded_wim(staging,wim_digest)
    checksum=digest(staging)
    staging.rename(selected)
    (out/"SHA256SUMS.txt").write_text(f"{checksum}  {selected.name}\n{wim_digest}  {dest.name}\n",encoding="ascii")
    print("Verified:",selected.name,checksum)

if __name__=="__main__":
    if sys.version_info < (3,11): sys.exit("Python 3.11+ required")
    main()


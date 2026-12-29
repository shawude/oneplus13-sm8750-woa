"""Build a self-contained ARM64 WinPE Wi-Fi test app, plus a hardware-free host test."""
from pathlib import Path
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import wifi_release as rel
from peach_inputs import firmware_bytes
import pefile

ROOT = Path(__file__).resolve().parent
LAN = ROOT.parent / "lan-debug"
LLVM = Path(os.environ.get("LLVM_BIN", r"C:\Program Files\LLVM\bin"))
SDK = Path(os.environ.get("WINSDK_ROOT", r"C:\Program Files (x86)\Windows Kits\10"))
VER = os.environ.get("WDK_VERSION", "10.0.26100.0")
VC = sorted((Path(os.environ["ProgramFiles"]) / "Microsoft Visual Studio").glob(
    "*/*/VC/Tools/MSVC/*/include"))[-1]
FILES = ["PianoWcn7860.sys", "peach/amss20.bin", "peach/aux_ucode20.elf",
         "peach/bdwlan.elf", "peach/phy_ucode20.elf", "peach/qdss_trace_config_v2.cfg",
         "peach/regdb.bin", "peach/tmel_peach_20.elf"]


def run(*args, cwd):
    subprocess.run(args, cwd=cwd, check=True)


def build(arch, source, tag=""):
    out = ROOT / "out" / tag / arch
    out.mkdir(parents=True, exist_ok=True)
    definitions, records = [], []
    for number, name in enumerate(FILES, 101):
        data = source.read_bytes() if number == 101 else firmware_bytes(tag, name, LAN)
        digest = hashlib.sha256(data).hexdigest()
        if number == 101:
            offset = int.from_bytes(data[60:64], "little")
            assert data[offset:offset+6] == b"PE\0\0\x64\xaa"
            assert int.from_bytes(data[offset+168:offset+172], "little") > 0, "unsigned .sys"
            driver_hash = digest
        (out / f"{number}.bin").write_bytes(data)
        definitions.append(f'{number} RCDATA "{number}.bin"')
        dest = "X:/Windows/System32/drivers/" + name
        records.append('{%d,L"%s",%d,{%s}},' % (
            number, dest.replace("/", "\\\\"), len(data),
            ",".join("0x" + digest[i:i+2] for i in range(0, 64, 2))))
    (out / "payload.rc").write_text("\n".join(definitions) + "\n", encoding="ascii")
    (out / "payload.h").write_text(
        '#define DRIVER_HASH "' + driver_hash + '"\n#define DRIVER_ID L"' + driver_hash[:8] +
        '"\n#define LAB_TAG L"' + (tag or "PE") + '"\n#define LAB_NAME "' + (tag or "PE") +
        '"\nstatic const Entry payload[] = {\n' + "\n".join(records) + "\n};\n", encoding="ascii")
    run(LLVM / "llvm-rc.exe", "/FO", "payload.res", "payload.rc", cwd=out)
    triple = "aarch64" if arch == "arm64" else "x86_64"
    opts = ["-DOP13_TEST"] if arch == "x64" else []
    netlibs=[]
    if tag==rel.TAG and rel.PROFILE.rescan:
        opts+=["-DOP13_RESCAN=1"]
    if tag==rel.TAG and rel.PROFILE.station:
        from station_package import write_header
        write_header(out)
        opts+=["-DOP13_STATION=1","-DNTDDI_VERSION=0x0A00000C"]
        netlibs=["setupapi.lib","newdev.lib","cfgmgr32.lib","iphlpapi.lib"]
    if tag==rel.TAG and rel.PROFILE.display250:
        opts+=["-DOP13_DISPLAY250=1"]
        if rel.PROFILE.nearby:
            opts+=["-DOP13_NEARBY=1"]
    inc = SDK / "Include" / VER
    for d in (out, VC, inc / "ucrt", inc / "shared", inc / "um"):
        opts += ["-isystem", d]
    run(LLVM / "clang++.exe", "--target=" + triple + "-pc-windows-msvc", "-std=c++17",
        "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-fno-rtti",
        "-fno-exceptions", "-fno-threadsafe-statics", "-Wall", "-DUNICODE", "-D_UNICODE",
        "-D_WIN32_WINNT=0x0A00", *opts, "-c", ROOT / "Op13Lab.cpp", "-o", "lab.obj", cwd=out)
    file = "OP13-WiFi.exe" if arch == "arm64" else "host-test.exe"
    # Match PE 01's LZX chunk boundaries for the 7 MB of unchanged firmware.
    # This keeps the optional in-memory update small enough for dodge's 3 MB FD.
    pad=0
    for attempt in range(3):
        extra = []
        if pad:
            (out/"pad.c").write_text('#pragma section(".rdata$op13",read)\n'
                f'__declspec(allocate(".rdata$op13")) const unsigned char op13_firmware_pad[{pad}]={{0}};\n',
                encoding="ascii")
            run(LLVM/"clang.exe","--target=aarch64-pc-windows-msvc","-ffreestanding","-c","pad.c",
                "-o","pad.obj",cwd=out)
            extra=["/include:op13_firmware_pad","pad.obj"]
        run(LLVM / "lld-link.exe", "/nodefaultlib", "/entry:entry", "/subsystem:windows,6.02",
            "/machine:" + arch, "/timestamp:0", "/dynamicbase", "/nxcompat", "/opt:ref", "/opt:icf",
            "/libpath:" + str(SDK / "Lib" / VER / "um" / arch), "lab.obj", "payload.res", *extra,
            "kernel32.lib", "user32.lib", "gdi32.lib", "advapi32.lib", "winhttp.lib",
            "bcrypt.lib", *netlibs, "/out:" + file, cwd=out)
        if arch!="arm64" or tag!=rel.TAG:
            break
        with pefile.PE(str(out/file)) as pe:
            entry=next(r for group in pe.DIRECTORY_ENTRY_RESOURCE.entries if group.id==10
                       for r in group.directory.entries if r.id==102)
            pos=pe.get_offset_from_rva(entry.directory.entries[0].data.struct.OffsetToData)
        delta=(703280-pos)%32768
        if not delta:
            print("Aligned firmware resource",pos,"padding",pad)
            break
        if delta%512:
            raise ValueError("Firmware could not align to PE 01 LZX chunk with file alignment")
        pad=(pad+delta)%32768
    else:
        raise ValueError("Firmware chunk alignment did not converge")
    print(file, (out / file).stat().st_size, "SHA256", hashlib.sha256((out / file).read_bytes()).hexdigest())
    if arch == "x64":
        shutil.copyfile(LAN / "reports" / "20261208-153201-three-point.bin", out / "sample.bin")
        for sample, name in (("20261214-011005-864546.bin","partial.bin"),
                             ("20261214-011519-484440.bin","complete.bin")):
            shutil.copyfile(LAN / "reports" / sample, out / name)
        subprocess.run([out / file], cwd=out, timeout=15, check=True)
        print("PASS: resource checks, report parser, offline storage, PE guard")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--driver", type=Path, default=rel.DRIVER)
    p.add_argument("--tag", default=rel.TAG)
    args = p.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,20}", args.tag):
        p.error("Invalid output tag")
    if args.tag==rel.TAG and rel.sha(args.driver)!=rel.DRIVER_HASH:
        p.error(f"{rel.TAG} requires the checked ARM64 driver")
    if (ROOT/"out"/args.tag/"source").exists() or args.tag in ("Q1","Q2","Q3","Q4","Q4R","lab2"):
        p.error("Archived version, use a new tag")
    build("x64", args.driver, args.tag)
    build("arm64", args.driver, args.tag)

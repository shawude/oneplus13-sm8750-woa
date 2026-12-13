"""Build a self-contained ARM64 WinPE Wi-Fi test app, plus a hardware-free host test."""
from pathlib import Path
import argparse
import hashlib
import os
import re
import shutil
import subprocess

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
        f = source if number == 101 else LAN / name
        data = f.read_bytes()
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
        '"\n#define LAB_TAG L"' + (tag or "PE") +
        '"\nstatic const Entry payload[] = {\n' + "\n".join(records) + "\n};\n", encoding="ascii")
    run(LLVM / "llvm-rc.exe", "/FO", "payload.res", "payload.rc", cwd=out)
    triple = "aarch64" if arch == "arm64" else "x86_64"
    opts = ["-DOP13_TEST"] if arch == "x64" else []
    inc = SDK / "Include" / VER
    for d in (out, VC, inc / "ucrt", inc / "shared", inc / "um"):
        opts += ["-isystem", d]
    run(LLVM / "clang++.exe", "--target=" + triple + "-pc-windows-msvc", "-std=c++17",
        "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-fno-rtti",
        "-fno-exceptions", "-fno-threadsafe-statics", "-Wall", "-DUNICODE", "-D_UNICODE",
        "-D_WIN32_WINNT=0x0A00", *opts, "-c", ROOT / "Op13Lab.cpp", "-o", "lab.obj", cwd=out)
    file = "OP13-WiFi.exe" if arch == "arm64" else "host-test.exe"
    run(LLVM / "lld-link.exe", "/nodefaultlib", "/entry:entry", "/subsystem:windows,6.02",
        "/machine:" + arch, "/dynamicbase", "/nxcompat", "/opt:ref", "/opt:icf",
        "/libpath:" + str(SDK / "Lib" / VER / "um" / arch), "lab.obj", "payload.res",
        "kernel32.lib", "user32.lib", "gdi32.lib", "advapi32.lib", "winhttp.lib",
        "bcrypt.lib", "/out:" + file, cwd=out)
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
    p.add_argument("--driver", type=Path, default=LAN / FILES[0])
    p.add_argument("--tag", default="lab2")
    args = p.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,20}", args.tag):
        p.error("Invalid output tag")
    build("x64", args.driver, args.tag)
    build("arm64", args.driver, args.tag)

"""Build the OnePlus 13 WinPE ARM64 driver from out_win, without deploying it.

Use Python 3.9+, LLVM, MSVC and the ARM64 WDK. No prebuilt objects are reused.
Each build goes in its own out/<tag>. Signing is opt-in using a local test cert.
"""
import argparse
import concurrent.futures
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import lab_profiles

BASE = Path(__file__).resolve().parent
ATH = BASE / "Ath12kWifi"
WIN = ATH / "out_win"
LLVM = Path(os.environ.get("LLVM_BIN", r"C:\Program Files\LLVM\bin"))
KIT = Path(os.environ.get("WINSDK_ROOT", r"C:\Program Files (x86)\Windows Kits\10"))
VER = os.environ.get("WDK_VERSION", "10.0.26100.0")
KM = Path(os.environ.get("WDK_ARM64", BASE.parents[1] / "downloads" / "wdk-arm64" /
                         "c" / "Lib" / VER / "km" / "arm64"))
FLAGS = ["--target=aarch64-pc-windows-msvc", "-ffreestanding", "-fno-stack-protector",
         "-mno-stack-arg-probe", "-mgeneral-regs-only", "-mstrict-align", "-O2", "-c"]
BOARD = ["PianoWcn7860.cpp", "WifiBringup.cpp", "seh_wrap.c", "Sm8750Rpmh.c",
         "Sm8750AossQmp.c", "WifiPmic.c", "WifiDma.c", "PianoWcnNdis.cpp", "klibc.c"]


def run(*cmd):
    return subprocess.check_output(cmd, cwd=BASE, text=True, errors="replace").strip()


def sources():
    for row in (ATH / "tools" / "sources.txt").read_text(encoding="utf-8").splitlines():
        row = row.strip()
        if not row or row.startswith("#"):
            continue
        if row.startswith("ath12k:"):
            f = WIN / "ath12k-src" / row.split(":", 1)[1]
            prefix = "w7" if f.parent.name == "wifi7" else "ath"
        elif row.startswith("mhi:"):
            f, prefix = WIN / "mhi-src" / row[4:], "mhi"
        else:
            f = ATH / row
            prefix = {"src": "src", "shim": "shim", "deps": "qcom"}[row.split("/")[0]]
        yield f, prefix + "_" + f.stem


def linker():
    if os.environ.get("MSVC_LINK"):
        return Path(os.environ["MSVC_LINK"])
    vs = Path(os.environ["ProgramFiles"]) / "Microsoft Visual Studio"
    found = sorted(vs.glob("*/*/VC/Tools/MSVC/*/bin/Hostx64/x64/link.exe"))
    if not found:
        raise SystemExit("Set MSVC_LINK to the full path of Microsoft's x64 link.exe")
    return found[-1]


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", choices=lab_profiles.PROFILES, default="baseline",
                        help="Only edit generated copies in out/<tag>. Baseline matches original sources.")
    parser.add_argument("--tag", default=datetime.datetime.now().strftime("%Y%m%d-%H%M%S"))
    parser.add_argument("--test-cert", help="SHA1 thumbprint of installed test signing cert")
    parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 1, 8))
    args = parser.parse_args()
    if not re.fullmatch(r"[a-zA-Z0-9_-]{1,64}", args.tag):
        parser.error("Use only letters, numbers, underscores and hyphens in the tag")
    if args.test_cert and not re.fullmatch("[0-9a-fA-F]{40}", args.test_cert):
        parser.error("Expected a 40-digit SHA1 thumbprint")
    link = linker()
    clang = LLVM / "clang.exe"
    resource = Path(run(clang, "-print-resource-dir")) / "include"
    includes = [ATH / "shim" / "include", ATH / "include", WIN / "pinned", ATH / "src",
                WIN / "ath12k-src", WIN / "ath12k-src" / "wifi7", WIN / "mhi-src", WIN]
    linux = [*FLAGS, "-nostdinc", "-isystem", ATH / "shim" / "libc", "-isystem", resource,
             "-std=gnu11", "-g0", "-DCONFIG_ATH12K_DEBUG", "-include", "lx_pci.h"]
    for inc in includes:
        linux.extend(["-I", inc])
    items = list(sources())
    assert len(set(name for _, name in items)) == len(items), "Duplicate object name"
    if sha256(BASE / "nw_abi.h") != sha256(ATH / "include" / "nw_abi.h"):
        sys.exit("Board and transport nw_abi.h differ")
    for path in [link, KM / "ntoskrnl.lib", KM / "hal.lib", *(f for f, _ in items)]:
        if not path.is_file():
            sys.exit(f"Missing input: {path}")
    out = BASE / "out" / args.tag
    out.mkdir(parents=True, exist_ok=False)
    edits = lab_profiles.stage(BASE, out, args.profile)
    print(f"Building {len(items)} transport and {len(BOARD)} board objects: {out}", flush=True)

    def compile_one(job):
        f, name, opts = job
        obj = out / (name + ".obj")
        cc = LLVM / ("clang++.exe" if f.suffix == ".cpp" else "clang.exe")
        proc = subprocess.run([cc, *opts, f, "-o", obj], cwd=BASE, capture_output=True)
        if proc.stderr:
            (out / (name + ".log")).write_bytes(proc.stderr)
        if proc.returncode:
            print(proc.stderr.decode("utf-8", "replace")[-2000:], file=sys.stderr)
            proc.check_returncode()
        return obj

    jobs = [(edits.get(f, f), name, linux) for f, name in items]
    for entry in BOARD:
        f = BASE / entry
        flags = [*FLAGS, "-I", BASE, "-I", ATH / "include"]
        if args.profile in ("polled","ordered","paired","windowed","credit","scanfill","modeack","wrppage","scanrings","scanfull","compact","postlast","pjzstock","ce2room","ringack","eachring","supply","reverse","destfirst","primed","macorder","upper5","fwreturn","dualrx","primary","plainrx","twopool","singlemac","nearby","station","rescan","discover"):
            flags += ["-DOP13_RX_POLL=1"]
        if f.suffix == ".cpp":
            flags += ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics"]
        if f.name == "seh_wrap.c":
            flags += ["-fms-extensions"]
        jobs.append((edits.get(f, f), f.stem, flags))
    if args.profile in ("station","rescan","discover"):
        from Op13Net import wdk
        jobs.append((BASE / "Op13Net/RadioPort.c","RadioPort",wdk.flags()))
    if not set(edits.values()).issubset({job[0] for job in jobs}):
        sys.exit("Unexpected generated file outside the compile list")
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        objs = list(pool.map(compile_one, jobs))
    lib = out / "libath12k.lib"
    run(LLVM / "llvm-ar.exe", "rcs", lib, *sorted(objs[:len(items)]))
    run(LLVM / "llvm-dlltool.exe", "-m", "arm64", "-d", BASE / "ndis.def", "-l", out / "ndis.lib")
    image = out / "PianoWcn7860.sys"
    print(run(link, "/nologo", "/machine:arm64", "/driver", "/subsystem:native,10.0",
              "/integritycheck", "/nodefaultlib", "/release", "/entry:DriverEntry",
              f"/map:{image.with_suffix('.map')}", f"/out:{image}", *objs[len(items):],
              lib, KM / "ntoskrnl.lib", KM / "hal.lib", out / "ndis.lib"))
    if args.test_cert:
        print(run(KIT / "bin" / VER / "x64" / "signtool.exe", "sign", "/fd", "SHA256",
                  "/sha1", args.test_cert, image))
    data = image.read_bytes()
    pe = int.from_bytes(data[60:64], "little")
    if data[pe:pe+6] != b"PE\0\0\x64\xaa" or data[pe+92:pe+94] != b"\x01\x00":
        sys.exit("Not an ARM64 native PE image")
    manifest = {"name": image.name, "sha256": sha256(image), "bytes": image.stat().st_size,
                "profile": args.profile,
                "original_sha256": {str(f.relative_to(BASE)): sha256(f) for f in edits},
                "build_tools_sha256": {name: sha256(BASE / name) for name in ["build_win.py", "lab_profiles.py"]},
                "test_signed": bool(args.test_cert), "clang": run(clang, "--version").splitlines()[0],
                "wdk": VER, "link": str(link),
                "board_dma_header_sha256": sha256(BASE / "WifiDma.h"),
                "source_sha256": {str(f.relative_to(BASE)): sha256(f) for f, _, _ in jobs}}
    (out / "build.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"{image} ({len(data)} bytes) SHA256 {manifest['sha256']}")


if __name__ == "__main__":
    main()

"""Build LinkPnp.h against simulated CM calls and run only the isolated x64 model."""
from pathlib import Path
import subprocess as sp
import tempfile

import pefile
import build_link as b


def main():
    source = (b.SRC / "Link.cpp").read_text("utf-8")
    helpers = [source[source.index("static bool " + name + "("):
                      source.index("static bool " + end + "(")]
               for name, end in (("match", "prefix"), ("starts", "exists"))]
    with tempfile.TemporaryDirectory(dir=b.OUT, prefix="link-pnp-") as tmp:
        directory = Path(tmp)
        (directory / "pnp_helpers.inl").write_text("\n".join(helpers), "utf-8")
        inc = b.WIN / "Include" / b.VER
        opts = ["-std=c++17", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
                "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-DUNICODE",
                "-D_UNICODE", "-D_WIN32_WINNT=0x0A00", "-Wall", "-Werror", "-Wframe-larger-than=2048"]
        for path in (directory, b.VC, inc / "ucrt", inc / "um", inc / "shared"):
            opts += ["-isystem", path]
        for target, machine in (("aarch64", "arm64"), ("x86_64", "x64")):
            sp.run([b.CLANG / "clang++.exe", "--target=" + target + "-pc-windows-msvc",
                    *opts, "-c", b.SRC / "test_pnp.cpp", "-o", "model.obj"], cwd=tmp, check=True)
            exe = directory / (machine + ".exe")
            sp.run([b.CLANG / "lld-link.exe", "/entry:entry", "/nodefaultlib", "/opt:ref",
                    "/subsystem:console", "/machine:" + machine, "/out:" + str(exe),
                    "/libpath:" + str(b.WIN / "Lib" / b.VER / "um" / machine),
                    "model.obj", "kernel32.lib"], cwd=tmp, check=True)
            with pefile.PE(str(exe)) as pe:
                imports = {(dll.dll.lower(), sym.name) for dll in pe.DIRECTORY_ENTRY_IMPORT
                           for sym in dll.imports}
            allowed = {(b"kernel32.dll", fn) for fn in
                       (b"ExitProcess", b"lstrcmpiW", b"lstrcmpW", b"lstrlenW")}
            b.require(imports <= allowed, f"Unexpected imports {imports - allowed}")
            if machine == "x64":
                code = sp.run([exe], cwd=tmp, timeout=5).returncode
                b.require(code == 0, f"PnP model failed at test_pnp.cpp:{code}")
        print("PASS PnP: CM simulation, matching, status, malformed IDs, query errors,"
              " ARM64/x64 builds without device APIs")


if __name__ == "__main__":
    main()

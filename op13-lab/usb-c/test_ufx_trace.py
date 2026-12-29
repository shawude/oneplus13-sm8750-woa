"""Check the shipped ARM64 event schemas and exercise UfxTrace.h without ETW."""
from pathlib import Path
from struct import unpack_from
import subprocess as sp
import tempfile
import uuid
import pefile
import build_link as b


def schema(path, expected_hash, provider, fields):
    b.require(b.sha(path) == expected_hash, f"unexpected driver {path.name}")
    with pefile.PE(str(path)) as pe:
        node = next(t for t in pe.DIRECTORY_ENTRY_RESOURCE.entries if str(t.name) == "WEVT_TEMPLATE")
        info = node.directory.entries[0].directory.entries[0].data.struct
        data = pe.get_data(info.OffsetToData, info.Size)
    b.require(data[:4] == b"CRIM" and data[16:32] == uuid.UUID(provider).bytes_le, "provider GUID mismatch")

    def u32(i):
        return unpack_from("<I", data, i)[0]

    pos = data.index(b"EVNT")
    observed = {}
    for i in range(u32(pos + 8)):
        event = pos + 16 + i * 48
        ident = unpack_from("<H", data, event)[0]
        if ident not in fields:
            continue
        template = u32(event + 20)
        b.require(data[event+2] == 0 and data[template:template+4] == b"TEMP", "event version or template")
        start = u32(template + 16)
        # Version-0 simple fields. Skip the enclosing structure for S302/S303.
        first = int(ident in (302, 303))
        observed[ident] = [data[start + j * 20 + 4] for j in range(first, u32(template + 12))]
    b.require(observed == fields, f"{path.name} schema mismatch: {observed}")


def main():
    # Manifest types 2, 8, 13 and 16 are ANSI string, uint32, Boolean and pointer.
    schema(b.UFX, b.UFX_HASH, "e98ebdbf-3058-4784-8521-47860b1d2b8e",
           {100:[2,8], 101:[2,8,8], 104:[2,2,8], 106:[2,2], 108:[2], 109:[2,2,2],
            110:[2,2,2,16], 111:[2,2,16], 112:[2,2], 113:[2,2,2], 114:[2,8], 115:[2,8], 116:[2,2], 117:[2,2,8], 118:[2], 119:[2,8]})
    schema(b.OUT/"usb-pe/ufxsynopsys.sys", b.SYN_HASH, "49b12c7c-4bd5-4f93-bb75-30fce739600b",
           {100:[2,8,8], 302:[16,8,8,8,8], 303:[16,8], 304:[8,8,8,8], 305:[13,13,8,13,8,8]})
    inc = b.WIN/"Include"/b.VER
    includes = [a for p in (b.VC, inc/"ucrt", inc/"um", inc/"shared") for a in ("-isystem", p)]
    with tempfile.TemporaryDirectory(dir=b.OUT, prefix="ufx-replay-") as temp:
        root = Path(temp)
        sp.run([b.CLANG/"clang++.exe", "--target=x86_64-pc-windows-msvc", "-std=c++17",
                "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-fno-exceptions",
                "-fno-rtti", "-O2", "-Wall", "-DUNICODE", "-D_UNICODE", "-D_WIN32_WINNT=0x0A00",
                *includes, "-c", b.SRC/"test_ufx_trace.cpp", "-o", "test.obj"], cwd=root, check=True)
        sp.run([b.CLANG/"lld-link.exe", "/entry:entry", "/subsystem:console", "/nodefaultlib",
                "/opt:ref", "/machine:x64", "/libpath:"+str(b.WIN/"Lib"/b.VER/"um/x64"),
                "test.obj", "kernel32.lib", "user32.lib", "/out:replay.exe"], cwd=root, check=True)
        exe = root/"replay.exe"
        with pefile.PE(str(exe)) as pe:
            imports = {(t.dll.lower(), e.name) for t in pe.DIRECTORY_ENTRY_IMPORT for e in t.imports}
        allowed = {(b"kernel32.dll", n) for n in (b"lstrcpynW", b"lstrlenW", b"lstrcmpW", b"ExitProcess", b"GetLastError")}
        allowed.add((b"user32.dll", b"wsprintfW"))
        b.require(imports <= allowed, f"unmocked imports: {imports-allowed}")
        line = sp.run([exe], cwd=root, timeout=5).returncode
        b.require(line == 0, f"failed at test_ufx_trace.cpp:{line}")
    print("PASS: both ARM64 WEVT templates, mocked ETW lifecycle, bounded decoding and replay. No ETW session started.")


if __name__ == "__main__":
    main()

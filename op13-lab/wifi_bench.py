"""Isolated one-shot PE smoke test. No changes to PE 01 or the manual release."""
from pathlib import Path
import subprocess as sp
import pefile
import hashlib
import build as b

def smoke_files(out, original, wimlib, release, usb_tag, usb, usb_hash):
    if usb_tag not in ("C8","C9","C10","C11") or hashlib.sha256(usb.read_bytes()).hexdigest()!=usb_hash:
        raise ValueError("Unexpected USB application")
    sdk=b.SDK
    inc=sdk/"Include"/b.VER
    out=out.resolve()
    app=out/"WifiRun.exe"
    (out/"run_pins.h").write_text(f'#define WIFI_PIN "{release.APP_HASH}"\n#define USB_PIN "{usb_hash}"\n#define USB_TAG L"{usb_tag}"\n',encoding="ascii")
    opts=[v for d in (out,b.VC,inc/"ucrt",inc/"shared",inc/"um") for v in ('-isystem',d)]
    if release.PROFILE.display250:
        from pe_display import SHELL_SHA
        opts+=["-DOP13_DISPLAY250=1",f'-DOP13_SHELL_PIN="{SHELL_SHA}"']
    if release.PROFILE.return_on_failure:
        opts+=["-DOP13_RETURN_ON_FAILURE"]
    sp.run([b.LLVM/"clang++.exe","--target=aarch64-pc-windows-msvc","-std=c++17","-O2",
            "-ffreestanding","-fno-builtin","-fno-stack-protector","-fno-rtti","-fno-exceptions",
            "-fno-threadsafe-statics","-Wall","-Werror","-DUNICODE","-D_UNICODE","-D_WIN32_WINNT=0x0A00",
            *opts,"-c",b.ROOT/"WifiRun.cpp","-o","bench.obj"],check=True,cwd=out)
    sp.run([b.LLVM/"lld-link.exe","/nodefaultlib","/entry:entry","/machine:arm64","/subsystem:windows,6.02",
            "/timestamp:0","/dynamicbase","/nxcompat","/opt:ref","/opt:icf",
            "/libpath:"+str(sdk/"Lib"/b.VER/"um/arm64"),"bench.obj","kernel32.lib","advapi32.lib",
            "user32.lib","bcrypt.lib","/out:WifiRun.exe"],check=True,cwd=out)
    with pefile.PE(str(app)) as pe:
        if pe.FILE_HEADER.Machine!=0xaa64:raise ValueError("Expected ARM64")
        for lib in pe.DIRECTORY_ENTRY_IMPORT:
            dst=b.ROOT/"out"/"pe-dlls"/lib.dll.decode()
            with pefile.PE(str(dst),fast_load=True) as mod:
                mod.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
                missing={s.name for s in lib.imports}-{e.name for e in mod.DIRECTORY_ENTRY_EXPORT.symbols}
                if missing:raise ValueError(f"Missing PE exports {missing}")
    scripts={r"\Program Files\StartAllBack\StartUp.cmd":"b0c520289934a0534d350da727c51ac5c27ee7f63a4fbda18f0769866635884f",
             r"\Op13Touch\StartOp13Touch.cmd":"e8ed185c8b544a3d340b4d2c71de5a3e6933bd24474de6d16ddea0fd3cbeb64b"}
    sp.run([wimlib,'extract',original,'1',*scripts.keys(),'--dest-dir=base','--no-acls','--no-attributes'],
           cwd=out,check=True,stdout=sp.PIPE)
    cmds=[r"add WifiRun.exe \Op13Lab\WifiRun.exe",rf"add USB-{usb_tag}.exe \OP13-Link-{usb_tag}\{usb_tag}.exe"]
    expected={r"\Op13Lab\WifiRun.exe":app,rf"\OP13-Link-{usb_tag}\{usb_tag}.exe":usb}
    for target,pin in scripts.items():
        f=out/Path(target).name
        data=(out/'base'/f.name).read_bytes()
        if hashlib.sha256(data).hexdigest()!=pin or not data.lower().startswith(b"@echo off"):
            raise ValueError(f"Unexpected startup script {target}")
        # Either PE entry point may start first. The X: run.once file permits
        # just one test. No changes survive an OS reboot.
        n=data.index(b"\n")+1
        f.write_bytes(data[:n]+b'if /i "%SystemRoot%"=="X:\\Windows" start "" /B "X:\\Op13Lab\\WifiRun.exe"\r\n'+data[n:])
        cmds.append(f'add {f.name} "{target}"')
        expected[target]=f
    return cmds,expected

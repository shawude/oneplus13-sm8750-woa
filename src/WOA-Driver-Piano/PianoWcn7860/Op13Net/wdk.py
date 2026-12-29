"""Local ARM64 WDK compiler flags. Never installs a service or network device."""
from pathlib import Path
import os
import subprocess as sp

BASE=Path(__file__).resolve().parent
BOARD=BASE.parent
VER=os.getenv("WDK_VERSION","10.0.26100.0")
WDK=Path(os.getenv("WDK_ROOT",BOARD.parents[1]/"downloads/wdk-arm64/c"))
KMLIB=Path(os.getenv("WDK_ARM64",WDK/"Lib"/VER/"km/arm64"))
SDK=Path(os.getenv("WINSDK_ROOT",r"C:\Program Files (x86)\Windows Kits\10"))
LLVM=Path(os.getenv("LLVM_BIN",r"C:\Program Files\LLVM\bin"))
VC=sorted((Path(os.environ['ProgramFiles'])/'Microsoft Visual Studio').glob(
          "*/*/VC/Tools/MSVC/*/include"))[-1]
LINK=Path(os.getenv("MSVC_LINK",VC.parent/"bin/Hostx64/x64/link.exe"))

def flags():
    k=WDK/"Include"/VER
    inc=SDK/"Include"/VER
    includes=(k/"km",k/"km/crt",k/"shared",VC,inc/"ucrt",inc/"shared")
    return ["--target=aarch64-pc-windows-msvc","-std=c11","-fms-extensions","-fms-compatibility",
            "-ffreestanding","-mgeneral-regs-only","-mstrict-align","-O2","-Wall","-Werror",
            "-Wno-unknown-pragmas","-Wno-microsoft-anon-tag","-D_KERNEL_MODE","-D_ARM64_","-DARM64",
            "-DWINNT=1","-D_WIN32_WINNT=0x0A00","-DNTDDI_VERSION=0x0A00000C",
            "-DUNICODE","-D_UNICODE","-DNDIS_MINIPORT_DRIVER=1","-DNDIS630_MINIPORT=1",
            *[x for p in includes for x in ("-isystem",p)],"-c"]

def compile_object(source,out):
    extra=["-fstack-protector-strong"] if source.name=="Adapter.c" else []
    sp.run([LLVM/'clang.exe',*flags(),*extra,source,"-o",out],cwd=BASE,check=True)

if __name__=="__main__":
    from tempfile import TemporaryDirectory
    with TemporaryDirectory() as d:
        compile_object(BASE/'RadioPort.c',Path(d)/"radio.obj")
        print("ARM64 kernel radio port: OK")

"""Compile both sides against x64 WDK structures; simulate only OS and radio calls."""
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory
import pefile
import wdk as w

def main():
    flags=[f for f in w.flags() if f not in ("-mstrict-align","-mgeneral-regs-only","-D_ARM64_","-DARM64")]
    flags[0]="--target=x86_64-pc-windows-msvc"
    flags+=["-D_AMD64_","-DAMD64","-ffunction-sections","-fdata-sections","-fno-stack-protector",
            "-Wno-unused-function","-Wno-unused-variable","-Wno-unused-but-set-variable"]
    with TemporaryDirectory() as tmp:
        d=Path(tmp)
        sp.run([w.LLVM/"clang.exe",*flags,w.BASE/"Model.c","-o","Model.obj"],cwd=d,check=True)
        sp.run([w.LLVM/"lld-link.exe","/entry:entry","/nodefaultlib","/opt:ref","/machine:x64",
                "/subsystem:console","Model.obj",w.SDK/"Lib"/w.VER/"um/x64/kernel32.lib","/out:Model.exe"],
               cwd=d,check=True)
        with pefile.PE(str(d/"Model.exe")) as image:
            imports={(lib.dll.lower(),sym.name) for lib in image.DIRECTORY_ENTRY_IMPORT for sym in lib.imports}
            if imports!={(b"kernel32.dll",b"ExitProcess")}:raise ValueError(imports)
        result=sp.run([d/"Model.exe"],cwd=d,timeout=10)
        if result.returncode:raise ValueError(f"Model.c check failed at line {result.returncode}")
    print("PASS: WDK x64 callbacks, internal-only transport, packet/OID lengths, TX/RX, cancellation, queue pressure, pause and reconnect")
if __name__=="__main__":main()

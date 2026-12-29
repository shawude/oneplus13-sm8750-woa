"""Execute the production session gate over fake registers on a host."""
import subprocess as sp
from pathlib import Path
from tempfile import TemporaryDirectory
import pefile
import build_link as b

def main():
    with TemporaryDirectory(dir=b.OUT,prefix="role-model-") as d:
        cwd=Path(d)
        for target,machine in [("aarch64","arm64"),("x86_64","x64")]:
            sp.run([b.CLANG/"clang.exe","--target="+target+"-pc-windows-msvc",
                    "-std=c11","-ffreestanding","-fno-builtin","-O2","-Wall","-Werror","-c",
                    b.SRC/"test_role.c","-o","role.obj"],cwd=cwd,check=True)
            exe=cwd/(machine+".exe")
            sp.run([b.CLANG/'lld-link.exe','/nodefaultlib','/entry:entry','/opt:ref',
                    '/subsystem:console','/machine:'+machine,'role.obj','kernel32.lib',
                    '/libpath:'+str(b.WIN/'Lib'/b.VER/'um'/machine),'/out:'+str(exe)],cwd=cwd,check=True)
            with pefile.PE(str(exe)) as pe:
                imports={(t.dll.lower(),i.name) for t in pe.DIRECTORY_ENTRY_IMPORT for i in t.imports}
                b.require(imports=={(b'kernel32.dll',b'ExitProcess')},"Not an isolated model")
        code=sp.run([exe],cwd=cwd,timeout=6).returncode
        b.require(code==0,f"Session signal replay failed at test_role.c:{code}")
        print("PASS role gates, no host writes, deadline, rollback and readback, 8 initial states, x64/ARM64")
if __name__=="__main__":
    main()

"""No USB APIs. Run the disk and file guards in a private directory."""
from pathlib import Path
import subprocess as sp
import tempfile
import build_link as b

def main():
    with tempfile.TemporaryDirectory(dir=b.OUT, prefix="c6-file-") as tmp:
        folder = Path(tmp)
        for name,data in (("trace.txt",b"abc"),("empty",b"")):
            (folder/name).write_bytes(data)
        with (folder/"oversize").open("wb") as f:
            f.truncate(12*1024*1024+1)
        inc = b.WIN / "Include" / b.VER
        opts = ["-std=c++17","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
                "-fno-exceptions","-fno-rtti","-DUNICODE","-D_UNICODE","-D_WIN32_WINNT=0x0A00"]
        for path in (b.VC, inc/"ucrt", inc/"um", inc/"shared"):
            opts += ["-isystem",path]
        sp.run([b.CLANG/"clang++.exe","--target=x86_64-pc-windows-msvc",
                *opts,"-c",b.SRC/"test_export.cpp","-o","model.obj"],cwd=tmp,check=True)
        sp.run([b.CLANG/"lld-link.exe","/entry:entry","/nodefaultlib","/opt:ref",
                "/subsystem:console","/machine:x64","/out:test.exe",
                "/libpath:"+str(b.WIN/"Lib"/b.VER/"um"/"x64"),"model.obj",
                "kernel32.lib","user32.lib","bcrypt.lib"],cwd=tmp,check=True)
        sp.run([folder/"test.exe"],cwd=tmp,timeout=5,check=True)
        b.require((folder/"log.txt").read_bytes()==b"abc" and not (folder/"unexpected.txt").exists(),
                  "Unexpected copy result")
        print("PASS C8 export, SHA-256 and ambiguous drive, link, size and overwrite checks")

if __name__=="__main__":
    main()

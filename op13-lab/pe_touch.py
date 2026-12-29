"""Build a separate PE-only touch pair and verify OS imports. No installation."""
from pathlib import Path
import argparse
import hashlib
import subprocess as sp
import re
import sys
import pefile
import build as b

LAB=Path(__file__).resolve().parent
LIVE=LAB.parent/"Op13TouchLive"
SYNA=LAB.parent/"Op13SynaTouch"
sys.path.insert(0,str(LAB.parent/"WOA-Driver-Piano/PianoWcn7860/Op13Net"))
import wdk

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def inspect(file,subsystem):
    with pefile.PE(str(file)) as image:
        if image.FILE_HEADER.Machine!=0xaa64 or image.OPTIONAL_HEADER.Subsystem!=subsystem:
            raise ValueError("Wrong PE target")
        if subsystem==1 and (not image.verify_checksum() or not image.OPTIONAL_HEADER.DATA_DIRECTORY[5].Size):
            raise ValueError("Incomplete touch driver")
        count=0
        for table in image.DIRECTORY_ENTRY_IMPORT:
            dll=table.dll.decode("ascii").lower()
            if dll not in (("kernel32.dll","user32.dll") if subsystem==2 else ("ntoskrnl.exe","hal.dll")):
                raise ValueError("Unexpected touch import "+dll)
            path=LAB/"out"/("pe-dlls" if subsystem==2 else "usb-pe")/dll
            with pefile.PE(str(path),fast_load=True) as mod:
                mod.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
                missing={entry.name for entry in table.imports}-{e.name for e in mod.DIRECTORY_ENTRY_EXPORT.symbols if e.name}
                if missing:raise ValueError(missing)
                count+=len(table.imports)
        print(file.name,count,"verified imports",sha(file))

def agent_options():
    inc=b.SDK/"Include"/b.VER
    return [v for p in (b.VC,inc/"ucrt",inc/"shared",inc/"um") for v in ("-isystem",p)]

def build(folder,cert=None):
    folder=Path(folder).resolve()
    folder.mkdir(parents=True,exist_ok=False)
    exe=folder/"Op13TouchAgent.exe"
    driver=folder/"Op13TouchLive.sys"
    for source in (LIVE/"Op13TouchLive.c",SYNA/"protocol/syna_tcm.c"):
        sp.run([b.LLVM/"clang.exe",*wdk.flags(),"-fstack-protector-strong",source,"-o",source.stem+".obj"],
               cwd=folder,check=True)
    sp.run([wdk.LINK,"/nologo","/WX","/machine:arm64","/driver:wdm","/entry:GsDriverEntry",
            "/base:0x1c0000000","/incremental:no","/subsystem:native,10.0","/integritycheck","/nxcompat",
            "/dynamicbase","/release","/nodefaultlib","/opt:ref","/opt:icf","Op13TouchLive.obj","syna_tcm.obj",
            *[wdk.KMLIB/f for f in ("ntoskrnl.lib","hal.lib","BufferOverflowFastFailK.lib","libcntpr.lib")],
            "/out:"+driver.name],cwd=folder,check=True)
    sp.run([b.LLVM/"clang.exe","--target=aarch64-pc-windows-msvc","-std=c11","-ffreestanding",
            "-O2","-Wall","-Werror","-fno-stack-protector","-DUNICODE","-D_UNICODE","-D_WIN32_WINNT=0x0A00",
            *agent_options(),"-c",SYNA/"agent/Op13TouchAgent.c","-o","agent.obj"],cwd=folder,check=True)
    sp.run([b.LLVM/"lld-link.exe","/entry:WinMainCRTStartup","/machine:arm64","/subsystem:windows,6.02",
            "/dynamicbase","/nxcompat","/nodefaultlib","/opt:ref","/timestamp:0",
            "/libpath:"+str(b.SDK/"Lib"/b.VER/"um/arm64"),"agent.obj","kernel32.lib","user32.lib",
            "/out:"+exe.name],cwd=folder,check=True)
    inspect(exe,2)
    inspect(driver,1)
    if cert:
        if not re.fullmatch("[a-fA-F0-9]{40}",cert):raise ValueError("Expected local test certificate")
        sp.run([b.SDK/"bin"/b.VER/"x64/signtool.exe","sign","/fd","SHA256","/sha1",cert,driver],check=True)
        inspect(driver,1)

BUNDLE={
    "Op13TouchLive.sys":("176146a12df84b675480678871ddd896800f3d0b454264b1598dbea6d8d92585",
                         "cfbb2d9141722a01ac1e2d9117ca8bc53d761756119c9a73d09ea212cde184f1"),
    "Op13TouchAgent.exe":("87b2ffa1d81d5bb65e945655029142e8965070a15cabf8300f4f84ae164bf565",
                          "7d8fa697883bdd7a1aa10cd490b27a5bce9cb30fef9d90de172cf90ef17191ae"),
}

def stage(folder,source,tool):
    inputs=folder/"touch-base"
    inputs.mkdir()
    sp.run([tool,"extract",source,"1",*[r"\Op13Touch"+chr(92)+n for n in BUNDLE],
            "--dest-dir="+str(inputs),"--no-acls","--no-attributes"],check=True,stdout=sp.PIPE)
    commands=[];expected={}
    for name,(old,new) in BUNDLE.items():
        path=LAB/"out/touch-q34"/name
        if path.is_symlink() or sha(inputs/name)!=old or sha(path)!=new:
            raise ValueError("Touch input mismatch: "+name)
        inspect(path,1 if name.endswith(".sys") else 2)
        if name.endswith(".sys"):
            with pefile.PE(str(path)) as pe:
                if not pe.OPTIONAL_HEADER.DATA_DIRECTORY[4].Size:
                    raise ValueError("Unsigned touch driver")
        dest="\\Op13Touch\\"+name
        commands.append(f"add ..\\touch-q34\\{name} {dest}")
        expected[dest]=path
    return commands,expected

if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--tag",required=True)
    cli.add_argument("--test-cert")
    args=cli.parse_args()
    if not re.fullmatch("[a-z0-9-]{1,26}",args.tag):cli.error("Use a new build name")
    build(LAB/"out"/("touch-"+args.tag),args.test_cert)

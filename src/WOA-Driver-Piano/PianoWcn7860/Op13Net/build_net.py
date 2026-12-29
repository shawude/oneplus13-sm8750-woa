"""Build the optional ARM64 PE miniport. No device installation or boot."""
from pathlib import Path
import argparse
import hashlib
import subprocess as sp
import re
import pefile
import wdk as w

def check(ok,why):
    if not ok:raise ValueError(why)

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def build(out):
    out.mkdir(exist_ok=False,parents=True)
    obj=out/"Adapter.obj"
    sys=out/"Op13Net.sys"
    w.compile_object(w.BASE/"Adapter.c",obj)
    sp.run([w.LINK,"/nologo","/WX","/machine:arm64","/driver:wdm","/entry:GsDriverEntry",
            "/base:0x1c0000000","/tsaware:no","/incremental:no","/subsystem:native,10.0",
            "/integritycheck","/nxcompat","/dynamicbase","/release","/nodefaultlib",
            "/opt:ref","/opt:icf",obj,w.KMLIB/"ntoskrnl.lib",w.KMLIB/"hal.lib",
            w.KMLIB/"ndis.lib",w.KMLIB/"BufferOverflowFastFailK.lib","/out:"+str(sys)],cwd=out,check=True)
    return sys

def verify(sys,exports):
    count=0
    with pefile.PE(str(sys)) as pe:
        h=pe.OPTIONAL_HEADER
        check(pe.FILE_HEADER.Machine==0xaa64 and h.Subsystem==1,"Expected ARM64 kernel driver")
        check(pe.verify_checksum() and h.DATA_DIRECTORY[5].Size,"Missing checksum or relocations")
        check(h.DllCharacteristics & 0x1c0==0x1c0,"Missing ASLR/NX/integrity flags")
        check(getattr(pe,"DIRECTORY_ENTRY_LOAD_CONFIG",None) and pe.DIRECTORY_ENTRY_LOAD_CONFIG.struct.SecurityCookie,"Missing GS")
        check(not any(s.Characteristics&0xa0000000==0xa0000000 for s in pe.sections),"Writable executable section")
        required={b"NdisMRegisterMiniportDriver",b"NdisMIndicateReceiveNetBufferLists",
                  b"NdisMSendNetBufferListsComplete",b"IoBuildDeviceIoControlRequest"}
        for lib in pe.DIRECTORY_ENTRY_IMPORT:
            name=lib.dll.decode("ascii").lower()
            check(name in ("ntoskrnl.exe","ndis.sys","hal.dll"),f"Unexpected module {name}")
            file=next((d/name for d in exports if (d/name).is_file()),None)
            check(file,f"Missing ARM64 PE export file {name}")
            with pefile.PE(str(file),fast_load=True) as target:
                check(target.FILE_HEADER.Machine==0xaa64,f"Wrong architecture {name}")
                target.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
                available={i.name for i in target.DIRECTORY_ENTRY_EXPORT.symbols if i.name}
                for sym in lib.imports:
                    check(sym.name in available,f"Missing export {name} {sym.name}")
                    required.discard(sym.name)
                    count+=1
        check(not required,f"Missing required calls {required}")
    print(f"Verified ARM64, GS and {count} PE imports")

def package(out,sys,cert,tag):
    check(re.fullmatch("[a-fA-F0-9]{40}",cert),"Invalid local test certificate")
    sign=w.SDK/"bin"/w.VER/"x64/signtool.exe"
    pkg=out/"package"
    pkg.mkdir()
    target=pkg/sys.name
    target.write_bytes(sys.read_bytes())
    sp.run([sign,"sign","/fd","SHA256","/sha1",cert,target],check=True)
    content=(w.BASE/"Op13Net.inf").read_text("utf-8").replace("\n","\r\n")
    (pkg/"Op13Net.inf").write_bytes(content.encode("utf-16"))
    sp.run([w.WDK/"bin"/w.VER/"x86/Inf2Cat.exe",f"/driver:{pkg}","/os:10_GE_ARM64"],check=True)
    cat=pkg/"Op13Net.cat"
    sp.run([sign,"sign","/fd","SHA256","/sha1",cert,cat],check=True)
    files=sorted(pkg.iterdir(),key=lambda p:p.name.lower())
    check({p.name.lower() for p in files}=={"op13net.sys","op13net.inf","op13net.cat"},"Bad package layout")
    (out/"manifest.txt").write_text("".join(f"{sha(p)}  {p.name}\n" for p in files),encoding="ascii")
    print(tag,sha(out/"manifest.txt"))

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag",required=True)
    parser.add_argument("--exports",required=True,nargs="+",type=Path)
    parser.add_argument("--test-cert")
    args=parser.parse_args()
    check(re.fullmatch("[a-z0-9-]{1,32}",args.tag),"Invalid package tag")
    folder=w.BOARD/"out"/("net-"+args.tag)
    image=build(folder)
    verify(image,args.exports)
    if args.test_cert:
        package(folder,image,args.test_cert,args.tag)
        verify(folder/"package"/image.name,args.exports)

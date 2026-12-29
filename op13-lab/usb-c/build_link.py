"""Windows-only build of the OP13 private USB-C link. Does not install any driver."""
import argparse
from contextlib import contextmanager
import importlib.util
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import hashlib
import os
from pathlib import Path
import shutil
import subprocess as sp
import struct
import pefile
import re

SRC=Path(__file__).resolve().parent
LAB=SRC.parent
OUT=LAB/"out"
WIN=Path(os.environ.get('WINSDK_ROOT',r'C:\Program Files (x86)\Windows Kits\10'))
WDK=LAB.parent/"downloads/wdk-arm64/c"
VER="10.0.26100.0"
CLANG=Path(os.environ.get("LLVM_BIN",r"C:\Program Files\LLVM\bin"))
VC=sorted((Path(os.environ["ProgramFiles"])/"Microsoft Visual Studio").glob("*/*/VC/Tools/MSVC/*/include"))[-1]
UFX=OUT/"usb-iso/ufx01000.sys"
UFX_HASH="f8a4385efe96d6ef59a5e89fc92ab40d9a8e165e01675edc3217481283197d39"
SYN_HASH="52c46b6567d590c3d7e370d7730eaa869d77ad421373560cd1315c524d8749c1"
DEV_GUID='{3F8F854C-0D31-48A2-91E6-4852C6291E09}'
PC_GUID='{81084C64-041B-472D-9D85-834F35F8614D}'
HOST_INF_HASH='14d3c370fa4e19ff441b26e6f86f353a657df8ea524bf9c62d36052292bc5a7f'
C1_CAT_HASH='d8dd8421d96bc3d795cb7669caab4956d5263277c03608e637537e6804140efc'
PID=1  # 1209:0001 is a private testing ID, not unique. Not for redistribution.

def require(test,message):
    if not test: raise ValueError(message)
def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
def pack_id(guid):
    import uuid
    u=uuid.UUID(guid)
    return "{0x%08x,0x%04x,0x%04x,{%s}}"%(u.time_low,u.time_mid,u.time_hi_version,array(u.bytes[8:]))
def array(b):
    return ','.join("0x%02x"%x for x in b)
def descriptors():
    # Vendor-specific interface with two bulk endpoints. No HID, mass storage
    # or PC-facing remote command channel. UFX supplies speed-specific MPS.
    desc=bytes.fromhex("09 04 00 00 02 FF 00 00 00 07 05 81 02 00 02 00 07 05 02 02 00 02 00")
    compat=struct.pack("<IHHB7xBB8s8s6x",40,0x100,4,1,0,1,b'WINUSB',b'')
    name="DeviceInterfaceGUIDs\0".encode('utf-16-le')
    value=(PC_GUID+"\0\0").encode('utf-16-le')
    descriptor=struct.pack("<IIH",14+len(name)+len(value),7,len(name))+name+struct.pack("<I",len(value))+value
    prop=struct.pack("<IHHH",10+len(descriptor),0x100,5,1)+descriptor
    require(len(desc)==23 and len(compat)==40 and len(prop)==146,"Descriptor length")
    return desc,compat,prop
@contextmanager
def session_sources(tag):
    # The signed C8-C10 packages pin the unchanged baseline files. Use a
    # temporary source tree for the C11 progress counters, including when
    # comparing all inputs against an already-signed C11 package.
    if tag!="C11":
        yield SRC
        return
    with TemporaryDirectory(prefix="op13-c11-") as td:
        folder=Path(td)
        for name in ("SessionState.h","SessionSignal.h","SessionFilter.c","build_session.py","SessionWatch.h"):
            shutil.copyfile(SRC/name,folder/name)
        sp.run(["git","apply","--no-index","--whitespace=error",
                "--include=SessionFilter.c","--include=build_session.py","-"],
               cwd=folder,input=(SRC/"session-watch.patch").read_bytes(),check=True)
        yield folder

def session_inputs(package):
    tag=package.parent.name
    with session_sources(tag) as folder:
        files=[SRC/"Op13Session.inf",folder/"SessionState.h",folder/"SessionSignal.h",
               folder/"SessionFilter.c",folder/"build_session.py"]
        if tag=="C11":
            files.append(folder/"SessionWatch.h")
        files += [package/n for n in ("Op13Link.inf","Op13Link.cat","Op13Session.sys")]
        return "".join(sha(f)+"  "+f.name+"\n" for f in files)

def build_filter(folder,session,cert):
    with session_sources(folder.name) as src:
        spec=importlib.util.spec_from_file_location("op13_session_build",src/"build_session.py")
        compiler=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(compiler)
        config=SimpleNamespace(SRC=src,WDK=WDK,WIN=WIN,VC=VC,CLANG=CLANG,
                               VER=VER,OUT=OUT,require=require)
        compiler.build(config,folder,session,cert)

def prepare(folder,cert):
    package=folder/"package"
    package.mkdir(exist_ok=True)
    require(sha(UFX)==UFX_HASH,"Wrong UFX version or hash")
    require(sha(OUT/"usb-pe/ufxsynopsys.sys")==sha(OUT/"usb-iso/ufxsynopsys.sys")==SYN_HASH,"Synopsys mismatch")
    sign=WIN/"bin"/VER/"x64/signtool.exe"
    sp.run([sign,"verify","/pa",UFX],check=True,cwd=folder)
    source=(SRC/"Op13Session.inf").read_text(encoding='utf-8').replace('\n','\r\n')
    inf=package/"Op13Link.inf"
    cat=package/"Op13Link.cat"
    content=source.encode('utf-16')
    session=package/"Op13Session.sys"
    if cert:
        require(re.fullmatch(r'[A-Fa-f0-9]{40}',cert),"Bad test signer")
        build_filter(folder,session,cert)
        inf.write_bytes(content)
        sp.run([WDK/"bin"/VER/"x86/Inf2Cat.exe",f"/driver:{package}","/os:10_GE_ARM64"],check=True)
        sp.run([sign,"sign","/fd","SHA256","/sha1",cert,cat],check=True)
    require(cat.is_file() and inf.read_bytes()==content,"Use --test-cert with your existing PE test signer")
    if not cert:
        # Only reuse a local package after checking the signed files against
        # the previously generated manifest and all filter input hashes.
        require((folder/'session_inputs.txt').is_file() and
                (folder/'session_inputs.txt').read_text("ascii")==session_inputs(package),
                "Changed filter or package. Rebuild with your own PE test signer.")
    else:
        (folder/'session_inputs.txt').write_text(session_inputs(package),encoding="ascii")
    require(sha(OUT/"usb-pe/usbxhci.inf")==HOST_INF_HASH,"Wrong PE recovery INF")
    paths=[UFX,inf,cat,session]
    header=[f'#define APP_TAG L"{folder.name}"',f'#define DEV_GUID L"{DEV_GUID}"',
            "#define OP13_SESSION_RETRY 1" if folder.name in ("C9","C10","C11") else "",
            "#define OP13_SESSION_GATE 1" if folder.name in ("C10","C11") else "",
            "#define OP13_SESSION_WATCH 1" if folder.name=="C11" else "",
            f'static const GUID deviceGuid={pack_id(DEV_GUID)};',
            'static const BYTE synHash[32]={'+array(bytes.fromhex(SYN_HASH))+'};',
            'static const BYTE hostInfHash[32]={'+array(bytes.fromhex(HOST_INF_HASH))+'};',
            'static const WORD testPid='+str(PID)+';']
    for title,data in zip(['usbDescriptor','osCompat','osExt'],descriptors()):
        header.append(f'static const BYTE {title}[]={{'+array(data)+'};')
    spec=[]
    header.append('static const Payload payloads[]={')
    for i,f in enumerate(paths,201):
        shutil.copyfile(f,folder/f'{i}.bin')
        spec.append(f'{i} RCDATA "{i}.bin"')
        header.append('{%d,L"%s",%d,{%s}},'%(i,f.name,f.stat().st_size,array(bytes.fromhex(sha(f)))))
    header.append('};')
    (folder/'link_payload.h').write_text('\n'.join(header)+'\n',encoding='ascii')
    (folder/'link_payload.rc').write_text('\n'.join(spec)+'\n',encoding='ascii')
    sp.run([CLANG/'llvm-rc.exe','/FO','link_payload.res','link_payload.rc'],cwd=folder,check=True)
    return paths
def build(folder,arch,paths,*,scaled=False):
    inc=WIN/'Include'/VER
    target='x86_64' if arch=='x64' else 'aarch64'
    opts=['-DHOST_TEST','-Wno-unused-variable','-Wno-unused-const-variable','-Wno-unused-function','-Wno-unused-but-set-global'] if arch=='x64' else []
    if scaled: opts+=['-DOP13_DISPLAY250=1']
    for h in (folder,VC,inc/'ucrt',inc/'um',inc/'shared'): opts+=['-isystem',h]
    obj=folder/(arch+'.obj')
    sp.run([CLANG/'clang++.exe','--target='+target+'-pc-windows-msvc','-std=c++17',
            '-ffreestanding','-fno-builtin','-fno-stack-protector','-O2','-Wall',
            '-fno-rtti','-fno-exceptions','-fno-threadsafe-statics','-DUNICODE','-D_UNICODE',
            '-D_WIN32_WINNT=0x0A00','-DNTDDI_VERSION=0x0A00000C',*opts,'-c',SRC/'Link.cpp','-o',obj],cwd=folder,check=True)
    exe=folder/(folder.name+'.exe' if arch=='arm64' else 'link-test.exe')
    sp.run([CLANG/'lld-link.exe','/entry:entry','/nodefaultlib','/subsystem:windows,6.02',
            '/dynamicbase','/nxcompat','/timestamp:0','/opt:ref','/opt:icf','/machine:'+arch,
            '/libpath:'+str(WIN/'Lib'/VER/'um'/arch),obj,'link_payload.res','kernel32.lib','user32.lib',
            'advapi32.lib','bcrypt.lib','cfgmgr32.lib','newdev.lib','setupapi.lib','gdi32.lib',
            '/out:'+str(exe)],cwd=folder,check=True)
    if arch=='x64':
        sp.run([exe],cwd=folder,timeout=8,check=True)
        print('PASS x64: embedded files, descriptors, PE exclusion, report minimization, ACK validation')
        return
    pe=pefile.PE(str(exe))
    require(pe.FILE_HEADER.Machine==0xaa64 and pe.OPTIONAL_HEADER.Subsystem==2,"Not ARM64 GUI")
    resources={r.id:r.directory.entries[0].data.struct
               for t in pe.DIRECTORY_ENTRY_RESOURCE.entries if t.id==10
               for r in t.directory.entries}
    require(set(resources)=={201,202,203,204},"Missing resource")
    for i,f in enumerate(paths,201):
        v=resources[i]
        require(pe.get_data(v.OffsetToData,v.Size)==f.read_bytes(),"Bad payload")
    n=0
    for table in pe.DIRECTORY_ENTRY_IMPORT:
        name=table.dll.decode()
        dll=next((OUT/d/name for d in ['usb-pe','pe-dlls'] if (OUT/d/name).is_file()),None)
        require(dll,f"Extract from PE: {name}")
        exports=pefile.PE(str(dll),fast_load=True)
        exports.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXPORT']])
        valid={v.name for v in exports.DIRECTORY_ENTRY_EXPORT.symbols}
        exports.close()
        for entry in table.imports:
            require(entry.name in valid, f"Not in PE: {name} {entry.name}")
            n+=1
    pe.close()  # Release the Windows file mapping before a temporary rebuild is removed.
    print("PASS ARM64: all",n,"PE imports and",len(resources),"resources verified")
    print(exe.name,exe.stat().st_size,sha(exe))
    (folder/'SHA256SUMS.txt').write_text(''.join(f'{sha(f)}  {f.name}\n' for f in [exe,*paths]),encoding='ascii')
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--test-cert',help="Test-sign only the OP13 device filter and catalog")
    p.add_argument('--tag',required=True,help="New build tag, e.g. C8. Archived builds are read-only.")
    p.add_argument('--scaled',action='store_true',help='Build a separate C11 client for 250% PE with live DPI reporting')
    a=p.parse_args()
    require(re.fullmatch('C(?:[8-9]|[1-9][0-9])[A-Z]?',a.tag),"Use C8 or a new tag")
    out=OUT/a.tag
    if a.scaled:
        require(a.tag=='C11' and not a.test_cert,'Use the already signed C11 package with --scaled')
        source=out
        out=OUT/'display250'/'C11'
        out.mkdir(parents=True,exist_ok=False)
        (out/'package').mkdir()
        for n in ('Op13Link.inf','Op13Link.cat','Op13Session.sys'):
            shutil.copyfile(source/'package'/n,out/'package'/n)
        shutil.copyfile(source/'session_inputs.txt',out/'session_inputs.txt')
    require(not (out/'source').exists(),"Published release is frozen; use a new --tag")
    out.mkdir(exist_ok=True)
    selected=prepare(out,a.test_cert)
    for arch in ('x64','arm64'): build(out,arch,selected,scaled=a.scaled)

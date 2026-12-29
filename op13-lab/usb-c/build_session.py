"""Build the private PJZ110 device-mode filter, without installing it."""
from pathlib import Path
import subprocess as sp
import pefile

def build(b, root, sys, cert=None):
    framework="1.33"
    arch="arm64"
    kit=b.WDK/"Include"/b.VER
    wdf=b.WDK/"Lib"/"wdf"/"kmdf"/arch/framework
    km=b.WDK/"Lib"/b.VER/"km"/arch
    dirs=[kit/'km',kit/'km/crt',kit/'shared',b.VC,b.WDK/'Include/wdf/kmdf'/framework,
          b.WIN/'Include'/b.VER/'ucrt', b.WIN/'Include'/b.VER/'shared']
    flags=[flag for d in dirs for flag in ("-isystem",d)]
    root=Path(root)
    sp.run([b.CLANG/'clang.exe','--target=aarch64-pc-windows-msvc','-std=c11','-fms-extensions',
            '-fms-compatibility','-ffreestanding','-mgeneral-regs-only','-mstrict-align',
            '-O2','-Wall','-Werror','-Wno-unknown-pragmas','-Wno-microsoft-anon-tag',
            '-D_KERNEL_MODE','-D_ARM64_','-DARM64','-DWINNT=1','-D_WIN32_WINNT=0x0A00',
            '-DNTDDI_VERSION=0x0A00000C','-DKMDF_VERSION_MAJOR=1','-DKMDF_VERSION_MINOR=33',
            '-DUNICODE','-D_UNICODE',*flags,'-c',b.SRC/'SessionFilter.c','-o','Session.obj'],
           cwd=root,check=True)
    link=b.VC.parent/'bin/Hostx64/x64/link.exe'
    sp.run([link,'/nologo','/WX','/machine:arm64','/driver:wdm','/entry:FxDriverEntry',
            '/base:0x1c0000000','/tsaware:no','/incremental:no',
            '/subsystem:native,10.0','/integritycheck','/nxcompat','/dynamicbase','/release',
            '/nodefaultlib','/opt:ref','/opt:icf','Session.obj',
            wdf/'WdfDriverEntry.lib',wdf/'WdfLdr.lib',km/'ntoskrnl.lib',km/'hal.lib',
            km/'BufferOverflowFastFailK.lib','/out:'+str(sys)],cwd=root,check=True)
    with pefile.PE(str(sys)) as pe:
        b.require(pe.FILE_HEADER.Machine==0xaa64 and pe.OPTIONAL_HEADER.Subsystem==1,
                  "Expected ARM64 kernel filter")
        names=[s.Name.rstrip(b"\0") for s in pe.sections]
        b.require(len(names)==len(set(names)) and names.count(b".data")==1,
                  "Duplicate or conflicting sections")
        b.require(pe.OPTIONAL_HEADER.DATA_DIRECTORY[5].Size and pe.verify_checksum(),
                  "Missing relocations or PE checksum")
        b.require(not any((s.Characteristics&0xa0000000)==0xa0000000 for s in pe.sections),
                  "Unexpected writable code section")
        deps=set()
        for tab in pe.DIRECTORY_ENTRY_IMPORT:
            name=tab.dll.decode().lower()
            b.require(name in ('ntoskrnl.exe','wdfldr.sys'),"Unexpected dependency "+name)
            with pefile.PE(str(b.OUT/"usb-pe"/name),fast_load=True) as mod:
                mod.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
                exports={i.name for i in mod.DIRECTORY_ENTRY_EXPORT.symbols}
            for imp in tab.imports:
                b.require(imp.name in exports,f"Unavailable kernel import: {imp.name}")
                deps.add(imp.name)
        b.require({b'MmMapIoSpaceEx',b'MmUnmapIoSpace',b'WdfVersionBind'}<=deps,'Missing filter code')
        b.require(not deps.intersection({b'IoCreateDevice',b'IoCreateSymbolicLink',b'ZwCreateFile',
                                        b'ZwWriteFile',b'ZwSetSystemInformation'}),'Unexpected I/O')
        print("Checked ARM64 filter imports:",len(deps))
    if cert:
        sp.run([b.WIN/"bin"/b.VER/"x64/signtool.exe","sign","/fd","SHA256","/sha1",cert,sys],
               check=True,cwd=root)
if __name__=="__main__":
    import build_link as b
    import tempfile
    with tempfile.TemporaryDirectory(dir=b.OUT,prefix="session-") as tmp:
        build(b,tmp,Path(tmp)/'Op13Session.sys')

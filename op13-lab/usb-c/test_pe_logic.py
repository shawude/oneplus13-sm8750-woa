"""Replay C4 against a memory-only registry, CM and SetupAPI model."""
from pathlib import Path
import re
import subprocess as sp
import tempfile
import pefile
import build_link as b

INPUT=b.SRC/"test_pe_logic.cpp"
RELEASE=b.OUT/"C4"
CLIENT=(RELEASE/"source" if (RELEASE/"source").is_dir() else b.SRC)/"Link.cpp"
def take(s,a,z):
    b.require(s.count(a)==s.count(z)==1,f"Source boundaries changed: {a}, {z}")
    part=s[s.index(a):s.index(z)]
    b.require(part,"Empty source section")
    return part

def main():
    client=CLIENT.read_text('utf-8')
    const="\n".join(line for line in client.split("static bool put(")[0].splitlines() if line.startswith("static const WCHAR "))
    body="\n".join(take(client,start,end) for start,end in [
        ("static bool match(","static bool prefix("),("static bool starts(","static bool exists("),
        ("static bool scanPnp(","static WCHAR serviceStep[" if "static WCHAR serviceStep[" in client else "static bool ensureService("),("static bool put(","static BYTE tx["),
        ("static bool restoreHost(","static DWORD WINAPI recoverWorker(")])
    # Substitute only the OS call sites in this generated copy. No Win32 state
    # mutations are permitted in the test binary; import allowlist verified below.
    model={'CM_Get_Device_ID_ListW':'List','CM_Locate_DevNodeW':'Locate','CM_Get_DevNode_Status':'Status',
           'CM_Get_DevNode_Registry_PropertyW':'Prop','RegSetValueExW':'Set','RegGetValueW':'Get',
           'RegOpenKeyExW':'Open','RegCloseKey':'Close','RegCreateKeyExW':'Create',
           'UpdateDriverForPlugAndPlayDevicesW':'Update','Sleep':'Sleep'}
    for fn,replacement in model.items():
        body,n=re.subn(r"\b"+fn+r"\(", "mock"+replacement+"(",body)
        b.require(n,f"Missing mock call site: {fn}")
    with tempfile.TemporaryDirectory(dir=b.OUT,prefix="pnp-sim-") as d:
        root=Path(d)
        b.require(root.resolve().parent==b.OUT,"Wrong test folder")
        (root/'constants.inl').write_text(const,encoding="utf-8")
        (root/'logic.inl').write_text(body,encoding="utf-8")
        inc=b.WIN/'Include'/b.VER
        opts=[]
        for item in (root,RELEASE,b.VC,inc/'ucrt',inc/'um',inc/'shared'): opts+=['-isystem',item]
        sp.run([b.CLANG/'clang++.exe','--target=x86_64-pc-windows-msvc','-std=c++17','-O2',
                '-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-exceptions','-fno-rtti',
                '-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00',*opts,'-c',INPUT,'-o','model.obj'],cwd=root,check=True)
        sp.run([b.CLANG/'lld-link.exe','/entry:entry','/subsystem:console','/nodefaultlib','/opt:ref','/machine:x64',
                '/libpath:'+str(b.WIN/'Lib'/b.VER/'um/x64'),'model.obj','kernel32.lib','/out:model.exe'],cwd=root,check=True)
        exe=root/"model.exe"
        with pefile.PE(str(exe)) as pe:
            entries={(table.dll.lower(),e.name) for table in pe.DIRECTORY_ENTRY_IMPORT for e in table.imports}
        allowed={(b'kernel32.dll',fn) for fn in (b'lstrlenW',b'lstrcmpW',b'lstrcmpiW',b'lstrcpynW',b'lstrcpyW',
                                               b'lstrcatW',b'ExitProcess',b'GetLastError')}
        b.require(entries<=allowed,"Unexpected external import: "+str(entries-allowed))
        code=sp.run([exe],cwd=root,timeout=5).returncode
        b.require(code==0,f"Memory model failed at {INPUT.name}:{code}")
        print("PASS",RELEASE.name,"model: PE/dock gates, KMDF, both USBFN defaults, C1-C3 migration, conflicts, "
              "rollback/missing root hub; only",len(entries),"basic kernel32 imports.")
if __name__=="__main__": main()

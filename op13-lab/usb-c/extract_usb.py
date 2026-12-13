"""Read only selected inbox files from the supplied ARM64 ISO/WIM and the lab PE.

Never mounts images. The original ISO or WIM is read-only. With --iso the only
large intermediate is a temporary copy of sources/install.wim under out/.
Requires wimlib, 7-Zip (ISO only) and the SDK/WDK paths from build_link.py.
"""
from pathlib import Path
import argparse
import hashlib
import shutil
import subprocess as sp
import tempfile
import build_link as b

WIMLIB=b.LAB.parent/'downloads/wimlib/wimlib-imagex.exe'
PE=b.OUT/'pe-offline-01/boot.wim'
SEVEN=Path(r'C:\Program Files\7-Zip\7z.exe')
SETUP=["/Windows/System32/config/SYSTEM",
       "/Windows/System32/drivers/ufxsynopsys.sys",
       "/Windows/INF/ufxsynopsys.inf","/Windows/INF/genericusbfn.inf",
       "/Windows/System32/DriverStore/FileRepository/genericusbfn.inf_arm64_*/genericusbfn.sys"]
FULL=SETUP+["/Windows/System32/drivers/ufx01000.sys"]
BASE=SETUP+["/Windows/INF/"+n+".inf" for n in ("usbxhci","urssynopsys","c_usbfn")]
BASE+=["/Windows/System32/"+n for n in ("newdev.dll","setupapi.dll","cfgmgr32.dll",
         "ntoskrnl.exe","hal.dll","drivers/WdfLdr.sys","drivers/WppRecorder.sys")]
DLLS=["/Windows/System32/"+n+".dll" for n in ("kernel32","advapi32","bcrypt","user32","gdi32","winhttp")]

def checked_target(path):
    b.require(path.resolve().parent==b.OUT.resolve() and not path.is_symlink() and not path.is_junction(),
              f"Unexpected output location: {path}")
def extract(wim,dest,files):
    dest.mkdir()
    sp.run([WIMLIB,"extract",wim,"1",*files,"--dest-dir="+str(dest),
            "--no-acls","--no-attributes"],check=True,stdout=sp.DEVNULL)
    b.require({f.name.lower() for f in dest.iterdir()}=={Path(f).name.lower() for f in files},
              "WIM file selection did not match")
    for f in dest.iterdir():
        b.require(f.is_file() and f.resolve().parent==dest and not f.is_symlink(),"Non-regular file")
def get_install(iso,folder):
    b.require(SEVEN.is_file(),"7-Zip required")
    b.require(iso.is_file() and iso.suffix.lower()==".iso","Select ARM64 ISO")
    b.require(shutil.disk_usage(folder).free>10*1024**3,"Need 10 GiB temporary space")
    sp.run([SEVEN,"e",iso,r"sources\install.wim","-o"+str(folder),"-aos","-bd"],check=True)
    install=folder/"install.wim"
    b.require(install.is_file() and install.resolve().parent==folder,"No install.wim")
    return install
def main():
    p=argparse.ArgumentParser(description=__doc__)
    g=p.add_mutually_exclusive_group(required=True)
    g.add_argument("--iso",type=Path)
    g.add_argument("--wim",type=Path)
    p.add_argument("--copy-missing",action="store_true",help="Create missing local copies; never replace a file")
    arg=p.parse_args()
    b.require(PE.is_file() and WIMLIB.is_file(),"Prepare offline PE and wimlib first")
    with tempfile.TemporaryDirectory(dir=b.OUT,prefix="usb-check-") as tmp:
        root=Path(tmp)
        checked_target(root)
        wim=get_install(arg.iso.resolve(strict=True),root) if arg.iso else arg.wim.resolve(strict=True)
        full,pe,dlls=(root/n for n in ("usb-iso","usb-pe","pe-dlls"))
        extract(wim,full,FULL)
        extract(PE,pe,BASE)
        extract(PE,dlls,DLLS)
        b.require(b.sha(full/"ufx01000.sys")==b.UFX_HASH,"Wrong Ufx01000.sys")
        b.require(b.sha(full/"ufxsynopsys.sys")==b.sha(pe/"ufxsynopsys.sys")==b.SYN_HASH,"Wrong controller")
        b.require(b.sha(pe/"usbxhci.inf")==b.HOST_INF_HASH,"Wrong PE host driver")
        b.require(b.sha(pe/"genericusbfn.sys")=="845d8a4b90bc5aef9e369c0afb1f6ed116cb79408e584a31f3da7fae1cff6fa1",
                  "Unexpected PE GenericUsbFn")
        sp.run([b.WIN/"bin"/b.VER/"x64/signtool.exe","verify","/pa",full/"ufx01000.sys"],check=True)
        pending=[]
        count=0
        for folder in (full,pe,dlls):
            dst=b.OUT/folder.name
            checked_target(dst)
            for f in folder.iterdir():
                out=dst/f.name
                if out.exists():
                    b.require(out.resolve().parent==dst and b.sha(out)==b.sha(f),"Different file already exists: "+out.name)
                else:
                    pending.append((f,out))
                count+=1
        print(f"Verified {count} files; {len(pending)} not yet staged.")
        if arg.copy_missing:
            for src,dest in pending:
                dest.parent.mkdir(exist_ok=True)
                with src.open('rb') as i,dest.open("xb") as o: shutil.copyfileobj(i,o)
                b.require(b.sha(dest)==b.sha(src),"Copy verification failed")
            print(f"Copied and rechecked {len(pending)} files.")
if __name__=="__main__":
    main()

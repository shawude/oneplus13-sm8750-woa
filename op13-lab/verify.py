"""Read-only check of a Lab app against the PE DLL set and board build."""
import argparse
import hashlib
from pathlib import Path
import pefile
from build import ROOT, LAN, FILES
from peach_inputs import firmware_bytes

def inspect_app(app, driver, tag=None):
    if tag is None:
        tag=app.parent.parent.name
    def need(test, name):
        if not test:
            raise ValueError(str(name))
    def checkimports(pe):
        return {(lib.dll.decode().lower(), imp.name)
                for lib in pe.DIRECTORY_ENTRY_IMPORT for imp in lib.imports}
    pe=pefile.PE(str(app))
    need(pe.FILE_HEADER.Machine == 0xaa64 and pe.OPTIONAL_HEADER.Subsystem == 2, "Expected ARM64 GUI")
    expected={i:name for i,name in enumerate(FILES,101)}
    resources={r.id:r.directory.entries[0].data.struct
               for t in pe.DIRECTORY_ENTRY_RESOURCE.entries if t.id==10
               for r in t.directory.entries}
    need(set(resources)==set(expected), "Missing or unexpected resources")
    for i,r in resources.items():
        data=driver.read_bytes() if i==101 else firmware_bytes(tag, expected[i], LAN)
        need(pe.get_data(r.OffsetToData,r.Size)==data, f"Mismatch {i}")
    from wifi_catalog import PROFILES
    station=tag in PROFILES and PROFILES[tag].station
    if station:
        from station_package import check_modules
        check_modules()
    exe_imports=checkimports(pe)
    dlls=ROOT/"out"/"pe-dlls"
    for dll in {x[0] for x in exe_imports}:
        folders=[dlls]
        if station and dll in ('setupapi.dll','newdev.dll','cfgmgr32.dll','iphlpapi.dll'):
            folders+=[ROOT/"out/usb-pe",ROOT/"out/net-pe"]
        source=next((p/dll for p in folders if (p/dll).is_file()),None)
        need(source,f"Missing PE module {dll}")
        exp=pefile.PE(str(source),fast_load=True)
        exp.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
        names={x.name for x in exp.DIRECTORY_ENTRY_EXPORT.symbols}
        missing={fn for key,fn in exe_imports if key==dll and fn not in names}
        need(not missing, (dll, missing))
    sys=pefile.PE(str(driver))
    need(sys.FILE_HEADER.Machine==0xaa64 and sys.OPTIONAL_HEADER.Subsystem == 1,"Expected ARM64 driver")
    need(sys.OPTIONAL_HEADER.DATA_DIRECTORY[4].Size>0,"Missing driver signature")
    baseline=pefile.PE(str(LAN/"PianoWcn7860.sys"))
    extra=checkimports(sys)-checkimports(baseline)
    allowed=set()
    if station:
        allowed={("ntoskrnl.exe",b"KeAcquireSpinLockRaiseToDpc"),("ntoskrnl.exe",b"KeReleaseSpinLock"),
                 ("ntoskrnl.exe",b"KeInitializeSpinLock"),("hal.dll",b"KeGetCurrentIrql")}
        for dll in {dll for dll,_ in allowed}:
            with pefile.PE(str(ROOT/"out/usb-pe"/dll),fast_load=True) as image:
                image.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
                exports={x.name for x in image.DIRECTORY_ENTRY_EXPORT.symbols}
                need(all(n in exports for lib,n in allowed if lib==dll),f"Missing radio export {dll}")
    need(extra==allowed,f"Unexpected driver dependencies {extra ^ allowed}")
    print(f"OK: {len(resources)} resources, {len(exe_imports)} WinPE imports, {len(checkimports(sys))} checked driver imports")
    print("SHA256",hashlib.sha256(app.read_bytes()).hexdigest())

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("file",type=Path)
    p.add_argument("driver",type=Path)
    a=p.parse_args()
    inspect_app(a.file,a.driver)

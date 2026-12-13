"""Inspect offline SYSTEM hives and imports only, never touches live driver settings."""
import sys
import hashlib
from pathlib import Path
import pefile

OUT = Path(__file__).resolve().parents[1]/"out"
ISO, PE = OUT/"usb-iso", OUT/"usb-pe"

def inspect_hive(path):
    # Parse bytes of the extracted hive, not a mounted or live Windows registry.
    # RegLoadAppKeyW rejects an offline WIM hive with stale log sequence numbers.
    import io
    if (OUT/"reg-lib/Registry").is_dir(): sys.path.insert(0,str(OUT/"reg-lib"))
    from Registry import Registry
    hive=Registry.Registry(io.BytesIO(path.read_bytes()))
    cs="ControlSet%03d"%hive.open("Select").value("Default").value()
    for item in (r"Services\ufx01000",r"Services\ufxsynopsys",r"Services\QcUsbFnSSFilter",
                 r"Services\genericusbfn",r"Services\USBXHCI",r"Services\UrsSynopsys",
                 r"Services\urscx01000",r"Control\Wdf\Kmdf\UFX\Versions\1\1",r"Control\USBFN"):
        try:
            key=hive.open(cs+"\\"+item)
        except Registry.RegistryKeyNotFoundException:
            print(" ",item,"absent")
            continue
        print(" ",item)
        for value in key.values():
            if value.name() in ("ImagePath","Group","Start","Type","ErrorControl","DependOnService","CurrentConfiguration","Service"):
                print("   ",value.name(),str(value.value())[:240])

def check_imports(file):
    pe=pefile.PE(str(file),fast_load=True)
    if pe.FILE_HEADER.Machine!=0xaa64:
        raise ValueError("Expected ARM64")
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_IMPORT']])
    print(file.name,hashlib.sha256(file.read_bytes()).hexdigest())
    for table in pe.DIRECTORY_ENTRY_IMPORT:
        name=table.dll.decode()
        fn=PE/name
        if not fn.is_file(): raise FileNotFoundError(fn)
        dep=pefile.PE(str(fn),fast_load=True)
        dep.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXPORT']])
        syms={i.name for i in dep.DIRECTORY_ENTRY_EXPORT.symbols}
        missing=[i.name for i in table.imports if i.name not in syms]
        print(" ",name,len(table.imports),"missing",missing)
        if missing: raise ValueError(f"Missing imports: {name}")

if __name__=="__main__":
    for f in (ISO/"ufx01000.sys",PE/"ufxsynopsys.sys",PE/"genericusbfn.sys"):
        check_imports(f)
    for root in (ISO, PE):
        print(root.name)
        inspect_hive(root/"SYSTEM")

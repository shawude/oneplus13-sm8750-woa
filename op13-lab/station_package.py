"""Inputs for the opt-in station UI. Only local builds and offline PE copies."""
from pathlib import Path
import hashlib
import shutil
import subprocess as sp

LAB=Path(__file__).resolve().parent
BASE=LAB.parent/"WOA-Driver-Piano/PianoWcn7860/out/net-q33/package"
LIBS=LAB/"out/net-pe"
MODULES={
    r"\Windows\System32\drivers\ndis.sys":"f59453164675be75f823fc5cde52fb7ba13a228e90a2486c1a8faf3b6d41ea9f",
    r"\Windows\System32\iphlpapi.dll":"5018db75542d20979508168e796c2ff7b58e3d64e9827aad527a138b31cc4877",
}
FILES={
    "Op13Net.cat":"19b846faf00300858a3b38b58d3889870fe6c71ada450fe2e3ad7e019ccad26e",
    "Op13Net.inf":"ff0fcabf94eba49b1302aff1419e33fc07ce76f164d111ec6f4af749589c7d0e",
    "Op13Net.sys":"4a8fa07147c13a8af50355ddd2293a837ce934365193b951d216441e21e42cd8",
}
def match(path,pin):
    if path.is_symlink() or not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest()!=pin:
        raise ValueError(f"Unexpected local network component {path.name}")

def check_modules():
    for target,pin in MODULES.items():
        match(LIBS/Path(target).name,pin)

def write_header(out):
    check_modules()
    rows=[]
    for name,pin in FILES.items():
        match(BASE/name,pin)
        rows.append('    {L"X:\\\\Op13Net\\\\'+name+'","'+pin+'"},')
    (out/"station_pins.h").write_text("\n".join(rows)+"\n",encoding="ascii")

def stage(out):
    folder=out/"station"
    folder.mkdir()
    commands,expected=[],{}
    for name,pin in FILES.items():
        match(BASE/name,pin)
        target=folder/name
        shutil.copyfile(BASE/name,target)
        match(target,pin)
        dest="\\Op13Net\\"+name
        commands.append(f"add station\\{name} {dest}")
        expected[dest]=target
    return commands,expected

if __name__=="__main__":
    wim=LAB/"out/pe-offline-01/boot.wim"
    exe=LAB.parent/"downloads/wimlib/wimlib-imagex.exe"
    if not LIBS.exists():
        LIBS.mkdir()
        sp.run([exe,"extract",wim,"1",*MODULES,"--dest-dir="+str(LIBS),"--no-acls","--no-attributes"],
               check=True,stdout=sp.PIPE)
    check_modules()
    print("OK: NDIS and IP Helper from PE 01")

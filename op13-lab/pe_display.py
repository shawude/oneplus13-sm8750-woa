"""Set the display scale in two private PE hive copies. Never opens a live registry root."""
import ctypes as c
from ctypes import wintypes as w
from contextlib import contextmanager
import hashlib
from pathlib import Path
import subprocess

HIVES = {
    r"\Windows\System32\config\DEFAULT":"56c0eb0d6e60b893c21e2cd56b0dded71670dcf7160a849f620191ee4725ca9d",
    r"\Users\Default\NTUSER.DAT":"8d4210902f1bfe7ada620a6d1dfe435496b1b907c811583a99486c7faccdb35e",
}
SHELL = r"\Program Files\WinXShell\WinXShell.exe"
SHELL_SHA = "84e6704537d29323ce583c088630b7c90970bac1a7b9f4ea248aa8866d5bfb50"
VALUES = {"Win8DpiScaling":1, "LogPixels":240}
DESKTOP = r"Control Panel\Desktop"
H, D, S = c.c_void_p, w.DWORD, w.LPCWSTR


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def checked(rc):
    if rc:
        raise c.WinError(rc)


class Offline:
    def __init__(self):
        # LOAD_LIBRARY_SEARCH_SYSTEM32, never load a DLL from the input image.
        dll=c.WinDLL("offreg.dll",winmode=0x800)
        def fn(name,*args):
            f=getattr(dll,name)
            f.argtypes=args
            f.restype=D
            return f
        self.load=fn("OROpenHive",S,c.POINTER(H))
        self.save=fn("ORSaveHive",H,S,D,D)
        self.close=fn("ORCloseHive",H)
        self.open=fn("OROpenKey",H,S,c.POINTER(H))
        self.done=fn("ORCloseKey",H)
        self.set=fn("ORSetValue",H,S,D,H,D)
        self.get=fn("ORGetValue",H,S,S,c.POINTER(D),H,c.POINTER(D))

    @contextmanager
    def desktop(self,path):
        root=H()
        checked(self.load(str(path),c.byref(root)))
        try:
            key=H()
            checked(self.open(root,DESKTOP,c.byref(key)))
            try:
                yield root,key
            finally:
                checked(self.done(key))
        finally:
            checked(self.close(root))

    def verify(self,path):
        with self.desktop(path) as (_,key):
            for name,want in VALUES.items():
                kind,value,size=D(),D(),D(4)
                checked(self.get(key,None,name,c.byref(kind),c.byref(value),c.byref(size)))
                if (kind.value,size.value,value.value)!=(4,4,want):
                    raise ValueError(f"Unexpected {name} in {path.name}")

    def render(self,source,target,want):
        if (source.is_symlink() or target.exists() or target.is_symlink() or
                source.resolve()==target.resolve() or want not in HIVES.values() or digest(source)!=want):
            raise ValueError("Unexpected base hive or output name")
        with self.desktop(source) as (root,key):
            for name,n in VALUES.items():
                value=D(n)
                checked(self.set(key,name,4,c.byref(value),4))
            checked(self.save(root,str(target),10,0))
        if digest(source)!=want:
            raise ValueError("Base hive changed")
        self.verify(target)


def display_files(out,wim,tool):
    out=Path(out).resolve()
    original=out/"display-base"
    updated=out/"display-250"
    original.mkdir()
    updated.mkdir()
    subprocess.run([tool,"extract",wim,"1",*HIVES,SHELL,"--dest-dir=display-base","--no-acls","--no-attributes"],
                   cwd=out,check=True,stdout=subprocess.PIPE)
    if digest(original/Path(SHELL).name)!=SHELL_SHA:
        raise ValueError("Unexpected PE display utility")
    reg=Offline()
    commands,expected=[],{}
    for path,pin in HIVES.items():
        leaf=Path(path).name
        reg.render(original/leaf,updated/leaf,pin)
        commands.append(f'add display-250\\{leaf} {path}')
        expected[path]=updated/leaf
    print("Verified PE desktop scale in DEFAULT and NTUSER.DAT: 240 DPI (250%)")
    return commands,expected

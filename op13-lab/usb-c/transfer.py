"""One-file transfer for the designated OP13 PE test stick only. Never overwrites."""
import ctypes as c
from ctypes import wintypes as w
import hashlib
import os
from pathlib import Path
import shutil
import string

BUILD="C8"
FILENAME=f"USB直连-{BUILD}.exe"
SHA="f5bd989f86c18624a47539ef93fc3b007489321933d752b185f598c9f69a3bbc"
PACKAGE=Path(__file__).resolve().parents[1]/"out"/BUILD/(BUILD+".exe")
VOLUME=os.environ.get("OP13_USB_VOLUME","").strip()
MARKERS={
    "OP13-WiFi.exe":"eab7207bc206767cb87b9af197f1f6aa0317ea3a96e17fa8fb97ea0f434931d0",
    "C1.exe":"a95466a526f189356d9bb53ed64a51fae9a35614831b4ca3ddc2f75e3adf52fb",
}
def require(test,what):
    if not test: raise ValueError(what)
def digest(p):
    if not p.is_file() or p.is_symlink() or p.stat().st_size>12*1024*1024:
        raise ValueError("文件不匹配："+str(p))
    with p.open("rb") as f: return hashlib.file_digest(f,"sha256").hexdigest()
def find_stick():
    require(bool(VOLUME),"Set OP13_USB_VOLUME before selecting a test drive.")
    k=c.WinDLL("kernel32",use_last_error=True)
    volume=k.GetVolumeNameForVolumeMountPointW
    volume.argtypes=(w.LPCWSTR,w.LPWSTR,w.DWORD)
    volume.restype=w.BOOL
    kind=k.GetDriveTypeW
    kind.argtypes=(w.LPCWSTR,)
    kind.restype=w.UINT
    candidates=[]
    for letter in string.ascii_uppercase:
        root=letter+":\\"
        if kind(root)!=2: continue
        buf=c.create_unicode_buffer(128)
        if volume(root,buf,len(buf)) and buf.value.casefold()==VOLUME.casefold():
            candidates.append(Path(root))
    require(len(candidates)==1,"请接回本次使用的 OP13 U 盘。未检测到唯一匹配的可移动卷。")
    return candidates[0]
def source(wifi=False):
    if wifi:
        import sys
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
        import wifi_release as rel
        return rel.APP,rel.APP_HASH,rel.TAG+".exe"
    return PACKAGE,SHA,FILENAME

def check(wifi=False):
    app,expected,name_on_disk=source(wifi)
    require(digest(app)==expected,"电脑上的测试包已变化。")
    root=find_stick()
    folder=root/"OP13"
    require(folder.is_dir() and not folder.is_symlink() and not folder.is_junction()
            and folder.resolve()==folder,"U 盘目录不符。")
    for name,sha in MARKERS.items():
        require(digest(folder/name)==sha,"旧版标记不匹配，请确认是原来的 U 盘。")
    target=folder/name_on_disk
    if target.exists():
        require(digest(target)==expected,"已存在同名但内容不同的文件，停止。")
    else:
        require(shutil.disk_usage(root).free>250*1024**2,"U 盘空间不足。")
    return target

def copy_verified(target,wifi=False):
    app,expected,_=source(wifi)
    require(target==check(wifi),"U 盘已变化。")
    if target.exists():
        require(digest(target)==expected,"目标文件已变化。")
        return False
    data=app.read_bytes()
    require(hashlib.sha256(data).hexdigest()==expected,"源文件已变化。")
    require(target==check(wifi),"U 盘已变化。")
    with target.open("xb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    require(target==check(wifi) and digest(target)==expected,"U 盘回读校验失败。")
    return True

def ask(wifi=False):
    target=check(wifi)
    if target.exists():
        print("U 盘已有一致的版本，校验通过。")
        return True
    print("将只新增",target,"，不覆盖现有文件。")
    if input("确认写入请输入 Y：").strip().lower()!="y": return False
    copy_verified(target,wifi)
    print("已复制并回读校验：",target)
    return True

if __name__=="__main__":
    try:
        ask()
    except (ValueError,OSError) as e:
        raise SystemExit(f"已停止：{e}")

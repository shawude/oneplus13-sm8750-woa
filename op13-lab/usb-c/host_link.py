"""Receive a single OP13 lab report over the private WinUSB interface; no driver install."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from datetime import datetime
from pathlib import Path
import re
import sys
import time
from uuid import UUID

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "out" / "usb-reports"
PC_GUID = "{81084C64-041B-472D-9D85-834F35F8614D}"
# Private testing VID/PID is NOT unique. Always require our custom GUID as well.
INSTANCE = r"usb\vid_1209&pid_0001"
PATH = re.compile(re.escape(r"\\?\usb#vid_1209&pid_0001") + r"(?:&mi_00)?#[a-z0-9&._-]+#"
                  + re.escape(PC_GUID), re.I | re.ASCII)
HEADER = b"OP13-LINK/1\nDEVICE: OP13 WinPE ARM64\n"
ACK = b"OP13-ACK/1\n"
REPORT_LEN = 4095
ALLOWED = (b"htt_probe ",b"htt_sample ",b"htt_cfg ",b"htt_sel ",b"rx_fill ",
           b"[wifi] stage4_scan ",b"[wifi] scan_done ",b"[wifi] stat stage=",b"[wifi] lab profile=",
           b"stuck: ce3 src ",b"stuck: ce4 src ",b"stuck: wmi credits ",b"wifi: scan request failed:",
           b"wmi command ",b"failed to submit WMI_VDEV_CREATE_CMDID",b"[wifi] nw_wifi_start rc=")

def parse(data):
    if len(data) != REPORT_LEN:
        raise ValueError("Wrong USB report length")
    text = data.rstrip(b"\0")
    if not text.startswith(HEADER) or not text.endswith(b"END\n"):
        raise ValueError("Wrong OP13 header or trailing marker")
    content = text[len(HEADER):-4]
    if content and not content.endswith(b"\n"):
        raise ValueError("Truncated record")
    if any(v != 10 and not 32 <= v <= 126 for v in content):
        raise ValueError("Non-printable bytes")
    for line in content.splitlines():
        if len(line)>180 or not line.startswith(ALLOWED):
            raise ValueError("Unknown record")
    return text

def persist(body, folder):
    folder.mkdir(parents=True,exist_ok=True)
    if folder.resolve() != folder or folder.is_symlink() or folder.is_junction():
        raise ValueError("Unexpected output folder")
    path = folder / (datetime.now().strftime("%Y%m%d-%H%M%S-%f") + ".txt")
    with path.open("xb") as f:
        f.write(body)
    if path.read_bytes()!=body:
        raise OSError("Readback error")
    return path

P=c.POINTER
ptr=c.c_void_p
u8=c.c_ubyte
u32=c.c_uint32
class GUID(c.Structure):
    _fields_=[("a",u32),("b",c.c_ushort),("d",c.c_ushort),("tail",u8*8)]
class Interface(c.Structure):
    _fields_=[(k,u8) for k in ("length","type","index","alt","count","cls","subclass","protocol","string")]
class Pipe(c.Structure):
    _fields_=[("type",u32),("id",u8),("max",c.c_uint16),("interval",u8)]

def api(dll,name,rtype,*args):
    fn=getattr(dll,name)
    fn.argtypes=list(args)
    fn.restype=rtype
    return fn

def check(ok, what):
    if not ok:
        n=c.get_last_error()
        raise OSError(n, f"{what} ({n}): {c.FormatError(n).strip()}")

def pipes(desc,pair):
    if (desc.length,desc.type,desc.alt,desc.count,desc.cls,desc.subclass,desc.protocol)!=(9,4,0,2,255,0,0):
        raise ValueError("Unexpected USB interface")
    if len(pair)!=2 or any(p.type!=2 or p.max not in (8,16,32,64,512,1024)
                          or p.id & 0x70 or not p.id & 0x0f for p in pair):
        raise ValueError("Unexpected endpoints")
    by_direction={bool(p.id & 0x80):p.id for p in pair}
    if len(by_direction)!=2: raise ValueError("Missing bulk pipe")
    return by_direction[True],by_direction[False]

class Link:
    def __init__(self):
        cm=c.WinDLL("cfgmgr32.dll",use_last_error=True)
        usb=c.WinDLL("winusb.dll",use_last_error=True)
        k=c.WinDLL("kernel32.dll",use_last_error=True)
        self.guid=GUID.from_buffer_copy(UUID(PC_GUID).bytes_le)
        self.size=api(cm,"CM_Get_Device_Interface_List_SizeW",u32,P(u32),P(GUID),w.LPCWSTR,u32)
        self.paths=api(cm,"CM_Get_Device_Interface_ListW",u32,P(GUID),w.LPCWSTR,w.LPWSTR,u32,u32)
        self.ids=api(cm,"CM_Get_Device_ID_ListW",u32,w.LPCWSTR,w.LPWSTR,u32,u32)
        self.locate=api(cm,"CM_Locate_DevNodeW",u32,P(u32),w.LPCWSTR,u32)
        self.status=api(cm,"CM_Get_DevNode_Status",u32,P(u32),P(u32),u32,u32)
        self.create=api(k,"CreateFileW",w.HANDLE,w.LPCWSTR,u32,u32,ptr,u32,u32,w.HANDLE)
        self.close=api(k,"CloseHandle",w.BOOL,w.HANDLE)
        self.init=api(usb,"WinUsb_Initialize",w.BOOL,w.HANDLE,P(ptr))
        self.free=api(usb,"WinUsb_Free",w.BOOL,ptr)
        self.interface=api(usb,"WinUsb_QueryInterfaceSettings",w.BOOL,ptr,u8,P(Interface))
        self.pipe=api(usb,"WinUsb_QueryPipe",w.BOOL,ptr,u8,u8,P(Pipe))
        self.policy=api(usb,"WinUsb_SetPipePolicy",w.BOOL,ptr,u8,u32,u32,ptr)
        self.read=api(usb,"WinUsb_ReadPipe",w.BOOL,ptr,u8,ptr,u32,P(u32),ptr)
        self.write=api(usb,"WinUsb_WritePipe",w.BOOL,ptr,u8,ptr,u32,P(u32),ptr)

    def interfaces(self):
        size=u32()
        rc=self.size(c.byref(size),c.byref(self.guid),None,0)
        if rc or not 0<size.value<=65536: raise OSError(f"Interface size: {rc}")
        buf=c.create_unicode_buffer(size.value)
        rc=self.paths(c.byref(self.guid),None,buf,len(buf),0)
        if rc==26: return [] # list changed; query again during the next poll
        if rc: raise OSError(f"Interface list: {rc}")
        return [x for x in buf[:].split("\0") if PATH.fullmatch(x)]

    def presence(self):
        # PnP status only. Ignore unrelated devices and never print identifiers.
        buf=c.create_unicode_buffer(65536)
        if self.ids("USB",buf,len(buf),0x101): return ()
        summary=[]
        for s in buf[:].lower().split("\0"):
            if s.startswith((INSTANCE+"\\",INSTANCE+"&mi_00\\")): label="1209:0001"
            elif s.startswith("usb\\vid_0000&pid_"): label="枚举异常"
            else: continue
            dev,dn,problem=u32(),u32(),u32()
            if not self.locate(c.byref(dev),s,0) and not self.status(c.byref(dn),c.byref(problem),dev,0):
                summary.append((label,problem.value))
        return tuple(sorted(summary))

    def receive(self,path,folder=OUT):
        if not PATH.fullmatch(path): raise ValueError("Not our USB interface")
        f=self.create(path,0xc0000000,3,None,3,0x40000000,None)
        check(f and f!=ptr(-1).value,"CreateFile")
        handle=ptr()
        try:
            check(self.init(f,c.byref(handle)),"WinUSB init")
            d=Interface()
            check(self.interface(handle,0,c.byref(d)),"Query interface")
            pair=[Pipe(),Pipe()]
            for i,p in enumerate(pair): check(self.pipe(handle,0,i,c.byref(p)),"Query pipe")
            ep_in,ep_out=pipes(d,pair)
            timeout=u32(6000)
            for ep in (ep_in,ep_out):
                check(self.policy(handle,ep,3,c.sizeof(timeout),c.byref(timeout)),"Timeout policy")
            data=c.create_string_buffer(4096)
            n=u32()
            check(self.read(handle,ep_in,data,len(data),c.byref(n),None),"Report read")
            body=parse(data.raw[:n.value])
            path=persist(body,folder)
            print("已接收并校验：",path,flush=True)
            ack=c.create_string_buffer(ACK)
            check(self.write(handle,ep_out,ack,len(ACK),c.byref(n),None),"ACK write")
            if n.value!=len(ACK): raise OSError("Incomplete USB ACK")
            return path
        finally:
            if handle.value: self.free(handle)
            self.close(f)

def listen(seconds):
    link=Link()
    end=time.monotonic()+seconds
    previous=link.presence()
    print("等待 OP13 USB-C 直连。只收本次测试报告，验证后返回固定确认。",flush=True)
    if previous: print("起始 USB 状态（不作为新连接）：",previous,flush=True)
    error=""
    while time.monotonic()<end:
        now=link.presence()
        if now!=previous:
            print(datetime.now().strftime("%H:%M:%S"),"USB 状态变化：",now,flush=True)
            previous=now
        devices=link.interfaces()
        if len(devices)>1: raise ValueError("检测到多个同名测试接口，已停止。")
        if devices:
            try:
                result=link.receive(devices[0])
            except OSError as e:
                if str(e)!=error:
                    error=str(e)
                    print("等待 USB 接口就绪：",e,flush=True)
            else:
                print("已向手机发送 ACK。请以手机显示双向通过为准。",flush=True)
                print(result.read_text(encoding="ascii"),flush=True)
                return True
        time.sleep(.65)
    print("本次等待结束，未完成 USB 报告收发。")
    return False

def self_test():
    import tempfile
    if (c.sizeof(GUID),c.sizeof(Interface),c.sizeof(Pipe),Pipe.max.offset)!=(16,9,12,6):
        raise ValueError("Structure layout")
    link=Link()
    path=r"\\?\usb#vid_1209&pid_0001#6&384&0&8#"+PC_GUID
    assert PATH.fullmatch(path) and PATH.fullmatch(path.replace("#6&","&mi_00#6&").upper())
    for bad in [path+"x",path.replace("1209","1208"),path.replace("8108","8107"),path.replace("#6&","&mi_01#6&")]:
        assert not PATH.fullmatch(bad)
    desc=Interface(9,4,0,0,2,255,0,0,0)
    a,b=Pipe(2,0x81,512,0),Pipe(2,0x02,512,0)
    assert pipes(desc,[b,a])==(129,2)
    for pair in [[a,a],[b,b],[a],[a,Pipe(2,0,64,0)],[a,Pipe(3,2,64,1)]]:
        try: pipes(desc,pair)
        except ValueError: pass
        else: raise AssertionError("Accepted wrong pipe")
    for body in [HEADER+b"END\n",HEADER+b"[wifi] stat stage=5 scans=0 bss=0 err=-11\nEND\n"]:
        assert parse(body.ljust(4095,b"\0"))==body
    for bad in [b"bad",HEADER+b"END",HEADER+b"unknown\nEND\n",HEADER+b"htt_sample xxx\0y\nEND\n",
                HEADER+b"htt_sample "+b"a"*181+b"\nEND\n",HEADER+b"END\nmore",HEADER+b"htt_probe xEND\n"]:
        try: parse(bad.ljust(4095,b"\0"))
        except ValueError: pass
        else: raise AssertionError("Accepted bad USB packet")
    with tempfile.TemporaryDirectory() as tmp:
        assert persist(body,Path(tmp).resolve()).read_bytes()==body
    assert len(ACK)==11
    print("PASS WinUSB ABI, discovery filter, endpoint pair, report parser and disk readback.")
    print("Current custom interfaces (not opened):",len(link.interfaces()),"Status:",link.presence())

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--test",action="store_true")
    p.add_argument("--wait",type=int,default=300)
    opt=p.parse_args()
    if not 1<=opt.wait<=7200: p.error("--wait 1..7200")
    try:
        if opt.test: self_test()
        else: sys.exit(0 if listen(opt.wait) else 1)
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError,ValueError) as e:
        raise SystemExit(str(e))

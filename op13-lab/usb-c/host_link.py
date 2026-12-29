"""Receive OP13 reports over WinUSB. Retain the complete C6-C9 sample series."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from datetime import datetime
from pathlib import Path
import re
import secrets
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
NEXT = b"OP13-NEXT/1 "
C5 = re.compile(rb"usb_c5 round=(0|[1-9][0-9]?) echo=([0-9A-F]{8}) "
                rb"speed=(0|[1-9][0-9]{0,2}) events=(0|[1-9][0-9]{0,9})")
C6 = re.compile(C5.pattern.replace(b"usb_c5 ", b"usb_c6 ") +
                rb" sys=(unknown|[a-f0-9]{64}) running=([01])")
Q3 = re.compile(rb"wifi_q3 source=([0-3]) state=([0-4]) win32=([0-9]{1,10}) stage=([0-9]{1,2}) "
                rb"scans=([0-9]{1,6}) bss=(-1|[0-9]{1,5}) err=(-?[0-9]{1,10})")
C7 = re.compile(C6.pattern.replace(b"usb_c6 ",b"usb_c7 "))
C8 = re.compile(C6.pattern.replace(b"usb_c6 ",b"usb_c8 "))
C9 = re.compile(C6.pattern.replace(b"usb_c6 ",b"usb_c9 ") + rb" retry=([0-4])")
Q4 = re.compile(Q3.pattern.replace(b"wifi_q3 ",b"wifi_q4 "))
MAX_SAMPLES = 20
REPORT_LEN = 4095
ALLOWED = (b"htt_probe ",b"htt_sample ",b"htt_cfg ",b"htt_sel ",b"rx_fill ",
           b"[wifi] stage4_scan ",b"[wifi] scan_done ",b"[wifi] stat stage=",b"[wifi] lab profile=",
           b"stuck: ce3 src ",b"stuck: ce4 src ",b"stuck: wmi credits ",b"wifi: scan request failed:",
           b"wmi command ",b"failed to submit WMI_VDEV_CREATE_CMDID",b"[wifi] nw_wifi_start rc=",
           b"wifi: add interface failed:",b"failed to create WMI vdev ")

def _decode_frame(data):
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
    lines = content.splitlines()
    sample = None
    if lines and lines[0].startswith(b"usb_c"):
        version = {b"usb_c6":C6,b"usb_c7":C7,b"usb_c8":C8,b"usb_c9":C9}.get(lines[0].split(b" ",1)[0],C5)
        m = version.fullmatch(lines.pop(0))
        if not m or len(text) == REPORT_LEN:
            raise ValueError("Invalid USB sample header")
        index, echo, speed, events = int(m[1]), m[2], int(m[3]), int(m[4])
        if (index >= MAX_SAMPLES or speed > 255 or events > 0xffffffff or
                (index == 0) != (echo == b"00000000")):
            raise ValueError("Invalid USB sample fields")
        sample = index, echo
        if version in (C6,C7,C8,C9) and lines and lines[0].startswith(b"wifi_q"):
            q=(Q4 if version in (C7,C8,C9) else Q3).fullmatch(lines.pop(0))
            if not q: raise ValueError("Invalid Wi-Fi snapshot")
            _,state,code,stage,scans,bss,err=map(int,q.groups())
            if (code>0xffffffff or stage>32 or scans>100000 or bss>65535 or not -2**31<=err<2**31 or
                    state==1 and (stage<6 or not scans or bss<0 or err or code)):
                raise ValueError("Inconsistent Wi-Fi snapshot")
    for line in lines:
        if b"usb_c" in line:
            raise ValueError("Unexpected USB sample marker")
        if len(line)>180 or not line.startswith(ALLOWED):
            raise ValueError("Unknown record")
    return text, sample

def parse(data):
    # Archive viewing checks framing. Only a live exchange can check the echo.
    return _decode_frame(data)[0]

def _check_samples(samples):
    if type(samples) is not int or not 2 <= samples <= MAX_SAMPLES:
        raise ValueError(f"--samples 2..{MAX_SAMPLES}")

def _challenge(used):
    # Fresh within this exchange. The echo tests transport, not identity.
    for _ in range(32):
        nonce = f"{secrets.randbelow(0xffffffff)+1:08X}".encode("ascii")
        if nonce not in used:
            used.add(nonce)
            return nonce
    raise OSError("Unable to generate a fresh USB challenge")

class ExchangeError(OSError):
    """The phone has sent a frame. Reopening now would lose the current round."""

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

def persist_series(frames, folder):
    """An incomplete series never appears as a successful top-level report."""
    folder.mkdir(parents=True, exist_ok=True)
    if folder.resolve()!=folder or folder.is_symlink() or folder.is_junction():
        raise ValueError("Unexpected output folder")
    series = folder / (datetime.now().strftime("%Y%m%d-%H%M%S-%f") + ".frames")
    series.mkdir()
    for index, body in enumerate(frames):
        path=series / f"{index:02d}.txt"
        with path.open("xb") as f:
            f.write(body)
        if path.read_bytes()!=body:
            raise OSError(f"第 {index} 帧回读不一致")
    print("已逐帧保存并核对",series,flush=True)

def scan_detail(rows):
    """Describe one failed attempt using only records available in this frame."""
    samples=[]
    for row in rows:
        if row.startswith(b"rx_fill scan_pt=0 "):
            samples=[]
        if row.startswith(b"rx_fill "):
            samples.append(row)
    submit=None
    stalled=None
    start=None
    for row in samples:
        m=re.fullmatch(rb"rx_fill stalled=([0-9]{1,3}) sel=([01]) hp=([0-9]{1,9}) tp=([0-9]{1,9})",row)
        if m and m[3]!=m[4]:
            stalled=m
        m=re.fullmatch(rb"rx_fill scan_submit rc=(-?[0-9]{1,10}) cr=-?[0-9]{1,6}",row)
        if m:
            submit=int(m[1])
        m=re.fullmatch(rb"rx_fill scan_pt=2 rc=([01]) cr=-?[0-9]+ ce2=\d+/\d+ ev=\d+ last=[0-9a-fA-F]+ "
                       rb"raw=(\d+) bad=(\d+) other=(\d+) map=(\d+) mask=[0-9a-fA-F]+ reason=\d+ mgmt=\d+",row)
        if m:
            start=tuple(map(int,m.groups()))
    if stalled and submit is None and start is None:
        ring,sel,head,tail=map(int,stalled.groups())
        part="过滤器" if sel else "队列"
        return f"等待{part} {ring} 配置超时，CE4 为 {head}/{tail}。本帧未见扫描提交记录。"
    if stalled or submit is None:
        return ""
    if submit:
        return f"提交扫描请求失败，返回 {submit}。"
    if start is None:
        return "扫描请求已提交，本帧没有启动确认记录。"
    ack,raw,bad,other,mapped=start
    if bad+other+mapped!=raw:
        return ""
    if not ack and not raw:
        return "扫描请求已提交，等待启动时没有收到扫描事件。"
    if not ack:
        return f"启动未确认。收到 {raw} 个扫描事件，解析失败 {bad} 个，接口未匹配 {other} 个。"
    return "已收到扫描启动确认，请检查后续完成状态。"


def wifi_info(body):
    line=body.splitlines()[2]
    m=C9.fullmatch(line) or C8.fullmatch(line) or C7.fullmatch(line) or C6.fullmatch(line)
    if not m:
        return ""
    digest=m[5].decode()
    status="服务运行中" if m[6]==b"1" else "未确认服务在运行"
    if digest=="unknown": name="未读到 Wi-Fi 驱动文件，可单独验证 USB"
    elif digest=="0bf0cffc217a965f09ef2cd9ad4603d3d39ea1f93face4ac5ecce041e91ba278":
        name="Q19 分段核对无线控制回复"
    elif digest=="d4a654fabdb2ce51de1a5bd971814cbf708f2533980b66bb380357d82cb282aa":
        name="Q18 逐队列确认与固件回显"
    elif digest=="415ba4067d2fccb058723890b7cd5f5b4c408c468a40433ed562d7e44429833b":
        name="Q17 核对控制回复长度和三条队列进度"
    elif digest=="5b03b305984f6c7c575b256f483e426e4cd83fe104d93f1b15516f61be0bb70a":
        name="Q16 本机原版板级配置和规则库"
    elif digest=="40f898d1ec2ae767537fc2d23c6ab7ea735cc31695587f21aca7da9006149591":
        name="Q15 接收配置完成后再投放缓冲区"
    elif digest=="44b7786776f354777c1113dc1e120cb9bac9edf7b2962b8ff85e6520081a99bf":
        name="Q14 缩小接收队列并检查命令消费"
    elif digest=="430af5bf26ffc7fbcd9dc47dcd887549d6aec9d18a937ba21d087e9636a02576":
        name="Q13 扫描事件与完整接收队列"
    elif digest=="4685cbfec81d614e9e2751bb32bad7a3907a9be006e9a8f432c7dac60d4221ef":
        name="Q12 建好扫描接口再配置接收队列"
    elif digest=="92afc1ce53cf2f1914e99ac6c28b6ea8613049dc673526ebba595a413422f283":
        name="Q11 写指针表单独分配一页"
    elif digest=="898db7f916508dd0b756f6a66263d1d9b302047aec426284aecf7a225d97ba23":
        name="Q10 等待双频模式确认"
    elif digest=="5698b3130d785a13a5fc42dbdcdb7026acccaf1c76c9d0f6d6af35c0c0ec5639":
        name="Q9 扫描前补充接收缓冲区"
    elif digest=="4212330b8d0fe58d5fe4b2facbe2310ced6881ff2237b37603c4b2c0c680e486":
        name="Q8 WMI 回复队列"
    elif digest=="6faf2f9afd86059f5b9d1398f7767db7aa69f669343e51c4c20c9c62258aea5a":
        name="Q7 首批 256 项"
    elif digest=="0a89167a94662062bd340d48a11cfc857308bf3cf27c2dfb1df8969c8a9daff8":
        name="Q6 分批补充接收缓冲区"
    elif digest=="9e1340f2fa12dc0d02cc329f4d3e6964a7057413d6b30d39ec9ca7f328ed24bf":
        name="Q5 顺序修复内核"
    elif digest=="c2a809d9ca8560f112ad4ebd57bdf49e7bc67f2f0b4055afe4725812c3d68194":
        name="Q4 轮询版内核"
    elif digest=="ae289094f2eb82a099c96c2d7e5e8c693c446f94e6efa252ac32b64e6254a5ca":
        name="Q2 内核"
    elif digest=="89ebd37262a0312e7eeefe388325f0e9b6d843be64f7e88a1899f7f35526af87":
        name="旧包，不能计作新版实测"
    else: name="其他版本"
    info=f"X: 驱动文件 {digest[:8]}（{name}），{status}。"
    if m.re is C9:
        retry=("未触发","已释放","已重新请求","已停止","已重新生效")[int(m[7])]
        info+=f" C9 会话重试{retry}。"
    for row in body.splitlines()[3:4]:
        app="Q4" if line.startswith((b"usb_c7 ",b"usb_c8 ",b"usb_c9 ")) else "Q3"
        q=(Q4 if app=="Q4" else Q3).fullmatch(row)
        if not q: break
        source,state,code,stage,scans,bss,err=map(int,q.groups())
        start=("未加载","本次已启动包内驱动","只读已有驱动","已释放文件，未启动")[source]
        verdict=("尚未结束","扫描完成","测试失败","记录不完整","扫描中止")[state]
        count=str(bss) if bss>=0 else "未知"
        if digest=="9e1340f2fa12dc0d02cc329f4d3e6964a7057413d6b30d39ec9ca7f328ed24bf": app="Q5"
        if digest=="0a89167a94662062bd340d48a11cfc857308bf3cf27c2dfb1df8969c8a9daff8": app="Q6"
        if digest=="6faf2f9afd86059f5b9d1398f7767db7aa69f669343e51c4c20c9c62258aea5a": app="Q7"
        if digest=="4212330b8d0fe58d5fe4b2facbe2310ced6881ff2237b37603c4b2c0c680e486": app="Q8"
        if digest=="5698b3130d785a13a5fc42dbdcdb7026acccaf1c76c9d0f6d6af35c0c0ec5639": app="Q9"
        if digest=="898db7f916508dd0b756f6a66263d1d9b302047aec426284aecf7a225d97ba23": app="Q10"
        if digest=="92afc1ce53cf2f1914e99ac6c28b6ea8613049dc673526ebba595a413422f283": app="Q11"
        if digest=="4685cbfec81d614e9e2751bb32bad7a3907a9be006e9a8f432c7dac60d4221ef": app="Q12"
        if digest=="430af5bf26ffc7fbcd9dc47dcd887549d6aec9d18a937ba21d087e9636a02576": app="Q13"
        if digest=="44b7786776f354777c1113dc1e120cb9bac9edf7b2962b8ff85e6520081a99bf": app="Q14"
        if digest=="40f898d1ec2ae767537fc2d23c6ab7ea735cc31695587f21aca7da9006149591": app="Q15"
        if digest=="5b03b305984f6c7c575b256f483e426e4cd83fe104d93f1b15516f61be0bb70a": app="Q16"
        if digest=="415ba4067d2fccb058723890b7cd5f5b4c408c468a40433ed562d7e44429833b": app="Q17"
        if digest=="d4a654fabdb2ce51de1a5bd971814cbf708f2533980b66bb380357d82cb282aa": app="Q18"
        if digest=="0bf0cffc217a965f09ef2cd9ad4603d3d39ea1f93face4ac5ecce041e91ba278": app="Q19"
        info+=f"\n{app} {start}，{verdict}。阶段 {stage}，扫描 {scans} 次，热点 {count}，错误 {err}，Win32 {code}。"
        if source==1 and state in (2,4) and not code:
            detail=scan_detail(body.splitlines()[4:-1])
            if detail: info+="\n"+detail
    return info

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

    def interfaces(self,pattern=PATH):
        size=u32()
        rc=self.size(c.byref(size),c.byref(self.guid),None,0)
        if rc or not 0<size.value<=65536: raise OSError(f"Interface size: {rc}")
        buf=c.create_unicode_buffer(size.value)
        rc=self.paths(c.byref(self.guid),None,buf,len(buf),0)
        if rc==26: return [] # list changed; query again during the next poll
        if rc: raise OSError(f"Interface list: {rc}")
        return [x for x in buf[:].split("\0") if pattern.fullmatch(x)]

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

    def _read_frame(self,handle,ep_in):
        data=c.create_string_buffer(REPORT_LEN+1)
        n=u32()
        check(self.read(handle,ep_in,data,len(data),c.byref(n),None),"Report read")
        return _decode_frame(data.raw[:n.value])

    def _send(self,handle,ep_out,message,kind):
        n=u32()
        buf=c.create_string_buffer(message)
        check(self.write(handle,ep_out,buf,len(message),c.byref(n),None),kind+" write")
        if n.value!=len(message): raise OSError("Incomplete USB "+kind)

    def receive(self,path,folder=OUT,samples=2):
        _check_samples(samples)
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
            body,sample=self._read_frame(handle,ep_in)
            try:
                marker=body[len(HEADER):].split(b" ",1)[0]
                keep=marker in (b"usb_c6",b"usb_c7",b"usb_c8",b"usb_c9")
                if sample is not None:
                    version=marker[-2:].decode("ascii").upper()
                    frames=[body]
                    if sample!=(0,b"00000000"):
                        raise ValueError(f"{version} 未从第 0 轮开始，已停止。")
                    used=set()
                    previous=body.splitlines()[3:-1]
                    for index in range(1,samples):
                        if index>1: time.sleep(1)
                        nonce=_challenge(used)
                        self._send(handle,ep_out,NEXT+nonce+b"\n","NEXT")
                        body,sample=self._read_frame(handle,ep_in)
                        if sample!=(index,nonce) or not body.startswith(HEADER+marker+b" "):
                            raise ValueError(f"{version} 第 {index} 轮版本、序号或回显不符，已停止。")
                        if keep: frames.append(body)
                        current=body.splitlines()[3:-1]
                        if samples>2:
                            change="诊断已更新" if current!=previous else "诊断无变化"
                            print(f"已回显 {index+1}/{samples}　{change}",flush=True)
                        previous=current
                    print(f"电脑已核实 {version} 双向回显，共 {samples} 帧。",flush=True)
                    if keep:
                        persist_series(frames,folder)
                        print(wifi_info(body),flush=True)
                report=persist(body,folder)
                print("已接收并校验报告",report,flush=True)
                self._send(handle,ep_out,ACK,"ACK")
                return report
            except OSError as e:
                raise ExchangeError(f"本轮 USB 收发中断，未确认手机收到最终 ACK。{e}") from e
        finally:
            if handle.value: self.free(handle)
            self.close(f)

def listen(seconds,samples=2,include_uefi=False):
    _check_samples(samples)
    link=Link()
    end=time.monotonic()+seconds
    previous=link.presence()
    if include_uefi:
        import uefi_link
        firmware=uefi_link.Firmware()
        handled=None
        print("同时等 UEFI 和 WinPE。可先在高级工具里测 USB-C，也能直接进 02。",flush=True)
    print(f"等待 OP13 USB-C 直连。C9/C8/C7/C6/C5 校验 {samples} 帧，C1–C4 仅接收 1 帧。",flush=True)
    if previous: print("起始 USB 状态（不作为新连接）：",previous,flush=True)
    error=""
    while time.monotonic()<end:
        now=link.presence()
        if now!=previous:
            print(datetime.now().strftime("%H:%M:%S"),"USB 状态变化：",now,flush=True)
            previous=now
        devices=link.interfaces()
        if include_uefi:
            paths=firmware.interfaces()
            if len(paths)>1 or (devices and paths):
                raise ValueError("同时检测到多个调试接口，已停止。")
            if not paths:
                handled=None
            elif paths[0]!=handled:
                handled=paths[0]
                try:
                    uefi_link.receive_once(firmware,paths[0])
                except (OSError,ValueError) as exc:
                    print(f"UEFI 握手未完成（{exc}）。等待重新连接或进入 WinPE。",flush=True)
                else:
                    print("UEFI 已通过。拔线回主菜单，选 02，先测 Wi-Fi，再运行 USB-C8。",flush=True)
        if len(devices)>1: raise ValueError("检测到多个同名测试接口，已停止。")
        if devices:
            try:
                result=link.receive(devices[0],samples=samples)
            except ExchangeError:
                raise
            except OSError as e:
                if str(e)!=error:
                    error=str(e)
                    print("等待 USB 接口就绪：",e,flush=True)
            else:
                print("电脑已发出最终 ACK。手机是否收到，请以手机屏幕为准。",flush=True)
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
    p.add_argument("--samples",type=int,default=2,choices=range(2,MAX_SAMPLES+1),
                   help="C9/C8/C7/C6/C5 报告总帧数，旧版固定为 1 帧")
    opt=p.parse_args()
    if not 1<=opt.wait<=7200: p.error("--wait 1..7200")
    try:
        if opt.test: self_test()
        else: sys.exit(0 if listen(opt.wait,opt.samples) else 1)
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError,ValueError) as e:
        raise SystemExit(str(e))

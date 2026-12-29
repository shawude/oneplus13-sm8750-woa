"""OnePlus 13 UEFI-only status/echo. No drivers, disks, commands or PE required."""
import argparse
import ctypes as c
from datetime import datetime
import json
from pathlib import Path
import re
import secrets
import struct
import time
from uuid import UUID

import host_link as win

GUID="{2E9445DF-182D-48FB-8B09-8800330A610E}"
DEVICE=re.compile(re.escape(r"\\?\usb#vid_1209&pid_0002")+r"(?:&mi_00)?#[a-z0-9&._-]+#"+
                  re.escape(GUID),re.ASCII|re.I)
REQUEST=struct.Struct("<8sII")
REPLY=struct.Struct("<8sIHBBIIIHH")
OUT=Path(__file__).resolve().parents[1]/"out"/"uefi-reports"

def exchange(send, read):
    token=secrets.randbelow(0xffffffff)+1
    def step(op,kind):
        send(REQUEST.pack(op,token,token^0xffffffff))
        data=read()
        if len(data)!=REPLY.size: raise ValueError("UEFI 响应长度不符")
        signature,echo,version,speed,reserved,resets,count,uptime,width,height=REPLY.unpack(data)
        if (signature!=kind or echo!=token or version not in (50,51) or reserved or speed not in (0,2,3,4,5)
                or max(width,height)>4096 or uptime>301):
            raise ValueError("UEFI 帧格式、版本或回显值不符")
        return dict(version=version,speed=speed,resets=resets,completed=count,
                    uptime=uptime,width=width,height=height)
    first=step(b"DGE1PING",b"DGE1PONG")
    last=step(b"DGE1ACK!",b"DGE1DONE")
    if (last["completed"]!=first["completed"]+1 or last["uptime"]<first["uptime"]
            or any(last[k]!=first[k] for k in ("version","resets","speed","width","height"))):
        raise ValueError("握手中断或设备状态改变")
    return last

class Firmware(win.Link):
    def __init__(self):
        super().__init__()
        self.guid=win.GUID.from_buffer_copy(UUID(GUID).bytes_le)
    def interfaces(self):
        return super().interfaces(DEVICE)

    def test_link(self,path):
        if not DEVICE.fullmatch(path):raise ValueError("不是指定的 UEFI 测试接口")
        dev=self.create(path,0xc0000000,3,None,3,0x40000000,None)
        win.check(dev and dev!=win.ptr(-1).value,"打开 UEFI 接口")
        handle=win.ptr()
        try:
            win.check(self.init(dev,c.byref(handle)),"WinUSB init")
            d=win.Interface()
            win.check(self.interface(handle,0,c.byref(d)),"读取接口")
            pair=[win.Pipe(),win.Pipe()]
            for i,p in enumerate(pair): win.check(self.pipe(handle,0,i,c.byref(p)),"读取端点")
            ep_in,ep_out=win.pipes(d,pair)
            if (d.index,ep_in,ep_out)!=(0,0x81,1) or any(p.max not in (64,512,1024) for p in pair):
                raise ValueError("UEFI 端点与固件不匹配")
            timeout=win.u32(4500)
            for ep in (ep_in,ep_out):
                win.check(self.policy(handle,ep,3,4,c.byref(timeout)),"设置超时")
            def read():
                buf=c.create_string_buffer(512)
                n=win.u32()
                win.check(self.read(handle,ep_in,buf,len(buf),c.byref(n),None),"读取 UEFI 响应")
                return buf.raw[:n.value]
            return exchange(lambda payload:self._send(handle,ep_out,payload,"UEFI"),read)
        finally:
            if handle.value:self.free(handle)
            self.close(dev)

def receive_once(link,path):
    result=link.test_link(path)
    OUT.mkdir(exist_ok=True,parents=True)
    if OUT.resolve()!=OUT:raise ValueError("意外的报告目录")
    path=OUT/(datetime.now().strftime("%Y%m%d-%H%M%S-%f")+".json")
    with path.open("x",encoding="utf8") as f:
        json.dump(result,f,indent=2)
    if json.loads(path.read_text("utf8"))!=result:raise IOError("报告读取不一致")
    rate={0:"未报告速率",2:"全速",3:"高速",4:"SuperSpeed",5:"SuperSpeed+"}[result['speed']]
    print(f"UEFI v{result['version']} 双向握手通过，{rate}，屏幕 {result['width']} × {result['height']}。")
    print("本地记录",path)
    return result

def listen(seconds=180):
    link=Firmware()
    print("手机选 高级工具 > 03 USB-C 调试。拔掉扩展坞，按电源开始，看到 U1 后直连电脑。",flush=True)
    print("只回传版本、屏幕尺寸、USB 速率和握手计数。",flush=True)
    end=time.monotonic()+seconds
    while True:
        paths=link.interfaces()
        if len(paths)>1:raise ValueError("发现多个测试接口，未选择")
        if paths:
            receive_once(link,paths[0])
            return True
        if time.monotonic()>=end:break
        time.sleep(0.45)
    print("未识别到 UEFI Link。若手机停在 U1，按音量下切换另一种 EP0 模式。")
    return False

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wait",type=int,default=180)
    opt=parser.parse_args()
    if not 0<=opt.wait<=1800:parser.error("wait must be 0..1800")
    try:
        if not listen(opt.wait):raise SystemExit(1)
    except (ValueError,OSError) as ex:
        raise SystemExit(f"未完成握手。{ex}")

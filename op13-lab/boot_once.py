"""One device, one explicitly requested v43 temporary boot. No partition operations."""
import argparse
import os
import hashlib
from pathlib import Path
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
SERIAL = os.environ.get("OP13_SERIAL", "").strip()
ADB = Path(r"C:\platform-tools\adb.exe")
FB = Path(r"C:\platform-tools\fastboot.exe")
IMAGE = ROOT/"images"/"Mu-dodge-WOA-v43-uefi-zh-landscape.img"
EXPECTED = "7aeea3f35aaafdf61e0aaec6d89fced31899cfa18efd66a4244ad30834290f69"
VARS = {"product":"sun","current-slot":"a","is-userspace":"no",
        "partition-size:hybridswap":"0x40000000","battery-soc-ok":"yes"}

def run(program,*args,strict=True,timeout=8):
    result = subprocess.run([program,*args],timeout=timeout,stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT,encoding="utf-8",errors="replace")
    if result.returncode:
        if not strict:
            return ""
        raise RuntimeError(result.stdout.strip()[:400] or program.name+" failed")
    return result.stdout.strip()

def has_device(output,mode):
    return len(re.findall(r"^"+re.escape(SERIAL)+r"\s+"+mode+r"\b",output,re.M))==1

def variable_ok(key,want,result):
    match=re.findall(r"^(?:\(bootloader\)\s*)?"+re.escape(key)+r":[ \t]*(\S+)[ \t]*$",
                     result.strip().replace("\r",""),re.M|re.I)
    return len(match)==1 and match[0].lower()==want

def ensure_image(image):
    if hashlib.sha256(image.read_bytes()).hexdigest()!=EXPECTED:
        raise RuntimeError("v43 校验不匹配，已停止。")

def check_fb(call):
    for key,expected in VARS.items():
        raw=call(FB,"-s",SERIAL,"getvar",key)
        if not variable_ok(key,expected,raw):
            raise RuntimeError(f"Fastboot {key} 与预期不符：{raw[:150]}")
    print("Fastboot: sun / A 槽 / 引导加载器 / PE 分区大小及电量检查通过。",flush=True)

def start(arm=False, android=False, seconds=180, call=run, verify=ensure_image, sleep=time.sleep):
    if call is run and not SERIAL:
        raise RuntimeError("Set OP13_SERIAL before connecting a device.")
    verify(IMAGE)
    end=time.monotonic()+seconds
    requested=False
    print("正在等一加 13 直连电脑。按 Ctrl+C 取消。",flush=True)
    while True:
        if has_device(call(FB,"devices"),"fastboot"):
            check_fb(call)
            if not arm:
                return "检测完毕，未执行引导。"
            verify(IMAGE)
            reply=call(FB,"-s",SERIAL,"boot",str(IMAGE),timeout=45)
            if not re.search(r"Booting[ \t]+OKAY",reply,re.I):
                raise RuntimeError("未确认引导成功，停止，不自动重试。"+reply[-220:])
            return "v43 Booting OKAY。可换接扩展坞，在 PE 打开指定的 U 盘测试包。"
        if not requested and has_device(call(ADB,"devices",strict=False),"device"):
            def prop(name):
                return call(ADB,"-s",SERIAL,"shell","getprop",name,strict=False).strip()
            if prop("sys.boot_completed")=="1":
                if prop("ro.product.model")!="PJZ110" or prop("ro.boot.slot_suffix")!="_a":
                    raise RuntimeError("安卓机型或当前槽不符，已停止。")
                if not arm or not android:
                    return "已识别 PJZ110 / 安卓 A 槽。本次未重启。"
                print("已确认 PJZ110 / A 槽，正在重启到 Bootloader。",flush=True)
                call(ADB,"-s",SERIAL,"reboot","bootloader")
                requested=True
        if time.monotonic()>=end:
            return "等待超时。若电脑提示端口重置失败，请直接换 USB 口后再试。"
        sleep(1.3)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--interactive",action="store_true",help="Confirm a single temporary boot")
    p.add_argument("--wait",type=int,default=180)
    opt=p.parse_args()
    if not 0<=opt.wait<=600:
        p.error("wait must be 0..600 seconds")
    if opt.interactive:
        print("只临时启动一加 13 v43，不写分区、不切槽。若在安卓，会先重启手机。")
        print("请保存工作，断开扩展坞，用数据线直连。")
        if input("本次同意执行请输入 Y 再回车，其他输入取消：").strip().lower()!="y":
            return
    try:
        print(start(opt.interactive,opt.interactive,opt.wait))
    except (OSError,RuntimeError,subprocess.TimeoutExpired) as e:
        raise SystemExit("已停止："+str(e))
    except KeyboardInterrupt:
        raise SystemExit("已取消，不重试。")

if __name__ == "__main__":
    main()

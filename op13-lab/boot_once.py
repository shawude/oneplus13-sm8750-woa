"""One device, one explicitly requested temporary boot (default v43). No partition operations."""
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
RAM_IMAGE = Path(__file__).resolve().parent/"out"/"v51"/"Mu-dodge-WOA-v51-ram-Q5.img"
RAM_HASH = "4efca132b78b494a91c2707bbd8bc633c3e0ab28c4ed5dba3551a9f3465803cd"
UEFI_IMAGE = ROOT/"images"/"Mu-dodge-WOA-v51-uefi.img"
UEFI_HASH = "136227361dc219e76c361f30cd724340e9718d3d5e91dd92245f72642ba15f79"
C8_IMAGE = Path(__file__).resolve().parent/"out"/"v50"/"Mu-dodge-WOA-v50-ram.img"
C8_HASH = "7b52b12ee839f65f33a39d7550d60d0a4f34dc710cf4b2b02ce97c41bc2ea7f6"
SCAN_IMAGE = Path(__file__).resolve().parent/"out"/"pe-bench-q32"/"Mu-dodge-WOA-auto-q32.img"
SCAN_HASH = "d8eb23f6ba8c3fadb6d33bc2a1de447d87785428236fff8b0a96e5d21887bdf1"
BASELINE_IMAGE = Path(__file__).resolve().parent/"out"/"pe-bench-q28"/"Mu-dodge-WOA-auto-q28.img"
BASELINE_HASH = "9b75e42a1f6f5bfc7b1a3b890e177c9c044c0e6f6c1cc62dc017699f1af56381"
STATION_IMAGE = Path(__file__).resolve().parent/"out"/"pe-bench-q33"/"Mu-dodge-WOA-auto-q33.img"
STATION_HASH = "968d3cb178e7dcc9dd53ddb3ac6a49a73e63e64bd73d5fd65f8b4ce8252f5b97"
DISCOVER_IMAGE = Path(__file__).resolve().parent/"out"/"pe-bench-q35"/"Mu-dodge-WOA-auto-q35.img"
DISCOVER_HASH = "d1b6f24315591a11bd07ed7992ffb9c3572a476c40d197bb81a3ac7db976b9ad"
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
    expected={IMAGE:EXPECTED,RAM_IMAGE:RAM_HASH,UEFI_IMAGE:UEFI_HASH,C8_IMAGE:C8_HASH,
              SCAN_IMAGE:SCAN_HASH,BASELINE_IMAGE:BASELINE_HASH,STATION_IMAGE:STATION_HASH,
              DISCOVER_IMAGE:DISCOVER_HASH}.get(image)
    if (expected is None or image.is_symlink() or image.resolve()!=image or
            hashlib.sha256(image.read_bytes()).hexdigest()!=expected):
        raise RuntimeError("临时镜像校验不匹配，已停止。")

def check_fb(call):
    for key,expected in VARS.items():
        raw=call(FB,"-s",SERIAL,"getvar",key)
        if not variable_ok(key,expected,raw):
            raise RuntimeError(f"Fastboot {key} 与预期不符：{raw[:150]}")
    print("Fastboot: sun / A 槽 / 引导加载器 / PE 分区大小及电量检查通过。",flush=True)

def start(arm=False, android=False, seconds=180, call=run, verify=ensure_image, sleep=time.sleep, ram=False, uefi=False, tested=False, scan=False, baseline=False, station=False, discover=False):
    if sum((ram,uefi,tested,scan,baseline,station,discover))>1: raise ValueError("Choose only one image")
    bench=scan or baseline or station or discover
    selected=next((image for enabled,image in (
        (scan,SCAN_IMAGE),(baseline,BASELINE_IMAGE),(station,STATION_IMAGE),(discover,DISCOVER_IMAGE),
        (tested,C8_IMAGE),(ram,RAM_IMAGE),(uefi,UEFI_IMAGE)) if enabled),IMAGE)
    if call is run and not SERIAL:
        raise RuntimeError("Set OP13_SERIAL before connecting a device.")
    verify(selected)
    end=time.monotonic()+seconds
    requested=False
    print("正在等一加 13 直连电脑。按 Ctrl+C 取消。",flush=True)
    while True:
        if has_device(call(FB,"devices"),"fastboot"):
            check_fb(call)
            if ram or uefi or tested or bench:
                locked=call(FB,"-s",SERIAL,"getvar","unlocked",strict=False)
                if not variable_ok("unlocked","yes",locked):
                    raise RuntimeError("Fastboot 未明确报告已解锁，停止临时引导。")
                print("Fastboot 已确认 unlocked=yes。",flush=True)
            if not arm:
                return "检测完毕，未执行引导。"
            verify(selected)
            reply=call(FB,"-s",SERIAL,"boot",str(selected),timeout=45)
            if not re.search(r"Booting[ \t]+OKAY",reply,re.I):
                raise RuntimeError("未确认引导成功，停止，不自动重试。"+reply[-220:])
            if bench:
                return ("Q35" if discover else "Q33" if station else "Q32" if scan else "Q28")+" Booting OKAY。保持数据线直连，音量上可取消自动进入 PE。"
            if tested:
                return "v50 RAM Booting OKAY。选 02 WinPE 测试。仅传报告用 USB-C8，无需扩展坞。"
            if uefi:
                return "v51 Booting OKAY。拔线，选 03 高级工具，再选 03 USB-C 调试。"
            if ram:
                return "v51 Booting OKAY。RAM 版选 02 WinPE 测试可用 Q5 和 C8。测试固件直连时选 04 高级工具，等 U1 提示再接线。"
            return "v43 Booting OKAY。可换接扩展坞，在 PE 打开指定的 U 盘测试包。"
        if not requested and has_device(call(ADB,"devices",strict=False),"device"):
            def prop(name):
                return call(ADB,"-s",SERIAL,"shell","getprop",name,strict=False).strip()
            if prop("sys.boot_completed")=="1":
                if prop("ro.product.model")!="PJZ110" or prop("ro.boot.slot_suffix")!="_a":
                    raise RuntimeError("安卓机型或当前槽不符，已停止。")
                if not arm or not android:
                    return "已识别 PJZ110 / 安卓 A 槽。本次未重启。"
                if bench:
                    raw=call(ADB,"-s",SERIAL,"shell","dumpsys","battery")
                    def reading(key):
                        values=re.findall(r"(?m)^[ \t]*"+key+r":[ \t]*(\d+)[ \t]*\r?$",raw)
                        if len(values)!=1:
                            raise RuntimeError("无法核实电池状态，未重启。")
                        return int(values[0])
                    if reading("health")!=2 or not 25<=reading("level")<=100 or reading("temperature")>=420:
                        raise RuntimeError("电池状态未通过联测检查，未重启。")
                print("已确认 PJZ110 / A 槽，正在重启到 Bootloader。",flush=True)
                call(ADB,"-s",SERIAL,"reboot","bootloader")
                requested=True
        if time.monotonic()>=end:
            return "等待超时。若电脑提示端口重置失败，请直接换 USB 口后再试。"
        sleep(1.3)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--interactive",action="store_true",help="Confirm a single temporary boot")
    modes=p.add_mutually_exclusive_group()
    modes.add_argument("--tested",action="store_true",help="v50 RAM with the tested C8 and Q4R pair")
    modes.add_argument("--uefi",action="store_true",help="v51 standalone firmware, no PE image included")
    modes.add_argument("--ram",action="store_true",help="v51 RAM-only PE test, requires the exact local PE 01")
    p.add_argument("--wait",type=int,default=180)
    opt=p.parse_args()
    if not 0<=opt.wait<=600:
        p.error("wait must be 0..600 seconds")
    if opt.interactive:
        print("只临时启动一加 13", "v50 RAM" if opt.tested else "v51 RAM" if opt.ram else "v51 UEFI" if opt.uefi else "v43","。不写分区、不切槽。若在安卓，会先重启手机。")
        print("请保存工作，断开扩展坞，用数据线直连。")
        if input("本次同意执行请输入 Y 再回车，其他输入取消：").strip().lower()!="y":
            return
    try:
        print(start(opt.interactive,opt.interactive,opt.wait,ram=opt.ram,uefi=opt.uefi,tested=opt.tested))
    except (OSError,RuntimeError,subprocess.TimeoutExpired) as e:
        raise SystemExit("已停止："+str(e))
    except KeyboardInterrupt:
        raise SystemExit("已取消，不重试。")

if __name__ == "__main__":
    main()

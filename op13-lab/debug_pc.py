"""PC helper for USB round trips, log capture and optional temporary boot."""
from pathlib import Path
import time
import sys
import argparse
import subprocess

import boot_once
import collect
sys.path.insert(0, str(collect.LAN))
import wifi_session as lan

def newest():
    report_dir=collect.LAN/"reports"
    return max(report_dir.glob("20*.bin"),key=lambda p:p.stat().st_mtime_ns,default=None)

def receive(previous, seconds=1200):
    # No command retrieval, remote shell, driver delivery or firewall changes.
    end=time.monotonic()+seconds
    print("等待手机回传。接好扩展坞和网线后，请从 U 盘打开本轮程序，勿先启动桌面旧版。",flush=True)
    listener=None
    shared=False
    prompted=False
    try:
        while time.monotonic()<end:
            current=newest()
            if current and current!=previous:
                body=collect.read_only(current)
                if (not body.startswith(collect.HEADER) or b"RESULT:" not in body[:512]):
                    previous=current
                    continue
                print("\n已收到：",current.name,flush=True)
                print("\n".join(collect.summary(body)))
                return True
            if not listener and not shared:
                try:
                    listener=lan.WifiSession((lan.HOST,lan.PORT))
                    listener.allowed.clear()
                    listener.daemon_threads=False
                    listener.timeout=0.75
                    print("接收端已就绪。若网线没接好，稍后插上即可。",flush=True)
                except OSError as e:
                    if getattr(e,"winerror",None)==10048:
                        print("本机该端口已被使用。仅检查本项目的报告目录。",flush=True)
                        shared=True
                    elif getattr(e,"winerror",None)!=10049:
                        raise
                    elif not prompted:
                        print("电脑现在没有直连地址。会继续等待，也可以将 U 盘插回电脑。",flush=True)
                        prompted=True
            if listener:
                listener.handle_request()
            else:
                time.sleep(0.8)
            for folder in collect.drives():
                if not folder.is_dir(): continue
                try:
                    for path in sorted(folder.glob("*.txt"),key=lambda f:f.stat().st_mtime,reverse=True):
                        if not collect.NAME.fullmatch(path.name):
                            continue
                        body=collect.read_only(path)
                        if b"RESULT: collecting" in body[:512] or b"RESULT: before_start" in body[:512]:
                            continue
                        if collect.copy_report(path):
                            return True
                except (ValueError,OSError) as e:
                    print("U 盘读取中断：",e)
        print("等待结束，未收到本轮完整报告。可重新运行并选择 1。")
        return False
    finally:
        if listener:
            listener.server_close()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    mode=p.add_mutually_exclusive_group()
    mode.add_argument("--listen",action="store_true",help="Wait for reports only")
    mode.add_argument("--usb",action="store_true",help="Receive one private USB-C test report with WinUSB")
    mode.add_argument("--uefi-link",action="store_true",help="Wait for the preboot UEFI status and echo client")
    mode.add_argument("--tested-usb",action="store_true",help="v50 RAM + C8, tested privately")
    mode.add_argument("--ram-usb",action="store_true",help="Offer one temporary RAM PE boot, then listen")
    mode.add_argument("--rescan-usb",action="store_true",help="Q35 RAM with local rescan and touch recovery")
    mode.add_argument("--station-usb",action="store_true",help="Q33 RAM scan and optional local network connection")
    mode.add_argument("--scan-usb",action="store_true",help="Q32 RAM scan with C11, requires the matching local image")
    mode.add_argument("--quick-usb",action="store_true",help="Offer to stage C8 on the designated stick, then receive")
    p.add_argument("--samples",type=int,choices=range(2,21),default=2)
    p.add_argument("--seconds",type=int,default=1200)
    opt=p.parse_args()
    if not 1<=opt.seconds<=7200: p.error("seconds: 1..7200")
    print("\n一加 13   /   USB-C 与 Wi-Fi 调试台\n")
    command="f" if opt.rescan_usb else "n" if opt.station_usb else "s" if opt.scan_usb else "t" if opt.tested_usb else "u" if opt.uefi_link else "r" if opt.ram_usb else "quick" if opt.quick_usb else "5" if opt.usb else "1" if opt.listen else input(
        "1 只接收网线或 U 盘报告（默认）\n2 临时进入 v43 PE，随后接收报告\n3 读最新一次有线报告\n4 从 U 盘导入已有报告\n5 WinPE 直连收报告（C8–C11，无需扩展坞）\n6 查看最近一次 USB-C 报告\n7 校验并复制 C8 到原 U 盘，然后等待 USB-C 报告\n8 临时引导 v43 后等待 USB-C 报告\n9 USB-C 连续采样 10 帧（C8–C11）\nF 临时启动 Q35，重新扫描、连接和触控恢复（250%）\nS 临时启动 Q32，查看 2.4 GHz 热点列表（250%）\nN 临时启动 Q33，手动连接实验（250%）\nB 复测早期 Q28 扫描版\nT 临时启动已实测的 v50 RAM，接收 C8 报告\nR 临时启动 v51 RAM，测试 Q5 和 USB\nU 仅等待高级工具中的 UEFI 直连\nW 复制 Q5 到原测试盘，保留旧文件\n其他键退出\n\n请选择：").strip() or "1"
    command=command.lower()
    if command=="u":
        sys.path.insert(0,str(Path(__file__).resolve().parent/"usb-c"))
        import uefi_link
        if not uefi_link.listen(min(opt.seconds,1800)):raise SystemExit(1)
        return
    if command in ("5","6","7","8","9","quick","w","r","t","s","b","n","f"):
        sys.path.insert(0,str(Path(__file__).resolve().parent/"usb-c"))
        import host_link
        if command=="w":
            import transfer
            transfer.ask(wifi=True)
            return
        if command in ("s","b","n","f"):
            label,image,arg={"s":("Q32",boot_once.SCAN_IMAGE,"scan"),
                             "b":("Q28",boot_once.BASELINE_IMAGE,"baseline"),
                             "n":("Q33",boot_once.STATION_IMAGE,"station"),
                             "f":("Q35",boot_once.DISCOVER_IMAGE,"discover")}[command]
            if not image.is_file():
                print(f"缺少本机的 {label} RAM 镜像，未重启。构建路径见操作指南。")
                return
            print(f"将临时引导一次 {label}，需匹配的 PE 01。请保存工作，直连电脑，不接扩展坞。")
            print("安卓会重启到 Fastboot。自动阶段只测扫描和 USB，不刷分区、不切槽。实验版可能卡住。")
            if command in ("n","f"):
                print("仅在手机点「连接」后加载 PE 网卡。密码只在手机输入，不要发给他人。")
            print("扫描失败或中止且没有热点时，收到确认可能自动重启。关闭直连窗口可取消。")
            if input("本次同意请输入 Y 后回车：").strip().lower()!="y": return
            result=boot_once.start(True,True,**{arg:True})
            print(result)
            if "Booting OKAY" not in result:return
            print("电脑正在等两帧结果。正常扫描结束后手机会留在 PE。")
            if command=="f":print("先打开热点。手机显示通信通过后关闭 USB 窗口，需要时点「重新扫描」。")
            if command in ("s","n"):print("手机确认通信通过后，关闭 USB 窗口，在 Wi-Fi 结果页点「查看热点」。")
            if not host_link.listen(opt.seconds,2):raise SystemExit(1)
            return
        if command in ("r","t"):
            label="v50 RAM · C8 实测版" if command=="t" else "v51 RAM · Q5 测试版"
            print(f"将临时启动 {label} 一次。要求原 PE 01，实验版本可能卡死或重启。")
            print("请先保存工作。不会刷写分区或切换槽位。")
            if input("本次同意请输入 Y 后回车：").strip().lower()!="y": return
            result=boot_once.start(True,True,ram=command=="r",tested=command=="t")
            print(result)
            if "Booting OKAY" not in result: return
            print("可先测 Wi-Fi。确认触屏可用，若接了 U 盘和扩展坞，先弹盘拔坞。")
            print("手机打开 USB-C8，点「切换到直连模式」。等提示后确认已直连电脑，点「已连电脑」。")
            if not host_link.listen(opt.seconds,opt.samples,include_uefi=True): raise SystemExit(1)
            return
        if command=="quick":
            import transfer
            try:
                transfer.find_stick()
            except ValueError:
                print("未检测到原测试盘，已转为只接收。手机桌面已有 USB-C8 至 USB-C11 时无需 U 盘。")
                command="5"
            else:
                command="7"
        if command=="7":
            import transfer
            if not transfer.ask(): return
            print("请安全弹出 U 盘，换到手机的带供电扩展坞。")
        if command=="8":
            print("只临时引导一次 v43；如在安卓，会重启这台一加 13 至 Fastboot。请先保存所有工作。")
            if input("已准备好 C8 和直连线，本次同意请输入 Y：").strip().lower()!="y": return
            result=boot_once.start(True,True)
            print(result)
            if "Booting OKAY" not in result: return
        if command in ("5","7","8","9"):
            print("桌面已有 USB-C8 至 USB-C11 可直接打开。若从 U 盘启动，等复制到内存盘后再弹盘拔坞。")
            print("确认触屏正常后点切换（可能蓝屏）。出现直连提示后接电脑，点「已连电脑」。")
            print("电脑报端口复位失败时，在手机「等待复位」页面重插手机端数据线。")
            print("收到确认即可结束。要接回外设或手机提示 P4R、U1P 时，拔线后再点「恢复扩展坞」。")
            if not host_link.listen(opt.seconds,10 if command=="9" else opt.samples): raise SystemExit(1)
            return
        path=max((p for p in host_link.OUT.glob("20*.txt") if p.is_file() and not p.is_symlink()),
                 key=lambda p:p.stat().st_mtime_ns,default=None)
        if path is None:
            print("还没有通过 USB-C 收到报告。")
            return
        raw=collect.read_only(path)
        body=host_link.parse(raw.ljust(host_link.REPORT_LEN,b"\0"))
        print(path.name)
        print(body.decode("ascii"))
        if host_link.wifi_info(body): print(host_link.wifi_info(body))
        print("\n".join(line for line in collect.summary(body)
                        if line.startswith(("Last ","First ")) or "caught up after" in line))
        return
    if command=="4":
        sys.argv=sys.argv[:1]
        return collect.main()
    previous=newest()
    if command=="3":
        if previous: print(previous.name,"\n"+"\n".join(collect.summary(collect.read_only(previous))))
        else: print("暂时没有有线报告。")
        return
    if command=="2":
        print("会重启这台一加 13（如已在 Fastboot 则直接临时引导）。请先保存工作，数据线直连。")
        print("仅临时启动 v43，不写分区、不切换槽位。")
        if input("仅本次同意请输入 Y 后回车：").strip().lower()!="y": return
        result=boot_once.start(True,True)
        print(result)
        if "Booting OKAY" not in result: return
    elif command!="1": return
    receive(previous,opt.seconds)

if __name__=="__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("已停止。")
    except (ValueError,RuntimeError,OSError,subprocess.TimeoutExpired) as exc:
        raise SystemExit(f"已停止：{exc}")

# 在一加 13 上跑 Windows 11 ARM64

这台一加 13 已经能进 WinPE 桌面了。任务管理器里能看到 8 个逻辑处理器、15.1 GB 内存，横屏显示正常。接上**带独立供电的 Type-C 扩展坞**，键盘和鼠标都能用。

我用的是国行一加 13（PJZ110，代号 `dodge`），处理器是骁龙 8 至尊版 SM8750，安卓底包是 Android 17。UEFI 基于 [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)，测试用的系统是 BYDJ PE V3.0.3（Windows 11 24H2 ARM64，26100.1742）。

## 想进桌面，选哪个镜像？

先用 [v35](images/Mu-dodge-WOA-v35-usb-host.img)，键鼠就是在这版上试通的。后面几个版本主要在折腾触控和 UEFI 菜单。想跟着做 USB-C 直连测试的话，用带中文横屏菜单的 [v43](images/Mu-dodge-WOA-v43-uefi-zh-landscape.img)。

**这两个镜像只负责引导，WinPE 得另外准备。** 我这台机器上，PE 已经放在了 `hybridswap` 分区。仓库里有一份 [WinPE 启动模板](winpe-esp-template/)，需要自己补上 ARM64 版的 `sources/boot.wim`。

如果手机上已经装好了 ARM64 PE，把手机重启到 Bootloader，连上电脑，在仓库根目录执行这条命令。

```powershell
fastboot boot images/Mu-dodge-WOA-v35-usb-host.img
```

看到 UEFI 菜单后，拔掉连电脑的数据线，换上已经接好电源和键鼠的扩展坞，选 Windows 启动项。这里用的 `fastboot boot` 只临时启动一次，不会改写 `boot` 或 `userdata`。

## 为什么能接鼠标，连电脑传日志还没通？

接鼠标时，手机是 USB 主机。v35 里有个 [ForceDwc3HostMode](src/Mu-Silicium/Silicon/Qualcomm/QcomPkg/Library/PlatformBootManagerLib/PlatformBootManager.c) 函数，专门把 DWC3 控制器切到主机模式。UEFI 选启动项时调一次，交给 Windows 接管前再调一次。

直连电脑时，主机换成了电脑，手机得切到设备模式。现在调一次驱动，看日志还得接网线或者来回插 U 盘。我想省掉这一步，直接插一根线，让电脑发个请求，手机把刚采到的数据传回来。

这套直连程序从 C1 改到了 C5。C3 在手机上试了两次，都卡在 `U1`。屏幕上显示 UFX 已绑定，问题码是 `0`，但程序没找到通信子设备，电脑也就收不到报告。

后来在 C4 补了两处 USBFN 默认配置。C5 会在控制器已启动却没有子设备时再扫一次。为了确认数据能来回走，电脑还会发一个随机数，让手机在下一帧原样带回来。**C5 的离线测试已过，C4 和 C5 都还缺真机直连成功的记录。**

接线和操作步骤写在[调试台说明](op13-lab/README.md)里。遇到报错可以对照 [USB-C 实验记录](op13-lab/usb-c/README.md)里的错误码，核对旧包用 [C1 到 C5 的 SHA-256 清单](op13-lab/checksums/)。

> **别在电脑上安装 `Op13Link.inf`。** 它匹配的是通用 USB 主控制器，只给这台手机的测试 PE 用。电脑端直接用系统自带的 WinUSB。

## 触控、Wi-Fi 和显卡

触控芯片是 Synaptics S3910。早期卡在供电和 SPI 读写上，后来加了 `TPL0 / OP13T001` 这个 ACPI 节点，改用 GPIO 模拟 SPI。[Op13TouchLive](src/Op13TouchLive/) 负责读触点，[Op13TouchAgent](src/Op13SynaTouch/agent/) 把坐标转成桌面输入。v35 还没有这个触控节点，第一次进 PE 记得备好键鼠。

Wi-Fi 还没连上。WCN7860 的日志里，扫描结果一直是 0，报错 `-11`。后来又收到一份报告，核对了驱动版本，发现跑的还是旧版。Q2 能不能扫到热点，还得再测。

[CPU 调频](src/Op13CpuFreq/)和 [Adreno A830](src/WOA-Driver-Piano/PianoA830/) 的改动也放上来了。桌面能正常显示，GPU 硬件加速还没验证。

## 想自己编译的话

[src/](src/) 只放了改过的文件。先准备好对应版本的上游源码，再按目录把文件放回去。编译 Windows 驱动还需要 SDK 和 WDK。Wi-Fi 用的 `out_win` 里只放了改过的 MHI 和 ath12k 源文件。

| 本地目录 | 上游版本 |
| --- | --- |
| [Mu-Silicium](src/Mu-Silicium/) | [Mu-Silicium 4.2](https://github.com/Project-Silicium/Mu-Silicium/tree/8c9db110c7676e63c0ced63fe86815028ad84793)，子模块用 [Mu_Basecore](https://github.com/microsoft/mu_basecore/tree/c96049e1353260dadb7477a5ab70dec868db6c65) 和 [Silicium-ACPI](https://github.com/Project-Silicium/Silicium-ACPI/tree/027e3a301c1ee36a1053a30974e73c1e635927e8) |
| [Op13SynaTouch](src/Op13SynaTouch/) | [nx809j-touch-driver · bf3586c](https://github.com/Flashbang-Time/nx809j-touch-driver/tree/bf3586c51bbb0f8e8139574464a4bfad8fa34b7c) |
| [WOA-Driver-Piano](src/WOA-Driver-Piano/) | [WOA-Driver-Piano · 392b21d](https://github.com/xiaomi-pad-8-pro-development/WOA-Driver-Piano/tree/392b21d13288ff492a41e5c6c393c037ddb08029) |

复现 v35 可以从 [这份补丁](patches/mu-silicium-dodge-woa.patch) 入手。它是 UTF-16 LE 编码，用 Git 打补丁前先转成 UTF-8。当前 `src/` 里已经有 v43 以后的改动，直接拿来编译，得到的镜像会和当时的不一样。

- [ACPI 表](acpi/dodge/)由 [gen_sm8750_acpi.py](scripts/gen_sm8750_acpi.py) 生成，八核、USB 和触控的资源配置都在这里。
- [PE 打包脚本](scripts/)按 4 KB 扇区、1 GiB 镜像写的。打包脚本和 [BYDJ 的 WIM 更新清单](scripts/bydj/)里有我本机的路径，跑之前记得改。
- [网线调试脚本](lan-debug/)只在隔离的测试网络里用。早期的 `lan_server.py` 会把整个调试目录开放给能访问它的设备。

<details>
<summary>调试工具用到的本机设置</summary>

| 脚本 | 环境变量 | 要填的内容 |
| --- | --- | --- |
| [boot_once.py](op13-lab/boot_once.py) | `OP13_SERIAL` | 手机序列号。脚本会校验 `images/` 下的 v43 镜像。 |
| [transfer.py](op13-lab/usb-c/transfer.py) | `OP13_USB_VOLUME` | 原测试 U 盘的卷 GUID 路径。脚本还会核对盘上已有文件的哈希。 |
| [build_touch_live.cmd](src/Op13TouchLive/build_touch_live.cmd) | `OP13_SIGN_SHA1` | 本机测试证书的 SHA-1 指纹。 |

签名材料、打包了驱动的测试程序和手机传回来的报告都留在本地。部分测试会读取这些文件，刚克隆下来的仓库跑不完全部用例。

</details>

<details>
<summary>旧镜像和源码版本怎么对应</summary>

v36 到 v40 主要在试 S3910 供电、复位和 ACPI。v41 加了设置菜单和 Shell，v42、v43 调整了中文和横屏显示。v43 放在 [images/](images/) 下，其他几版和后来的 v44、v45 都在 [archive/](images/archive/) 里。

12 月 3 日到 19 日的提交是按各阶段文件的最后修改时间（UTC+8）补录的。早期触控源码取自 12 月 6 日的备份，USB-C 的 C1 到 C4 各有一份源码快照，C5 取自当时的工作目录。有几版只剩镜像，没法逐版还原源码。

</details>

# 在一加 13 上跑 Windows 11 ARM64

这台一加 13 已经能进 WinPE 桌面了。任务管理器里能看到 8 个逻辑处理器、15.1 GB 内存，横屏显示正常。接上**带独立供电的 Type-C 扩展坞**，键盘和鼠标都能用。

我用的是国行一加 13（PJZ110，代号 `dodge`），处理器是骁龙 8 至尊版 SM8750，安卓底包是 Android 17。UEFI 基于 [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)，测试用的系统是 BYDJ PE V3.0.3（Windows 11 24H2 ARM64，26100.1742）。

## 现在一根线能做什么？

一加 13 在 **WinPE 里已经跑通 USB-C 双向通信**。v50 RAM 搭配 C8，电脑收到了两帧 Wi-Fi 诊断数据，核对完随机数和文件后发回 ACK，手机也显示收到确认。现在查 Wi-Fi 不用来回换 U 盘了。

独立的 [v51 UEFI 试验版](images/Mu-dodge-WOA-v51-uefi.img) 在高级工具里加了三键 Shell、UFS 与 RPMB 只读信息和独立的 USB 调试入口。这份镜像不含 Windows 和私有 PE。UEFI 调试入口还缺真机握手，先前跑通的是进 WinPE 后的 C8。版本记录和按键说明见[调试台](op13-lab/README.md)。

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

C6 进过设备模式，但只收到 Attach，等不到电脑复位。C7 在加载控制器时遇到代码 39。C8 调整了驱动链接和节布局，保留只在设备模式和用户确认接线后才启用的会话信号。这轮用的测试编号是 `1209:0001`，没有在电脑上装驱动。

接线和操作步骤写在[调试台说明](op13-lab/README.md)里。遇到报错可以对照 [USB-C 实验记录](op13-lab/usb-c/README.md)里的错误码，核对旧包用 [C1 到 C8 的 SHA-256 清单](op13-lab/checksums/)。

> **别在电脑上安装 `Op13Link.inf` 或 `Op13Session.inf`。** 它匹配的是通用 USB 主控制器，只给这台手机的测试 PE 用。电脑端直接用系统自带的 WinUSB。

## 触控、Wi-Fi 和显卡

触控芯片是 Synaptics S3910。早期卡在供电和 SPI 读写上，后来加了 `TPL0 / OP13T001` 这个 ACPI 节点，改用 GPIO 模拟 SPI。[Op13TouchLive](src/Op13TouchLive/) 负责读触点，[Op13TouchAgent](src/Op13SynaTouch/agent/) 把坐标转成桌面输入。v35 还没有这个触控节点，第一次进 PE 记得备好键鼠。

Wi-Fi 扫描仍未通过。Q4R 已把 4096 项接收队列填到正常的 4095 项，分配失败为 0，CE4 却仍停在 20，扫描报 `-11`。Q5 改成等硬件组就绪后再启动无线接口。真机回传显示 CE4 在 161 仍能跟上，169 开始落后，WMI 命令 `0x4003` 超时。详细结果见[测试记录](op13-lab/V51.md)。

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
| [boot_once.py](op13-lab/boot_once.py) | `OP13_SERIAL` | 手机序列号。脚本会校验所选镜像。公开的独立版用 `--uefi`，RAM 版需在本地构建。 |
| [transfer.py](op13-lab/usb-c/transfer.py) | `OP13_USB_VOLUME` | 原测试 U 盘的卷 GUID 路径。脚本还会核对盘上已有文件的哈希。 |
| [build_touch_live.cmd](src/Op13TouchLive/build_touch_live.cmd) | `OP13_SIGN_SHA1` | 本机测试证书的 SHA-1 指纹。 |

签名材料、打包了驱动的测试程序和手机传回来的报告都留在本地。部分测试会读取这些文件，刚克隆下来的仓库跑不完全部用例。

</details>

<details>
<summary>旧镜像和源码版本怎么对应</summary>

v36 到 v40 主要在试 S3910 供电、复位和 ACPI。v41 加了设置菜单和 Shell，v42、v43 调整了中文和横屏显示。v43 放在 [images/](images/) 下，其他几版和后来的 v44、v45 都在 [archive/](images/archive/) 里。

12 月 3 日到 19 日的提交是按各阶段文件的最后修改时间（UTC+8）补录的。早期触控源码取自 12 月 6 日的备份，USB-C 的 C1 到 C4 各有一份源码快照，C5 取自当时的工作目录。有几版只剩镜像，没法逐版还原源码。

</details>

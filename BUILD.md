# 构建与验证

[项目首页](README.md) · [调试台](op13-lab/README.md) · [USB-C 指南](op13-lab/usb-c/README.md) · [真机结果](op13-lab/V51.md)

## 公开仓库可以直接做什么

| 目标 | 需要的文件 |
| --- | --- |
| 核对独立 UEFI 镜像 | `images/` 下的镜像及同名 `.sha256` 文件 |
| 在 Windows 电脑接收诊断数据 | Python 3.12、[host_link.py](op13-lab/usb-c/host_link.py) 和上级目录的 [wifi_catalog.py](op13-lab/wifi_catalog.py)。手机需已运行对应 WinPE 测试程序 |
| 编译固件或驱动 | 完整上游源码、对应的子模块、项目变更文件和本地构建工具 |
| 重建 RAM 联测版 | 还需要与测试机匹配的原始 PE、WIM、固件、驱动、签名材料和回放样本 |

本仓库按项目路径维护变更文件。`src/` 缺少上游未改动的源码。请在单独的工作目录还原完整项目，保留现有工作区和历史测试包。

## 1. 还原源码

| 变更目录 | 对应上游 |
| --- | --- |
| [Mu-Silicium](src/Mu-Silicium/) | [Mu-Silicium 4.2](https://github.com/Project-Silicium/Mu-Silicium/tree/8c9db110c7676e63c0ced63fe86815028ad84793)，子模块用 [Mu_Basecore](https://github.com/microsoft/mu_basecore/tree/c96049e1353260dadb7477a5ab70dec868db6c65) 和 [Silicium-ACPI](https://github.com/Project-Silicium/Silicium-ACPI/tree/027e3a301c1ee36a1053a30974e73c1e635927e8) |
| [Op13SynaTouch](src/Op13SynaTouch/) | [nx809j-touch-driver · bf3586c](https://github.com/Flashbang-Time/nx809j-touch-driver/tree/bf3586c51bbb0f8e8139574464a4bfad8fa34b7c) |
| [WOA-Driver-Piano](src/WOA-Driver-Piano/) | [WOA-Driver-Piano · 392b21d](https://github.com/xiaomi-pad-8-pro-development/WOA-Driver-Piano/tree/392b21d13288ff492a41e5c6c393c037ddb08029) |

先按表中提交准备上游和子模块，再把 `src/` 下各项目的内容合入完整源树的同名目录。将本仓库的 `op13-lab/` 和 `lan-debug/` 放在同一级。后文的「工作根目录」指包含 `Mu-Silicium/`、`WOA-Driver-Piano/`、`op13-lab/` 等目录的工作区。

- Wi-Fi 还需准备 `PianoWcn7860/Ath12kWifi` 的依赖及 `out_win` 下的固定版本 ath12k、MHI 和头文件。本仓库只带其中的变更文件。`lab_profiles.py` 在 `out/<tag>/generated/` 生成临时源码，不覆盖上游。
- [ACPI 表](acpi/dodge/)由 [gen_sm8750_acpi.py](scripts/gen_sm8750_acpi.py) 生成。只在源树副本中指定 `--repo`。核对 `USB0` 的资源长度 `0x100000`、触控节点和八核拓扑。
- [PE 脚本](scripts/)与 [BYDJ 更新清单](scripts/bydj/)按本机路径和 4 KiB 逻辑扇区编写。使用前逐项核对输入和输出路径。单纯接收 USB 报告不需要运行这些脚本。

## 2. 配置电脑

命令示例使用 PowerShell。调试台的 `.cmd` 启动器默认从工作根目录的 `venv\Scripts\python.exe` 启动。独立接收端也可以直接用本机 Python 3.12。

```powershell
py -3.12 -m venv venv
$py = '.\venv\Scripts\python.exe'
& $py -m pip install -r .\pip-requirements.txt
& $py -m pip install pefile Pillow
```

固件需要 Mu-Silicium 的构建依赖、LLVM 和 ASL 编译器。驱动和联测程序使用 Visual Studio 的 C++ 工具链、Windows SDK、ARM64 WDK 10.0.26100.0 和 LLVM。`build_link.py` 默认从 `downloads/wdk-arm64/c` 读取 WDK，`build_pe.py` 从 `downloads/wimlib/wimlib-imagex.exe` 调用 wimlib。具体路径以各脚本开头的配置为准。单独运行接收脚本时也应保留 `op13-lab/` 的相对目录结构。

| 设置 | 使用者 | 要求 |
| --- | --- | --- |
| `OP13_SERIAL` | [boot_once.py](op13-lab/boot_once.py) | 指定已授权的目标设备序列号。默认使用 `C:\platform-tools` 下的 ADB 与 Fastboot |
| `OP13_USB_VOLUME` | [transfer.py](op13-lab/usb-c/transfer.py) | 仅旧版测试 U 盘流程使用，填已核对的卷 GUID 路径，程序还会检查盘上文件 |
| `OP13_SIGN_SHA1` | [触控构建脚本](src/Op13TouchLive/build_touch_live.cmd) | 本机测试签名证书的指纹 |
| `OP13_WIFI_BENCH` | [wifi_release.py](op13-lab/wifi_release.py) | 只在制作指定 Q 版本的联测包时设置。普通构建使用 Q5 |

测试签名只用于本机测试 PE。不要向公开仓库提交设备标识、签名材料、固件、WIM、RAM 镜像或用户日志。

## 3. 独立 UEFI

独立版默认关闭 `OP13_RAM_PE`、`OP13_DRP_TEST`、`OP13_WIFI_BENCH` 和 `OP13_DIRECT_CABLE`。实际构建以 [dodge 平台配置](src/Mu-Silicium/Platforms/OnePlus/dodgePkg/) 和对应上游构建入口为准。项目使用 RELEASE、AARCH64、`FD_BASE=0xa7100000`、`FD_SIZE=0x300000`、`FD_BLOCKS=0x300`。

编译后检查固件体积、DTB、ACPI 校验和、目标应用与镜像头。先核对已公开的 [v51 校验文件](images/Mu-dodge-WOA-v51-uefi.sha256)。自行重编译的镜像须独立记录哈希，不能直接沿用发行文件的数值。

在公开仓库根目录，手机已处于 Bootloader Fastboot 且设置了 `OP13_SERIAL` 时，可运行只检查模式。

```powershell
& $py .\op13-lab\boot_once.py --uefi --wait 10
```

省略 `--interactive` 时不会请求重启或引导。实际临时引导步骤见[首页](README.md)。`--tested` 和 `--ram` 分别指向本地 v50 RAM、v51 RAM。未指定版本时仍指向 v43。

## 4. 构建 Wi-Fi 和 USB 程序

在完整工作根目录执行。以下以 Q14 和 C9 为例，使用本机测试证书。输出目录必须是新目录，已有版本请保留。`$cert` 指本机测试证书指纹，以下操作不会把驱动安装到电脑。

```powershell
$py = '.\venv\Scripts\python.exe'
$cert = $env:OP13_SIGN_SHA1
& $py .\WOA-Driver-Piano\PianoWcn7860\build_win.py --profile compact --tag q14-compact --test-cert $cert
& $py .\op13-lab\usb-c\build_link.py --tag C9 --test-cert $cert
```

1. 对照 [Q 版本表](op13-lab/V51.md) 选择配置。Q5 用 `ordered`，Q12 用 `scanrings`，Q13 用 `scanfull`，Q14 用 `compact`。驱动输出位于 `PianoWcn7860/out/<tag>/`。
2. 核对签名、驱动哈希与构建清单。自己的签名会改变产物哈希。将已复核的本地驱动哈希更新到 `wifi_catalog.py` 对应条目，在当前 PowerShell 会话设置 `$env:OP13_WIFI_BENCH = 'Q14'`，再运行 `& $py .\op13-lab\build.py`。
3. `build.py` 的 x64 自测使用 `lan-debug/reports/` 下的本地回放样本。ARM64 程序还依赖本机固件。缺少这些文件时，应先补齐本地输入。不要用空样本替代，也不要绕过文件校验。
4. 复核应用内嵌驱动、资源、ARM64 导入与程序哈希。在 `wifi_catalog.py` 填写复核后的应用哈希，电脑端按同一清单识别驱动。C8 包沿用 `transfer.py` 的配置。C9 用 `--usb-retry`，C10 用 `--usb-c10`，C11 用 `--usb-c11`。三个选项互斥且只在 `--wifi-bench` 下有效。在 `build_pe.py` 核对所选 USB 程序的哈希，未指定时仍打包 C8。

Q16 `pjzstock` 对照 Q15 测试原机文件，之后的 `stock=True` 版本继续使用这一组文件。`op13-lab/out/pjz110-local/peach/` 需要本机的 `bdwlan.elf` 和 `regdb.bin`，其余五个沿用 `lan-debug/peach/` 下与原机一致的文件。[输入清单](op13-lab/peach_inputs.py) 对七个文件逐一校验。文件缺失或摘要不同会停止构建，不会退回旧文件。不要跨机型套用板级配置。默认 Q5 和原有测试包沿用各自的输入。

[USB 构建脚本](op13-lab/usb-c/build_link.py) 会检查微软原版文件、过滤驱动、INF、CAT 和输入清单。`extract_usb.py` 可用本地完整 ARM64 ISO 与原始 PE 比对相关文件，`--copy-missing` 只补缺失项。不要混用不同版本的系统驱动。

## 5. 组装 RAM 联测镜像

这里使用本机已校验的 `winpe_hybridswap.img`、`op13-lab/out/pe-offline-01/boot.wim` 和同目录的 `winpe-op13-offline.img`。脚本先处理副本，再校验新 WIM、内嵌应用和整盘镜像。普通 RAM 版与联测版要使用不同的输出目录。

```powershell
$env:OP13_WIFI_BENCH = 'Q14'
& $py .\op13-lab\build_pe.py --from-01 --wifi-bench --usb-retry --name pe-bench-q14
```

C11 的过滤驱动使用 Git 在临时副本中应用 [session-watch.patch](op13-lab/usb-c/session-watch.patch)，额外依赖 [SessionWatch.h](op13-lab/usb-c/SessionWatch.h)。请保留源目录中的 C8 基线文件。`build_link.py --tag C11` 会在生成签名包和复查输入清单时使用相同的临时副本流程，旧包的输入保持不变。

示例复现 Q14 和 C9。请对照[联测清单](op13-lab/wifi_catalog.py)选定一行，在应用、PE 和差分三个阶段使用同一版本。要复测 2.4 GHz 扫描，配置名取 `primary`，驱动目录用 `q28-primary`，PE 目录用 `pe-bench-q28`，环境变量用 `Q28`。Q20 的 USB 选项是 `--usb-c10`，Q21 及后续联测用 `--usb-c11`。复测带热点列表的 Q32 时，使用 `nearby`、`q32-nearby`、`pe-bench-q32` 和 `Q32`，并按下节准备缩放版 C11。选择 USB 程序与启用下一节的固件直连选项是两个独立步骤。

确认上一步成功后再生成差分。`make_ram_delta.py` 的默认目标是 `pe-ram-05`。做其他版本时，显式传入本轮的源镜像和输出目录，避免引用上一次的文件。

```powershell
& $py -c "import sys; sys.path.insert(0,'op13-lab'); import make_ram_delta as m, make_pe_layout as l; d=m.ROOT/'out'/'pe-bench-q14'; m.build(d/'Pe02.delta',new=d/m.OLD.name); l.build(d/'Pe01Meta.h')"
Remove-Item Env:OP13_WIFI_BENCH
```

只把新生成的 `Pe02.delta` 和 `Pe01Meta.h` 放进隔离构建目录的 `Platforms/OnePlus/dodgePkg/Application/PeRam/`。构建 RAM 版启用 `BLD_*_OP13_RAM_PE=1`，专用联测版另启用 `BLD_*_OP13_WIFI_BENCH=1`。逐字节比对重建的 1 GiB 镜像，检查主、备 GPT 和内存盘启动项。原 PE 01 与目标镜像均须通过完整校验。

### 单线直连的固件选项

仅在专用联测中设置 `BLD_*_OP13_DIRECT_CABLE=1`。该选项同时要求 `OP13_RAM_PE=1`、`OP13_WIFI_BENCH=1`、`OP13_DRP_TEST=0`。它跳过引导管理器在 BDS 和 ExitBootServices 时两次强制设置 DWC3 主机模式的操作。WinPE 仍由本机程序核对触控和外设占用后切换驱动。测试时保持手机和电脑直连，不接扩展坞。

### PE 显示缩放

Q31 起的专用配置在清单中设置 `display250=True`。先用已校验的本地包准备 C11，再运行下列命令。脚本把带 DPI 读数的客户端放到单独的 `out/display250/C11/`，不会覆盖现有 C11。

```powershell
& $py .\op13-lab\usb-c\build_link.py --tag C11 --scaled
& $py .\op13-lab\test_pe_display.py
```

在 `build_pe.py` 复核对应客户端哈希。使用 `--from-01 --wifi-bench --usb-c11` 构建时，[pe_display.py](op13-lab/pe_display.py) 调用系统的离线注册表库，只处理从本机 PE 01 提取的 DEFAULT 和 NTUSER.DAT 副本。在两个配置的 `Control Panel\Desktop` 下设置 `Win8DpiScaling=1` 与 `LogPixels=240`，再从新 WIM 读回验证。保留原始分辨率和方向。联测启动器会在 PE 内检查缩放，必要时调用该镜像自带且哈希匹配的 WinXShell。接收端显示系统 DPI、窗口 DPI 和程序使用的比例。数值含义见 [Windows 显示缩放设置](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/dpi-related-apis-and-registry-settings)和 [GetDpiForSystem](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdpiforsystem)。

### Q33 手动连接实验

Q33 采用 Q32 的扫描配置，添加本机连接页和独立的 [Op13Net 网卡驱动](src/WOA-Driver-Piano/PianoWcn7860/Op13Net/)。这个版本需要 ARM64 WDK 的真实 NDIS 头文件和库。请在还原好的工作目录中构建。

```powershell
$radio = '.\WOA-Driver-Piano\PianoWcn7860'
& $py .\op13-lab\station_package.py
& $py "$radio\Op13Net\test_port.py"
& $py "$radio\check_station.py"
& $py "$radio\Op13Net\build_net.py" --tag q33 --exports .\op13-lab\out\net-pe .\op13-lab\out\usb-pe --test-cert $cert
```

`$cert` 是本机已有 PE 测试证书的指纹。使用自己的签名后，在 [station_package.py](op13-lab/station_package.py) 更新三个经过核对的文件摘要。网卡编译后检查可执行文件架构、内核导入、校验和、重定位和栈保护。构建脚本不在电脑安装设备。网卡使用 [NDIS 虚拟适配器](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/ddinstall-section-in-a-network-inf-file)，在 Windows 端显示为以太网，连接由手机上的 Wi-Fi 程序管理。

无线驱动选 `--profile station --tag q33-station`，应用选 `Q33`。PE 构建选 `--from-01 --wifi-bench --usb-c11 --name pe-bench-q33`。WIM 内的 `X:\Op13Net` 有单独校验过的 INF、SYS 和 CAT。Q33 不启动有线报告的自动上传。Q32 不包含这套网卡，不能给正在运行的 Q32 替换一个程序来测试连接。

### Q34 重新扫描与触控恢复

Q34 继承 Q33 的连接设置和 250% 缩放，增加单独构建的触控程序与驱动。保留 Q33 和 PE 01 作为对照。使用已还原的工作目录执行。

```powershell
& $py .\op13-lab\pe_touch.py --tag q34 --test-cert $cert
& $py .\op13-lab\test_touch_recovery.py
& $py "$radio\check_rescan.py"
```

在 [pe_touch.py](op13-lab/pe_touch.py) 中核对基线与两份新文件的 SHA-256。签名应与测试 PE 已信任的触控测试证书匹配。构建只更新独立 WIM 副本的 `\Op13Touch` 目录，不在电脑装载触控驱动。无线驱动、应用和镜像的参数依次为 `rescan`、`q34-rescan`、`Q34` 和 `pe-bench-q34`。使用与 Q33 相同的 USB 和网卡构建选项。

### Q35 热点发现

沿用 Q34 的触控包、网卡和 C11 客户端。选择 `--profile discover --tag q35-discover`，环境变量用 `Q35`，PE 输出目录用 `pe-bench-q35`。用 `check_discover.py` 检查首次被动监听、用户重扫、禁止主动发送的信道和非指定网络的广播搜索。调试台 `F` 只接受相应的本地镜像。

### 固件直连对照

Q21c 与 Q21 使用同一份 PE 01 元数据和差分，仅固件选项不同。手机上的驱动名称仍显示 Q21。普通镜像与扩展坞版默认保持原有主机行为。源文件见 [dodge.dsc](src/Mu-Silicium/Platforms/OnePlus/dodgePkg/dodge.dsc) 和 [PlatformBootManager.c](src/Mu-Silicium/Silicon/Qualcomm/QcomPkg/Library/PlatformBootManagerLib/PlatformBootManager.c)。

### 扩展坞供电实验

扩展坞供电实验单独启用 `BLD_*_OP13_DRP_TEST=1`，不带 RAM PE。它依赖经本机验证的 PmicGlinkDxe 与 GLinkDxe，手机仍可能缺少远端充电服务。默认版不启用此实验。

## 6. 离线验证

刚克隆的仓库可以先对已有公开文件做校验。以下两条使用 Windows、Python 和公开的独立镜像。

```powershell
Get-FileHash .\images\Mu-dodge-WOA-v51-uefi.img -Algorithm SHA256
& $py .\op13-lab\usb-c\host_link.py --test
```

其余测试依赖完整工作区和对应的本地输入。在工作根目录按功能运行。

```powershell
& $py .\op13-lab\test_dodge_menu.py
& $py .\op13-lab\test_advanced.py
& $py .\op13-lab\test_cable_handoff.py
& $py .\op13-lab\test_wifi_bench.py
& $py .\op13-lab\test_peach_inputs.py
& $py .\op13-lab\test_wifi_catalog.py
& $py .\op13-lab\test_lab.py -v
& $py .\op13-lab\test_ram_delta.py
& $py .\op13-lab\test_ram_gpt.py
Get-ChildItem .\op13-lab\usb-c\test_*.py | ForEach-Object { & $py $_.FullName }
$wifi = '.\WOA-Driver-Piano\PianoWcn7860'
Get-ChildItem $wifi -Filter 'check_*.py' | Where-Object { $_.Name -ne 'check_stack.py' } | ForEach-Object { & $py $_.FullName }
& $py "$wifi\check_stack.py" --profile compact
```

菜单测试回放按键、返回、确认和动画。USB 测试覆盖接口选择、状态切换、分帧、异常输入、回显、落盘和 ACK。`check_stack.py` 使用模拟的 ROM 与 QMI 回复，运行在 WMI 和 HTT 之前。实际扫描和 USB 枚举结论只登记在[真机记录](op13-lab/V51.md)。

## 早期版本

- 复现 v35 可从 [UTF-16 LE 补丁](patches/mu-silicium-dodge-woa.patch) 开始，使用 Git 前先在副本中转换为 UTF-8。当前 `src/` 含后来的改动，不能据此重现旧镜像的完整字节。
- v36 至 v40 主要验证 S3910 供电、复位与 ACPI。v41 加入设置菜单和 Shell，v42、v43 调整了中文和横屏。可在 [images](images/) 与 [archive](images/archive/) 对照版本。
- 2026 年 12 月 3 至 19 日的历史提交按阶段文件的最后修改时间（UTC+8）补录。早期触控源码来自 12 月 6 日备份，C1 至 C4 取自各自源码快照，C5 取自当时的工作目录。部分早期版本仅保留镜像。
- [lan-debug](lan-debug/) 中旧的 `lan_server.py` 可能向可达设备开放整个调试目录，仅限隔离网络。WinUSB 诊断不需要启动它。

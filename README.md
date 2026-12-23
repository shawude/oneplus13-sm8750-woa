# OnePlus 13 (SM8750 / dodge) 原生 Windows 11 ARM64 引导套件

> 本文档与配套补丁/脚本由 AI 辅助整理与验证。

在 **OnePlus 13（国行 PJZ110 / `dodge` / 骁龙 8 至尊版 SM8750 / Pakala / Android 17）** 上基于 [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) 实现**不破坏 `/data` 用户数据**、原生 **8 核 Oryon 全开**、**外接供电 USB OTG 键鼠可用** 的 **Windows 11 ARM64** 引导补丁、ACPI 表、工具脚本与历史演进镜像。

## 版本与调试进度

日常使用外接键鼠仍推荐 **v35**。调试工具固定使用 **v43** 的中文横屏镜像。v44 和 v45 保留在历史目录，未替换调试基线。

| 阶段 | 变更与验证范围 |
| --- | --- |
| v36–v40 | 探测 S3910 供电与复位，新增 `TPL0 / OP13T001` 触控节点，接入 TLMM 模拟 SPI。 |
| v41–v45 | 加入 UEFI 设置、Shell 与中文字形，调整横屏绘制、触控上电时序和计时器回退。 |
| WinPE 驱动 | 归档触控代理、调频、A830 及 WCN7860 的适配文件。旧版 Wi-Fi 日志中扫描结果为零，Q2 仍需真机验证。 |
| USB-C 直连 | C3 两次停在 U1，未发现子设备。C4 补齐 USBFN 配置，C5 增加定向重枚举及多帧回显。尚无 C4 或 C5 真机双向收发成功记录。 |

查看 [调试台使用说明](op13-lab/README.md)、[USB-C 分版记录与故障定位](op13-lab/usb-c/README.md) 和 [C1–C5 原始构建校验值](op13-lab/checksums/)。**请勿在电脑上安装实验用 Op13Link.inf**，其 ACPI 匹配范围包含通用 USB 主控制器。

## 目录结构

- [images/](images/) 保存里程碑镜像，[images/archive/](images/archive/) 保存历史构建与探测镜像。
- [src/](src/) 按源码树的相对路径保存修改过的文件，包含 Mu-Silicium、Mu_Basecore、触控、调频及 Piano 驱动。
- [op13-lab/](op13-lab/) 包含电脑端调试台、PE 诊断程序、离线测试与 USB-C 实验源码。[lan-debug/](lan-debug/) 保留有线诊断脚本，仅适合隔离测试网络。
- `winpe-esp-template/`：已调优 BCD 的 WinPE ARM64 引导框架模板（不含 `sources/boot.wim`，放入任意 ARM64 `boot.wim` 即可打包启动）。
- [历史补丁](patches/mu-silicium-dodge-woa.patch) 保留到 v35，包含 8 核、内存封堵、启动 Logo 与 DWC3 Host 切换。该文件沿用 UTF-16 LE 编码，使用 Git 前需先转换为 UTF-8。后续改动见源码目录。
- `acpi/dodge/`：手写生成的 SM8750 最小 ACPI 表（`DSDT.aml`、`APIC.aml`、`FACP.aml`、`GTDT.aml`、`AcpiTables.inf`）。
- `scripts/`：
  - `gen_sm8750_acpi.py` 生成 SM8750 八核、USB0 与 TPL0 的 ACPI 表。
  - `mk_fat32_4k.py` / `mk_winpe_img.sh` / `tune_bcd.bat`：制作 4K 扇区 1024 MB FAT32 WinPE 分区镜像（刷入闲置 `hybridswap`，不动 `/data`）。
  - [bydj/](scripts/bydj/) 保存 BYDJ PE 的启动脚本、桌面配置和 WIM 更新清单。

## 源码归档与本地依赖

12 月 3 日至 19 日的开发记录按各阶段最后修改时间（UTC+8）整理。较早的触控文件来自 12 月 6 日源码备份，USB-C 的 C1–C4 来自各版源码快照，C5 来自工作目录。仅存镜像的阶段无法逐版还原源码。当前源码含 v43 之后的改动。

| 源码目录 | 对照版本 |
| --- | --- |
| `src/Mu-Silicium` | [Mu-Silicium 4.2](https://github.com/Project-Silicium/Mu-Silicium/tree/8c9db110c7676e63c0ced63fe86815028ad84793) 与 v35 补丁。子模块对照 [Mu_Basecore](https://github.com/microsoft/mu_basecore/tree/c96049e1353260dadb7477a5ab70dec868db6c65) 和 [Silicium-ACPI](https://github.com/Project-Silicium/Silicium-ACPI/tree/027e3a301c1ee36a1053a30974e73c1e635927e8)。 |
| `src/Op13SynaTouch` | [nx809j-touch-driver · bf3586c](https://github.com/Flashbang-Time/nx809j-touch-driver/tree/bf3586c51bbb0f8e8139574464a4bfad8fa34b7c) |
| `src/WOA-Driver-Piano` | [WOA-Driver-Piano · 392b21d](https://github.com/xiaomi-pad-8-pro-development/WOA-Driver-Piano/tree/392b21d13288ff492a41e5c6c393c037ddb08029)。`out_win` 只收录改动的 MHI 和 ath12k 源文件。 |

构建时需另备对应的完整源码树、Windows SDK/WDK、PE 和驱动资源，并按本地布局核对脚本中的路径。归档未附带本机签名材料、诊断报告、完整 WIM 或打包了驱动的测试程序。部分回归用例会读取原始构建和报告。

公开版本的 `boot_once.py` 从 `images/` 读取 v43，并用 `OP13_SERIAL` 指定设备。复制脚本使用 `OP13_USB_VOLUME` 指定测试盘的卷 GUID 路径，仍会检查原测试文件的哈希。`build_touch_live.cmd` 从 `OP13_SIGN_SHA1` 读取本机测试证书指纹。

## 已验证功能状态

- [x] **8 核 Oryon 全开**：`Snapdragon (TM) 8 Elite @ 4.32 GHz`，8 逻辑处理器全部在线，无 `0x124` WHEA 蓝屏。
- [x] **完整图形化 Windows 11 桌面**：实测 BYDJ PE V3.0.3 (Win11 24H2 `26100.1742` ARM64) 横屏桌面与任务栏完美渲染，15.1 GB 内存识别正常。
- [x] **USB OTG 外接键鼠（已修复，v35）**：在 UEFI BDS 与 EBS 阶段清除 `QSCRATCH_HS_PHY_CTRL (0x0A6F8810)` 的 Device 模式强制位、将 `DWC3_GCTL[13:12]` 切为 Host 模式并唤醒 USB2/USB3 PHY，配合 `DSDT.aml` 标准 `PNP0D10` 设备，搭配**带独立供电的 Type-C 扩展坞**可由 Windows 原生 `USBXHCI.sys` 直接驱动外接鼠标与键盘。
- [ ] **内置触控屏（Synaptics S3910）**：受限于 QUP1 SE4 `FIFO_IF_DISABLE=1` (GPI-only) 与 UEFI 下 SPMI XPU 供电访问保护 (`FAR 0x0C58A008`)，目前暂不可用，可通过外接供电 OTG 键鼠完整操作。

## 快速启动（临时引导，不修改 boot 与 userdata）

```powershell
fastboot boot images/Mu-dodge-WOA-v35-usb-host.img
```

引导完成后拔掉连接电脑的数据线，插上**带独立供电的 Type-C 扩展坞 + 鼠标/键盘**，在 UEFI 菜单选中 Windows 启动项即可进入可交互的 Windows 11 ARM64 桌面。

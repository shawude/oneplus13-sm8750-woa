# OnePlus 13 (SM8750 / dodge) 原生 Windows 11 ARM64 引导套件

> 本文档与配套补丁/脚本由 AI 辅助整理与验证。

在 **OnePlus 13（国行 PJZ110 / `dodge` / 骁龙 8 至尊版 SM8750 / Pakala / Android 17）** 上基于 [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) 实现**不破坏 `/data` 用户数据**、原生 **8 核 Oryon 全开**、**外接供电 USB OTG 键鼠可用** 的 **Windows 11 ARM64** 引导补丁、ACPI 表、工具脚本与历史演进镜像。

## 目录结构

- `images/`：各阶段里程碑可用镜像（最新推荐：`images/Mu-dodge-WOA-v35-usb-host.img`）。
- `images/archive/`：全过程开发与硬件探测历史镜像（`RELEASE` / `DEBUG` / `v3-v17` / `v22-v34` 等）。
- `src/Mu-Silicium/`：本次修改的全部 10 个 Mu-Silicium 明文源码与启动 Logo 文件，便于直接在线浏览。
- `winpe-esp-template/`：已调优 BCD 的 WinPE ARM64 引导框架模板（不含 `sources/boot.wim`，放入任意 ARM64 `boot.wim` 即可打包启动）。
- `patches/mu-silicium-dodge-woa.patch`：基于 `Mu-Silicium` 的完整源码补丁（含 8 核、内存封堵、纱雾 Logo 与 DWC3 Host 强切修复）。
- `acpi/dodge/`：手写生成的 SM8750 最小 ACPI 表（`DSDT.aml`、`APIC.aml`、`FACP.aml`、`GTDT.aml`、`AcpiTables.inf`）。
- `scripts/`：
  - `gen_sm8750_acpi.py`：SM8750 8 核 Oryon（6+2 簇）+ `USB0 (PNP0D10 @ 0x0A600000, IRQ 0xA5)` ACPI 表生成脚本。
  - `mk_fat32_4k.py` / `mk_winpe_img.sh` / `tune_bcd.bat`：制作 4K 扇区 1024 MB FAT32 WinPE 分区镜像（刷入闲置 `hybridswap`，不动 `/data`）。
  - `bydj/`：BYDJ PE V3.0.3 任务管理器自动打开「性能 -> 8 核逻辑处理器」并居中 `1383x870` 窗口的注入脚本与无 BOM 配置。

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

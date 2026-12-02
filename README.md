# OnePlus 13 (SM8750 / dodge) 原生 Windows 11 ARM64 引导套件

> 本文档与配套补丁/脚本由 AI 辅助整理与验证。

在 **OnePlus 13（国行 PJZ110 / `dodge` / 骁龙 8 至尊版 SM8750 / Pakala / Android 17）** 上基于 [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) 实现**不破坏 `/data` 用户数据**、原生 **8 核 Oryon 全开** 稳定引导 **Windows 11 ARM64** 的完整补丁、ACPI 表、脚本与引导镜像。

## 核心修复要点

1. **修复无 SD 卡槽导致的 `SdccDxe` 卡死重启**：在 `PlatformBootManager.c` 中移除 `gSdCardInitGuid` 触发并在 `DXE.inc` / `APRIORI.inc` 禁用 `SdccDxe`。
2. **完整封堵实机 Android 17 保留内存区（`MemoryMapLib.c`）**：封堵 `gunyah_hyp_region1@bd930000` (`0xBD930000..0xBE360000`) 与 `0xD4E00000..0xE3800000` 等空洞，根治 `WHEA_UNCORRECTABLE_ERROR (0x124)`。
3. **KEP 补丁与 8 核 Oryon SMP**：关闭 `HAS_GIC_V3_WITHOUT_IRM_FLAG_SUPPORT_ERRATA = 0`，开启 `ACTLR_EL1` / `AMCNTENSET0_EL0` 补丁。
4. **手写 SM8750 最小 ACPI 表**：8 核 6+2 Oryon MPIDR + `USB0 (PNP0D10 @ 0x0A600000, IRQ 0xA5)`。

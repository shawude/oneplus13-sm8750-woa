# 一加 13 Windows on ARM

国行一加 13（PJZ110，`dodge`，SM8750）的 UEFI、Windows ARM64 驱动与调试工具。

**目前能进入 WinPE 桌面，能用触屏操作，也能用一根 USB-C 数据线向电脑回传诊断报告。** 带独立供电的扩展坞可接键鼠。Q32 的桌面默认缩放为 250%，已在 2.4 GHz 搜到 7 个热点。连接和上网仍待验证。

[调试台操作指南](op13-lab/README.md) · [USB-C 接线与排错](op13-lab/usb-c/README.md) · [真机测试记录](op13-lab/V51.md) · [构建与验证](BUILD.md)

## 先按用途选入口

| 我手上有什么 | 从哪里开始 | 需要注意 |
| --- | --- | --- |
| 手机、电脑和数据线，手机已进项目的 WinPE | 调试台选 `5`，手机打开对应的 USB-C 测试程序 | 直连电脑即可。没有接扩展坞，传完就可以结束 |
| 手机已装好原 PE 01，电脑有匹配的 RAM 测试镜像 | 调试台选 `T` 或 `R`，在 RAM 版主菜单选 `02 WinPE 测试` | `T` 对应 v50 RAM，`R` 对应 v51 RAM。两个入口都需要本地文件 |
| 已有本地 Q35 联测镜像，需要重扫 | 调试台选 `F` | 先在另一台手机上打开个人热点，再点「重新扫描」。[详细步骤](op13-lab/README.md) |
| 手机已装原 PE 01，电脑有已校验的 Q32 联测镜像 | 调试台选 `S`，按提示确认一次 | 传完报告，关闭 USB 窗口，点「查看热点」。`B` 保留 Q28 对照版 |
| 电脑有 Q33 联测镜像，想测试连接 | 调试台选 `N`，保持数据线直连 | 等扫描和 USB 回传结束，再在手机上选择自己的 2.4 GHz WPA2 个人热点 |
| 有外接电源、扩展坞和键鼠，想复测 USB 主机模式 | 已备好 ARM64 PE 时可用 [v35](images/Mu-dodge-WOA-v35-usb-host.img) | 进入 UEFI 后换接带电源的扩展坞。v35 缺少项目触控节点 |
| 只有公开仓库，想看 UEFI 菜单和高级工具 | [v51 独立版](images/Mu-dodge-WOA-v51-uefi.img) · [SHA-256](images/Mu-dodge-WOA-v51-uefi.sha256) | 可用手机三键操作。这个镜像不含 Windows、RAM 版 `02` 或 WinPE 直连程序 |

[images](images/) 提供独立引导镜像。[WinPE 启动模板](winpe-esp-template/) 需要自行准备 ARM64 的 `sources/boot.wim`。项目测试机已在 `hybridswap` 上准备好 1 GiB 的 PE 01。公开仓库不提供这份基线、RAM 差分、签名材料、专用测试包或真机日志。

## USB-C 接线

手机只有一个 USB-C 口。接键鼠时手机作主机，向电脑传报告时手机作设备。**「恢复扩展坞」会把手机切回 USB 主机模式。** 只有要接回 USB 外设，或程序明确提示需要恢复时才用它。

| 情况 | 怎样接线 |
| --- | --- |
| 一根数据线，手动直连 | 在手机上点「切换到直连模式」，出现「已连电脑」时确认手机和电脑已直连，再点该按钮。若之前一直插着线且电脑报端口复位失败，在此时重新插线 |
| 从扩展坞切到电脑 | 先确认触屏可用，安全弹出 U 盘，拔掉整个扩展坞，再按上面的直连步骤操作。切换后扩展坞上的键鼠会暂时失效 |
| 从电脑切回键鼠 | 等手机显示通信通过，拔掉电脑线，点「恢复扩展坞」。等手机确认主机恢复，再接扩展坞 |
| 专用自动联测镜像 | 从 Fastboot 到 WinPE 可以先保持直连。出现「等待复位」且电脑报代码 43 时，再重插手机端的数据线 |

手动版和自动版都会检查本机的触控服务。自动版由本地程序操作界面，其他机型不能据此假定可以跳过触控检查。具体步骤和出错后的处理见 [USB-C 指南](op13-lab/usb-c/README.md)。

> 电脑使用系统自带的 WinUSB。请勿在电脑上安装 `Op13Link.inf` 或 `Op13Session.inf`。直连收报告无需打开大容量存储，也无需向电脑暴露手机分区。

## 已验证到哪一步

| 功能 | 结论 | 验证范围 |
| --- | --- | --- |
| WinPE 启动与显示 | 已进桌面 | Windows 11 24H2 ARM64，横屏，任务管理器显示 8 个逻辑处理器、15.1 GB 内存 |
| 触控 | 已操作桌面 | Synaptics S3910，配合 `OP13T001`、[Op13TouchLive](src/Op13TouchLive/) 和 [Op13TouchAgent](src/Op13SynaTouch/agent/) |
| WinPE 直连 | C8、C9、C11 已确认，C10 已收两帧 | `1209:0001`。普通版遇到过端口复位失败。专用直连版已连续多轮收到两帧报告，电脑未记录到该错误 |
| 键鼠 | 带电扩展坞通过 | 手机单独给扩展坞供电尚未验证 |
| PE 显示 | 250% 实测通过 | Q31、Q32、Q33、Q35 系统和窗口均回报 240 DPI。原 PE 01 与旧版镜像未变 |
| Wi-Fi | 2.4 GHz 扫描通过 | [Q35 真机记录](op13-lab/V51.md)显示首次扫描访问 11 个信道，发现 7 个热点。Q33、Q35 提供手动连接实验，连接和上网仍需验证 |
| UEFI 直连 | 待验证 | `1209:0002`。v50 报 `Unsupported`，v51 增加了 USB 3.x 描述符 |
| UFS / RPMB | 只读能力信息 | 从 UFS 卡信息和设备路径读取。没有读取 RPMB 内容、密钥或防重放计数器 |
| GPU | 加速待验证 | 已有 [Adreno A830 适配代码](src/WOA-Driver-Piano/PianoA830/)。目前只确认了桌面显示 |

`v` 表示 UEFI 版本，`C` 表示 WinPE 直连程序，`Q` 表示 Wi-Fi 测试版本。更新其中一项不会自动更新另外两项。USB 通信通过只说明报告传输成功，Wi-Fi 结果要看报告里的扫描状态和热点数。

## 临时启动独立 UEFI

以下步骤适用于已解锁、已核对机型的测试机。先保存工作，确保电脑只连接目标设备，并在 Bootloader Fastboot 下操作。以下命令从仓库根目录执行。

```powershell
fastboot devices
fastboot getvar product
fastboot getvar current-slot
fastboot getvar unlocked
Get-FileHash .\images\Mu-dodge-WOA-v51-uefi.img -Algorithm SHA256
Get-Content .\images\Mu-dodge-WOA-v51-uefi.sha256
```

本项目测试机返回 `sun`、`a`、`yes`。同时确认机型为 PJZ110，核对镜像哈希与校验文件一致。任一结果不符或无法确认时先停止，无需切槽或解锁来配合脚本。确认匹配后执行一次临时引导。

```powershell
fastboot boot .\images\Mu-dodge-WOA-v51-uefi.img
```

`Booting OKAY` 表示引导加载器接受了镜像。用音量键移动、短按电源确认。独立版的高级工具在 `03`，RAM 版在 `04`。临时启动命令不刷分区，后续手动选择大容量存储、FFU 等操作有独立风险。

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| [src](src/) | 按上游目录存放的变更文件，需覆盖到对应源码树后构建 |
| [acpi/dodge](acpi/dodge/) · [scripts](scripts/) | ACPI、PE 打包工具和 WIM 更新清单 |
| [op13-lab](op13-lab/) | 电脑接收端、手机端测试程序源码、联测与回归测试 |
| [images/archive](images/archive/) · [patches](patches/) | 旧镜像和早期补丁 |
| [lan-debug](lan-debug/) | 早期有线网络调试工具，仅供隔离测试网络使用 |

测试环境为国行 PJZ110、Android 17 底包、[Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) 和 BYDJ PE V3.0.3（26100.1742）。其他机型、底包和 PE 组合需要独立验证。

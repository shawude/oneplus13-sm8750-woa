# OP13 USB-C：设备端实验记录

仅针对项目中的 PJZ110、v43、26100 ARM64 离线 PE。**不要在电脑或其他设备安装本目录中的 INF**，它匹配的 ACPI 主机标识是通用标识。手机执行程序还会核对专用 PE 文件、ARM64、X:、ACPI 触控节点、唯一 USB 控制器、触控服务、USB 外设已拔出和关键文件哈希。电脑接收端只调用系统内建 WinUSB，不导入证书。

## 已知事实与假设

- `gen_sm8750_acpi.py` 和项目中的 DSDT 只有 `USB0 / ACPI\PNP0D10`，由 USBXHCI 管理。`OP13T001` 是 `TPL0` 触摸占位节点，和 U 盘枚举不是同一台设备。项目的 `PlatformBootManager.c` 在 BDS 和 ExitBootServices 两处调用 `ForceDwc3HostMode`。当前源码还含后续版本的改动；这些文件不视为已逐字节还原 v43 源码。
- 取自手机的 `op13_running.dtb` 包含 `snps,dwc3`、`dr_mode=otg`、`usb-role-switch`，另有 Qualcomm PHY 和 PMIC GLINK UCSI 节点。安卓硬件描述有双角色，不代表当前 PE 已经有完整的 Type-C 角色控制。
- PE 已含微软的 `ufxsynopsys`、`genericusbfn` 和 `USBFunctionController` 类。缺 `ufx01000.sys`、`Services\Ufx01000`、`Control\Wdf\Kmdf\UFX`。两套系统默认都没有本实验的 `Control\USBFN` 配置。完整 ISO 文件名含 26300；取出的 UFX 本体是 ARM64 10.0.26100.1，微软签名通过，Synopsys 与 PE 的文件哈希一致。保留 PE 原版 GenericUsbFn，不混用两套不同版本的该文件。
- C1 经手机手动确认后，实际读到 `U1 / UFX / 子设备无 / 37 / 0xC0000034`。即 PnP 已绑定 UFX，驱动进入 DriverEntry 时失败；不是 PC 数据线故障的证据。0xC0000034 为 STATUS_OBJECT_NAME_NOT_FOUND，并未直接给出对象名。
- C2 的重点是按完整 ISO 的 SYSTEM 配置补回 **`HKLM\SYSTEM\CurrentControlSet\Control\Wdf\Kmdf\UFX\Versions\1\1` 的 `Service` 字符串值 `Ufx01000`**。只写入本轮 PE，回读通过再交给 PnP；值不匹配则停止。WDF 绑定缺项是目前最明确的解释，是否解决以 C2 上机结果为准。附带「恢复扩展坞」按钮，会先要求拔线再尝试重新绑定哈希一致的原装 `usbxhci.inf`，检查根集线器是否启动。
- 没有改动固件、操作物理寄存器或强制 VBUS 供电。若 UFX 初始化通过但没有 Attach/Reset 事件，还需核对板级 PHY、CC、VBUS 和微软驱动需要的通知接口。两套 SYSTEM 均未见 `QcUsbFnSSFilter`。绝不以其他硬件 ID 代替本机设备，也不据此认定只缺一个过滤驱动。

## 从哪看失败

| 手机提示 | 先看什么 |
|---|---|
| X0、P0–P2 | 本轮 PE、触摸、U 盘释放、X: 文件与哈希；此时还没有换驱动。 |
| P3、P3K、P4 | 类服务、KMDF 版本映射或 USBFN 配置。保留原错误码。 |
| P5–P7 | PnP 驱动绑定、设备占用或要求重启。程序不会自动重启。 |
| U1 | 控制器服务、是否出现 USBFN 子设备、问题码和 NTSTATUS；请连服务那行一起拍。 |
| U2–U4 | 打开 GenericUsbFn、端点描述、激活 USB 总线。 |
| U5 | 手机已开始等连接。区分无事件、Attach、Reset、Configured；PC 是否出现新的 USB 设备。 |
| U6–U7 | 手机发送或收 ACK 失败；电脑是否已经落盘。 |
| R0–R3 | 回到 USB 主机模式的步骤，未确认根集线器启动时不要假定已恢复。 |

详细轨迹在 `X:\OP13-Link-C2\status.txt`，重启后消失。设备管理器里的既有 PC 端口 43 错误不计作新的测试事件。恢复主机后还要以实际接上 U 盘可读取为准。

## 协议界限与判据

- 私有实验 ID `1209:0001` 是共享测试值，不唯一，只供本机测试，不作分发。PC 按专用接口 GUID、VID/PID、USB 接口类别、成对的 Bulk 端点和协议一起核对，发现多个候选就停止。没有 HID、存储模拟、ADB、命令执行或全盘访问。
- 手机只读当前 `PianoWcn7860.log` 中指定的诊断行，跳过热点条目，不读取其他用户文件。每次只发 4095 字节、以 0 补齐。即使没有 Wi-Fi 日志，也能测试握手。PC 验证格式、用新文件名写入并回读之后，才发 11 字节 `OP13-ACK/1\n`。
- **手机确认 ACK** 才能证明双向链路；仅看到 VID/PID、PC 记录已写入或软件自测通过均不等价。C2 没有提供任意测试包下发能力。
- 保留记录：`out/C1/SHA256SUMS.txt`、`out/C2/SHA256SUMS.txt`、`out/usb-reports/`。PC 端入口和手机操作见上级目录的说明。

## 复查与构建

在项目根目录用本地 Python 3.12。下列命令不向手机或 U 盘写入任何东西，也不加载主机驱动。

```powershell
$py = '.\venv\Scripts\python.exe'
& $py .\op13-lab\usb-c\inspect_usb.py
& $py .\op13-lab\usb-c\host_link.py --test
& $py .\op13-lab\usb-c\test_usb.py -v
& $py .\op13-lab\usb-c\test_pe_logic.py
& $py .\op13-lab\usb-c\test_transport.py
& $py .\op13-lab\test_lab.py -v
```

- `extract_usb.py --iso "完整 ARM64 ISO 路径"` 从只读源和现有 `out/pe-offline-01/boot.wim` 对照 27 个文件，临时解出的 install.wim 在检查结束后移除；传 `--copy-missing` 只补不存在的本地文件。也可用 `--wim` 直接指定 install.wim。另需 7-Zip、wimlib、Windows SDK 26100、WDK、LLVM、Visual Studio C++、pefile、python-registry。没有将完整安装映像放进测试包。
- `build_link.py --tag C3` 在本地新输出目录编译一份带新标签的构建。INF 未变化时复用既有测试目录签名并核验哈希；测试签名只针对本机 PE 已使用的测试证书。微软原版 SYS 不做修改。x64 版本仅作内嵌数据、排除宿主机、端点和包内容检查，ARM64 GUI 另核对 PE 导入与资源。不要将新标签视为新版本实测。
- 校验脚本对真实 ISO/PE SYSTEM 的类映射做对照，还在临时目录中验证 ACK 时机、写盘失败、异常包、重复接口、U 盘文件保护。测试过程不打开实际 USB 端点。

- test_pe_logic.py 取出已归档 C2 的 C++ 逻辑，在内存模型中验证 KMDF、识别旧 C1、拒绝覆盖冲突值、检测外设和恢复主机状态机。模型的 x64 可执行文件在启动前检查导入表，只允许 8 个基础 kernel32 函数，不连接真实设备。
- test_transport.py 用同一份 C2 代码与 PC 解析器重放 7 组输入（含本机收到的 3 份旧报告），每组模拟 13 条总线/读写路径，包括空记录、短包、损坏 ACK、失败恢复、Full/High/Super Speed。真实的 01:15 归档能留下 654 字节筛选结果，其他两份较早结束的归档各 67 字节。这些数字不是实际 USB 传输记录。

参考：[微软设备端驱动](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-device-side-drivers-in-windows)、[USB 双角色栈](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-dual-role-driver-stack-architecture)、[USBFN 描述符配置](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-registry-settings-for-a-function-controller-driver)、[GenericUsbFn](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/user-mode-services-ufx)、[Type-C 控制器启动要求](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/function-controller-bringup-for-a-usb-type-c-system)、[代码 37](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/cm-prob-failed-driver-entry)、[NTSTATUS 对照](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-erref/596a1078-e883-4972-9bbc-49e60bebca55)、[私有测试编号](https://pid.codes/1209/0001/)。

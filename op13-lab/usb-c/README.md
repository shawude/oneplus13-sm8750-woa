# OP13 USB-C：设备端实验记录

仅针对项目中的 PJZ110、v43、26100 ARM64 离线 PE。**不要在电脑或其他设备安装本目录中的 INF**，它匹配的 ACPI 主机标识是通用标识。手机执行程序还会核对专用 PE 文件、ARM64、X:、ACPI 触控节点、唯一 USB 控制器、触控服务、USB 外设已拔出和关键文件哈希。电脑接收端只调用系统内建 WinUSB，不导入证书。

## C8 真机记录

2026 年 12 月 29 日，v50 RAM 的 WinPE 用单根数据线完成 C8 双向通信。测试时电脑没有安装额外驱动。电脑识别出 `1209:0001`，手机报告 USBFN SuperSpeed，电脑发出新的随机数，手机在第二帧带回相同值。两帧落盘回读通过，手机显示收到最终 ACK。这次传的是 Q4R 的真实 Wi-Fi 失败报告。

| 版本 | 现象 | 处理 |
|---|---|---|
| C6 | 首次到 U5R，只收到 Attach。重新打开后 U1A，找不到子设备 | 区分两轮，检测到已撤销的子设备时提示先恢复主机 |
| C7 | U1C，代码 39，状态 C0000018 | 在提示接线前加载失败。原包出现两个属性不一致的 .data 节 |
| C8 | 实机两帧收发成功 | 用 MSVC 链接 ARM64 WDM 驱动，单独放置 KMDF 上下文类型信息，构建时检查节、导入和重定位 |

C8 的上层过滤驱动只匹配这台测试 PE 的控制器资源。仅在用户确认已经接电脑、UFX 正在运行、DWC3 确认为设备角色后，才会尝试设置控制器会话有效信号。只修改固定的 QSCRATCH 位，结束时恢复，最长 120 秒。不写供电寄存器，也不向电脑开放磁盘、命令行或任意地址访问。实现对照 [Linux dwc3-qcom](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/dwc3-qcom.c) 和 [SM8750 的同类实现](https://github.com/devnotcc/nx789j-woa/blob/main/ui/usbc/nxucm.c#L102-L170)。本次实测不能单独归因于某一处改动。

**UEFI Link** 另用 `1209:0002` 和独立接口 GUID。固件只解析 16 字节请求，PC 校验两次 32 字节响应。它在运行 Windows 前使用，和下面的 WinPE UFX 故障码无关。

## 历史记录

- `gen_sm8750_acpi.py` 和项目中的 DSDT 只有 `USB0 / ACPI\PNP0D10`，由 USBXHCI 管理。`OP13T001` 是 `TPL0` 触摸占位节点，和 U 盘枚举不是同一台设备。项目的 `PlatformBootManager.c` 在 BDS 和 ExitBootServices 两处调用 `ForceDwc3HostMode`。当前源码还含后续版本的改动；这些文件不视为已逐字节还原 v43 源码。
- 取自手机的 `op13_running.dtb` 包含 `snps,dwc3`、`dr_mode=otg`、`usb-role-switch`，另有 Qualcomm PHY 和 PMIC GLINK UCSI 节点。安卓硬件描述有双角色，不代表当前 PE 已经有完整的 Type-C 角色控制。
- PE 已含微软的 `ufxsynopsys`、`genericusbfn` 和 `USBFunctionController` 类。缺 `ufx01000.sys`、`Services\Ufx01000`、`Control\Wdf\Kmdf\UFX`。两套系统默认都没有本实验的 `Control\USBFN` 配置。完整 ISO 文件名含 26300；取出的 UFX 本体是 ARM64 10.0.26100.1，微软签名通过，Synopsys 与 PE 的文件哈希一致。保留 PE 原版 GenericUsbFn，不混用两套不同版本的该文件。
- C1 经手机手动确认后，实际读到 `U1 / UFX / 子设备无 / 37 / 0xC0000034`。即 PnP 已绑定 UFX，驱动进入 DriverEntry 时失败；不是 PC 数据线故障的证据。0xC0000034 为 STATUS_OBJECT_NAME_NOT_FOUND，并未直接给出对象名。
- C2 的重点是按完整 ISO 的 SYSTEM 配置补回 **`HKLM\SYSTEM\CurrentControlSet\Control\Wdf\Kmdf\UFX\Versions\1\1` 的 `Service` 字符串值 `Ufx01000`**。只写入本轮 PE，回读通过再交给 PnP；值不匹配则停止。WDF 绑定缺项是目前最明确的解释，是否解决以 C2 上机结果为准。附带「恢复扩展坞」按钮，会先要求拔线再尝试重新绑定哈希一致的原装 `usbxhci.inf`，检查根集线器是否启动。
- C2 实测显示 P3 服务 0x0000000D，发生在 KMDF 写入与 USB 角色切换之前。C1 运行后已存在服务，触发了此前未跑过的复用分支。原逻辑把查询失败和路径校验失败合成了 0xD。本机只读对照 Ufx01000、Ucx01000、UrsCx01000、USBXHCI、Wdf01000：传 512 KiB 时五次均报 1783，传 8192 字节时五次均能读取。C3 使用 [QueryServiceConfigW 文档规定的 8 KiB 上限](https://learn.microsoft.com/en-us/windows/win32/api/winsvc/nf-winsvc-queryserviceconfigw)，保留原始错误号，并区分 P3O 打开、P3Q 查询、P3T 类型、P3B 路径。当时 PC 端口 43 也未证明手机设备端已启动。
- C3 在 U 盘上的名称为 USB直连-C3.exe，本地构建名为 C3.exe。使用同一微软 UFX、同一测试 INF 和签名目录。x64 实测同一只读函数正常，ARM64 已核对 91 个 PE 导入和 3 项资源。保留已归档的 C1、C2 和 C3，不重新签署旧包。
- 没有改动固件、操作物理寄存器或强制 VBUS 供电。若 UFX 初始化通过但没有 Attach/Reset 事件，还需核对板级 PHY、CC、VBUS 和微软驱动需要的通知接口。两套 SYSTEM 均未见 `QcUsbFnSSFilter`。绝不以其他硬件 ID 代替本机设备，也不据此认定只缺一个过滤驱动。

## C4 修复与验证范围

2026-12-14，C3 的两次手机照片均显示 U1、UFX、子设备无、代码 0、KMDF 有、Ufx01000 与 Synopsys 开、Fn 停。第二次接线后仍未通过。C3 只按实例名前缀查子设备，服务状态也不能反映单个节点的启动状态。

本地 ARM64 10.0.26100.1 `ufx01000.sys` 的 SHA-256 前缀为 `f8a4385e`。对照匹配的微软符号和该版本驱动，发现 C3 生成的 USBFN 有两处缺项。

- `UfxRegistryDeviceRead` 在根键存在时先打开相对的 `Default`（RVA 42D94–42E18），失败进入清理分支。C4 在自有易失树补 `USBFN\Default`，填入设备版本 0100 和三个设备类属性 0，沿用根键的实验 VID、PID 和字符串。
- 该版本会同时验证当前配置和名为 `Default` 的配置，且各自的 `InterfaceList` 需要至少一项（RVA 47770–477F8、47C4C–47C98）。C4 给 `Configurations\Default` 和 `Configurations\OP13Lab` 设置相同的单项 `GENERICUSBFN` 列表及 WinUSB 兼容描述符。保留 `IncludeDefaultCfg=0`，避免将两份列表合入同一配置。未改 SYS、INF、UEFI 或 USB 角色策略。
- 首次创建后重新打开核对两棵树。已有 C1–C3 仅在项目标识、设备信息、所选配置、双零结束的多字符串和描述符逐字节匹配时才补两个都不存在的子键。遇到冲突就停止。已绑定旧 UFX 的同轮 PE 需要先恢复主机再切换。此时 C4 提示 P4R，不在运行中的 UFX 下修改配置。
- C4 在切换前尝试打开仅本轮的 UFX 和 Synopsys 实时事件跟踪，只保留有限条诊断摘要。ETW 不可用时仍继续 USB 测试。U1 同时按 ACPI 控制器直属子节点的硬件 ID、兼容 ID 和服务名判断，区分驱动已绑定和节点已启动。日志写在 PE 的 X:，不经 USB 自动上传 ETW 数据。原测试 U 盘上的 `OP13\USB直连-C4.exe` 已与电脑构建逐字节核对。以上静态检查和离线模拟不能确认真机枚举或双向传输。

## C5 修改与验证范围

2026-12-19，仍用 v43、原测试 INF/CAT 和微软驱动。没有改分区、切换固件角色、加入常驻服务或向 PC 安装驱动。C4 的配置只有在项目标识、设备信息和描述符完整匹配时才能复用。

- **U1**　保留 C4 两处 Default 配置。若等待约 3.6 秒后接口仍未出现，且确认绑定 UFX 的唯一控制器已启动、无问题码、查询成功、完全没有子设备，向该控制器发一次[异步重新枚举请求](https://learn.microsoft.com/windows/win32/api/cfgmgr32/nf-cfgmgr32-cm_reenumerate_devnode)。不会全机扫描或强制重装。R0 表示请求已受理，R 加其他值是 CM 返回码，-0 表示未触发。以实际子设备和应用接口为准。
- **U3/U5**　参考[红魔 nxlink](https://github.com/devnotcc/nx789j-woa/blob/main/tools/nxlink/phone/nxlink.cs#L230-L271) 和本地 26100 的 UFX 符号，优先读 GET_CLASS_INFO_EX，遇到不支持的接口再用旧调用。控制请求成功且报告长度为零时，先前清空的输出缓冲区仍须含有效成对端点或合法事件。零填充、错向端点、同一个管道 ID、截短及未知事件均拒绝。实际数据收发始终检查长度。Attach 可能由驱动主动报告，不能证明电脑已识别手机。
- **双向验证**　每帧固定 4095 字节。首行设备信息之后为 `usb_c5 round=0 echo=00000000 speed=2 events=134` 形式的状态，速率 1/2/3 分别对应 Full/High/Super，4 表示尚无速率，events 按事件枚举值置位。电脑发 21 字节的 `OP13-NEXT/1 XXXXXXXX\n`，手机只接受八位非零大写十六进制值，重新采样并回传递增的序号和校验值。随机回显用来确认本轮双向收发，不验证设备身份。默认两帧，电脑端 `--samples` 可选 2–20，第 3 帧起间隔 1 秒。只保存最后一帧。电脑仍接受旧版单帧，C5 手机必须使用新版电脑接收端。
- **证据边界**　C3 的 U1 属于接口出现前的失败。U3/U5 兼容改动只作用于后续阶段。测试程序通过模拟 WinUSB 和 IOCTL 校验握手、异常及恢复路径，不代表本机 DWC3、CC、VBUS 或真实传输已经通过。

## 从哪看失败

| 手机提示 | 先看什么 |
|---|---|
| X0、P0–P2 | 本轮 PE、触摸、U 盘释放、X: 文件与哈希；此时还没有换驱动。 |
| P3、P3K、P4 | 类服务、KMDF 版本映射或 USBFN 配置。保留原错误码。 |
| P5–P7 | PnP 驱动绑定、设备占用或要求重启。程序不会自动重启。 |
| P4R | 旧设备模式仍在运行。保持 USB 口空置，先恢复扩展坞，成功后再点切换。 |
| U1C / U1A | 控制器未就绪 / 未发现目标通信子设备。保留直接子设备总数、Fn、问题码和 ETW 行。 |
| U1B / U1G | 通信子设备未启动 / 已启动但应用接口未发布。保留 NTSTATUS 与 ETW 行。 |
| U1Q / U1D | 设备树或接口查询失败 / 同一 GUID 出现多个接口。不会盲选接口。 |
| U2–U4 | 打开接口、读取端点及激活总线。U3L 为长度异常，U3P 为管道无效。 |
| U5A / U5R / U5C | 未收到连接或复位 / 只见 Attach 未复位 / 复位后未配置。保留事件掩码及速率。 |
| U5E / U5L / U5S / U5P / U5T | 事件无效、事件长度异常、速率不支持、端点不匹配、总线关闭。 |
| U6–U7 | 发送失败、短写、回显请求或最终 ACK 不符合协议。核对电脑端是否已升级和保存。 |
| R0–R3 | 回到 USB 主机模式的步骤，未确认根集线器启动时不要假定已恢复。 |

详细轨迹在 `X:\OP13-Link-C5\status.txt`，重启后消失。ETW 行的两个数是事件总数和错误数，U 和 S 分别代表 UFX 和 Synopsys。可见驱动文件与行号、状态码或最近状态名。设备管理器里的既有 PC 端口 43 错误不计作新的测试事件。恢复主机后还要以实际接上 U 盘可读取为准。

## 协议界限与判据

- 私有实验 ID `1209:0001` 是共享测试值，不唯一，只供本机测试，不作分发。PC 按专用接口 GUID、VID/PID、USB 接口类别、成对的 Bulk 端点和协议一起核对，发现多个候选就停止。没有 HID、存储模拟、ADB、命令执行或全盘访问。
- 手机只读当前 `PianoWcn7860.log` 中指定的诊断行，跳过热点条目，不读取其他用户文件。每次只发 4095 字节、以 0 补齐。即使没有 Wi-Fi 日志，也能测试握手。PC 验证格式、用新文件名写入并回读之后，才发 11 字节 `OP13-ACK/1\n`。
- **手机确认 ACK** 才能证明双向链路；仅看到 VID/PID、PC 记录已写入或软件自测通过均不等价。C5 没有提供任意测试包下发能力。
- 构建校验在 `out/C5/SHA256SUMS.txt`，旧包和源码留在原目录。电脑收到合法报告后才会在 `out/usb-reports/` 下生成文件。PC 端入口和手机操作见上级目录的说明。

## 复查与构建

在项目根目录用本地 Python 3.12。下列命令不向手机或 U 盘写入任何东西，也不加载主机驱动。

```powershell
$py = '.\venv\Scripts\python.exe'
& $py .\op13-lab\usb-c\inspect_usb.py
& $py .\op13-lab\usb-c\host_link.py --test
& $py .\op13-lab\usb-c\test_usb.py -v
& $py .\op13-lab\usb-c\test_c5_host.py -v
& $py .\op13-lab\usb-c\test_pe_logic.py
& $py .\op13-lab\usb-c\test_pnp.py
& $py .\op13-lab\usb-c\test_ufx_trace.py
& $py .\op13-lab\usb-c\test_transport.py
& $py .\op13-lab\test_lab.py -v
```

- `extract_usb.py --iso "完整 ARM64 ISO 路径"` 从只读源和现有 `out/pe-offline-01/boot.wim` 对照 27 个文件，临时解出的 install.wim 在检查结束后移除；传 `--copy-missing` 只补不存在的本地文件。也可用 `--wim` 直接指定 install.wim。另需 7-Zip、wimlib、Windows SDK 26100、WDK、LLVM、Visual Studio C++、pefile、python-registry。没有将完整安装映像放进测试包。
- `build_link.py --tag C8 --test-cert <本机测试证书指纹>` 在本地新输出目录编译一份带新标签的构建。C8 复用包时会检查 INF、CAT、过滤驱动及其构建输入。测试签名只针对本机 PE 已使用的测试证书。微软原版 SYS 不做修改。x64 版本仅作内嵌数据、排除宿主机、端点和包内容检查，ARM64 GUI 另核对 PE 导入与资源。不要将新标签视为新版本实测。
- 校验脚本对真实 ISO/PE SYSTEM 的类映射做对照，还在临时目录中验证 ACK 时机、写盘失败、异常包、重复接口、U 盘文件保护。测试过程不打开实际 USB 端点。

- test_pe_logic.py 使用内存模型核对 KMDF、USBFN、C1–C4 配置兼容、外设保护与主机恢复。
- test_pnp.py 模拟 CM 调用，检查空控制器只申请一次重新枚举，异常、有子设备或主机状态都跳过。test_ufx_trace.py 核对 ETW 模板与清理路径。
- test_transport.py 对 7 组输入各重放 34 种路径，将 C++ 生成的两帧报告交给 PC 接收逻辑并逐字节核对 NEXT 和 ACK。test_c5_host.py 覆盖 2–20 帧、乱序、重放、读写失败和旧协议。模拟报告存入临时目录，未计入真机报告。

参考：[微软设备端驱动](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-device-side-drivers-in-windows)、[USB 双角色栈](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-dual-role-driver-stack-architecture)、[USBFN 描述符配置](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-registry-settings-for-a-function-controller-driver)、[GenericUsbFn](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/user-mode-services-ufx)、[Type-C 控制器启动要求](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/function-controller-bringup-for-a-usb-type-c-system)、[代码 37](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/cm-prob-failed-driver-entry)、[NTSTATUS 对照](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-erref/596a1078-e883-4972-9bbc-49e60bebca55)、[私有测试编号](https://pid.codes/1209/0001/)。

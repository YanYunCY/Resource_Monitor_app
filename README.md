# Resource Monitor

一个以低资源占用为首要目标的 C++20 桌面资源监控器。首个应用目标是 Windows 10/11 x64 原生托盘程序，界面路线采用 Win32、Direct2D 和 DirectWrite，不使用第三方 GUI 框架。

## 当前阶段

当前仓库已有可独立构建和测试的纯 C++ 核心，并已具备可运行的原生 Win32 应用纵切：

- 指标与快照领域模型；
- 后台采样协调器；
- 基于 `GetSystemTimes` 的 Windows CPU 使用率采集器；
- 基于 `GlobalMemoryStatusEx` 的物理内存使用率采集器；
- Windows 系统卷已用/总容量，以及系统卷读写吞吐；
- 活动物理网卡的汇总接收/发送吞吐；
- 选定主独立显卡的最忙引擎使用率与独立显存已用/总量；
- 可见的采样停止状态与托盘手动重新采样恢复；
- 保留为平台无关测试夹具的合成采集器；
- 隐藏 Win32 宿主窗口、托盘图标和弹出面板；
- Direct2D/DirectWrite 绘制路径；
- CTest 测试套件，包含由 Job Object 兜底清理的跨进程 Win32 smoke protocol；
- Visual Studio 2022 x64 Debug/Release 预设和可复用的编译器警告配置。

应用通过 Windows `GetSystemTimes` 采集系统 CPU 使用率，并通过 `GlobalMemoryStatusEx` 采集物理内存使用率。CPU 首次成功读取会显示“正在准备”；后续有效区间显示百分比；API 失败或计数器异常显示“暂时不可用”，并在后续采样中自动重新建立基线。内存读取失败不会影响 CPU 基线，CPU 失败也不会抑制有效内存数据。

磁盘容量针对 Windows 系统目录所在卷，不硬编码为 `C:`。容量使用卷的总字节数与总空闲字节数计算“已用/总量”，不会把当前调用者配额误当作整卷空闲空间。系统卷读写速率来自持久 PDH `LogicalDisk` 计数器；首个有效观测用于建立基线并显示“正在准备”，后续真实空闲显示 `0 B/s`。容量采集与 PDH 速率对相互独立，读写两个方向保持原子状态；任一磁盘来源失败都不会抑制 CPU、内存或网络数据。

网络吞吐汇总活动的物理硬件接口，排除 loopback、tunnel 和虚拟/过滤接口，并按稳定接口身份计算实际采样时间内的接收/发送速率。没有物理网卡时显示“未检测到”；存在物理硬件但当前没有活动接口时，接收和发送都显示真实的 `0 B/s`。接口变化、计数器回退或 API 失败会重置速率基线，避免负值、半对或过期数据。

GPU 行只表示一块选定的主独立显卡，不表示集成显卡或所有显卡的合计。应用用 DXGI 枚举适配器、以 DXCore 的硬件/集成属性筛选独显，再用 PDH 实例中的 LUID 关联实际有 GPU Engine 数据的逻辑适配器；共享 PCI 身份的重复 DXGI 记录会按 LUID/PCI 身份确定性去重，绝不跨 LUID 汇总。多块候选物理独显优先选择独立显存总量最大的设备，再使用稳定 PCI/LUID 次序打破平局。

`独显使用率` 来自持久 English PDH `\GPU Engine(*)\Utilization Percentage`。进程实例先按 `(LUID, phys, engtype)` 分组求和，界面显示其中最忙引擎组，而不是把不同引擎相加。`独显显存` 的已用值来自同一持久查询中的 `\GPU Adapter Memory(*)\Dedicated Usage`，总量只来自所选 DXGI 适配器的 `DedicatedVideoMemory`，并以“已用 / 总量”显示；不使用进程局部的 DXGI `CurrentUsage`，也不显示 Budget。首次有效 PDH 采样建立基线，使用率和已用显存处于“正在准备”，总量可独立可用；后续成功采样才发布数值。真实空闲 GPU 和真实 0 字节已用显存均作为可用的零值展示。

没有结构化硬件独显时，`独显使用率` 和 `独显显存` 都精确显示 `— / 未检测到独立显卡`。固定 GPU 标签为 `独显使用率`、`独显显存`、`独显温度`。`独显温度` 始终明确显示 `— / 不支持`，当前版本不接入温度后端，也不虚构数值。普通 GPU 枚举、PDH 或数值校验失败只影响对应 GPU 指标，不会停止采样线程或压制 CPU、内存、磁盘、网络数据。

容量和速率使用 IEC 单位 `B`、`KiB`、`MiB`、`GiB`（大容量还可使用 `TiB`、`PiB`、`EiB`）。真实数值 0 与不可用状态严格区分。CPU 温度仍明确显示为“不支持”，项目不会为此虚构温度或默认安装传感器驱动；`SyntheticCollector` 仅保留为平台无关的确定性测试夹具。

如果异常逃逸出采集或快照发布，CPU、内存、系统卷容量、磁盘读写、网络收发、独显使用率和独显显存共九项动态指标都会显示 `— / 采样已停止`；CPU 温度保留原能力状态，独显温度固定为“不支持”。此时托盘右键菜单提供“重新采样”；应用不会自动重试。手动恢复会创建新的采集器、GPU provider 和采样 generation，并一直保留停止展示，直到新 generation 的第一张真实快照到达。新 generation 的首张 Snapshot sequence 为 `0`，CPU/磁盘/网络/GPU 的采样基线全部重建；有独显时 GPU 的 PDH 指标重新预热，没有独显时仍显示精确的独显缺失状态。新采集器的 sequence 从头开始，因此进程内快照身份是 `(sampling generation, snapshot sequence)`，不能跨 generation 只比较 sequence。

跨进程 smoke protocol v5 仅在测试以 `--smoke-test` 和唯一 token 启动时启用。Windows x64 共享状态严格为 1344 字节：完整保留冻结的 1088 字节既有前缀，再在偏移 1088/1152/1216/1280 依次追加独显使用率和独显显存的 value/status 缓冲区。GPU 温度不是协议追加字段。协议用于验证真实进程中的十项展示、托盘注册、弹窗切换、隐藏按需绘制、鉴权拒绝、九项动态字段停止、fresh-generation 恢复和正常退出。`tools/ResourceMonitorSmokeControl.ps1` 提供离线 `ValidateAbi`，以及鉴权 `Query`、`Toggle`、`Fault`、`Restart`、`Exit` 控制；普通启动不会创建该协议。

弹窗首选 client 为 360 x 366 DIP，沿用 12 DIP 工作区边距，支持 96/120/144/192 DPI、负坐标显示器和小工作区裁剪 fallback。GPU 带位于顶部摘要与磁盘带之间，使用率/温度为等宽侧单元，显存为较宽中间单元。

2026-07-21 的非管理员探针验证了 English PDH wildcard 的两阶段数组读取、包含空 `engtype` 的实例语法、进程实例后缀变化、同一 PCI 身份对应多个逻辑 LUID 而只有部分 LUID 有引擎证据，以及 DXGI/PDH 在无需提权时可用。这些是解析、去重、locale 与权限设计的实测证据，不是可移植的实例数量、适配器名称、PCI ID 或 LUID 常量，产品和测试都不会硬编码该主机观测。

当前 GPU 范围明确不包括：集成显卡展示或适配器选择器；多独显聚合、逐显卡/逐进程/逐引擎 UI；显存 Budget、共享显存、进程局部 DXGI `CurrentUsage`；PCIe 流量、时钟、风扇、电压、功耗、节流、编码器细节或历史；GPU 温度后端、NVML、ADL、厂商 API/DLL、私有/内核驱动、管理员提权或安装工作；以及 D3DKMT。D3DKMT 只保留为未来独立设计与验证后的候选，运行时间单位是 100 纳秒 tick，绝不能按“微秒”注释参与算术；探针观察到 Basic Render Driver 节点查询返回 `STATUS_INVALID_PARAMETER`，也不能把它当作当前 fallback。

其他当前未实现项包括历史、持久化、告警、设置、自启、单实例约束、全卷/每进程磁盘统计、单网卡/每进程网络拆分、网速测试、SMART 和磁盘温度。在超过 64 个逻辑处理器且使用多个处理器组的系统上，当前实现不承诺严格的跨组整机 CPU 聚合。`RESOURCE_MONITOR_BUILD_WIN32_APP` 控制 Windows 应用目标；非 Windows 环境仍可配置和使用平台无关核心。

## 技术路线与开发环境

Windows 应用路线：

- C++20 与 CMake 3.27 或更高版本；
- Visual Studio 2022 Build Tools 或 Visual Studio 2022；
- “使用 C++ 的桌面开发”工作负载和 Windows SDK；
- 原生 Win32 托盘与窗口 API；
- Windows SDK 提供的 Direct2D 和 DirectWrite。

项目不依赖第三方 GUI 工具包，也不安装第三方 GUI 依赖。

## 配置、构建与测试

Debug：

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug
ctest --preset windows-debug
```

Release：

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
```

这些预设使用 `Visual Studio 17 2022` 的 x64 生成器，不依赖 Ninja。只构建当前核心目标可使用：

```powershell
cmake --build --preset windows-debug --target resource_monitor_core
```

## 数据可信原则

所有指标必须区分“真实数值 0”和“不可用”：

- 只有成功采集的指标才包含数值；
- 不支持、权限不足、超时或暂时失败时显示明确状态；
- 绝不使用 `0` 冒充缺失的温度、电压、频率或使用率。

项目不会为了读取传感器而自行开发或默认安装内核驱动。Windows CPU 使用率来自系统时间计数器，物理内存使用率来自系统内存状态，磁盘数据来自系统卷与 PDH，网络数据来自 Windows 接口表，GPU 使用率/已用独立显存来自 PDH，独立显存总量来自 DXGI；未实现的指标不会由合成数据冒充真实设备数据。

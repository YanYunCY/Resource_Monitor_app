# Resource Monitor

一个以低资源占用为首要目标的 C++20 桌面资源监控器。首个应用目标是 Windows 10/11 x64 原生托盘程序，界面路线采用 Win32、Direct2D 和 DirectWrite，不使用第三方 GUI 框架。

## 当前阶段

当前仓库已有可独立构建和测试的纯 C++ 核心，并已具备可运行的原生 Win32 应用纵切：

- 指标与快照领域模型；
- 后台采样协调器；
- 基于 `GetSystemTimes` 的 Windows CPU 使用率采集器；
- 基于 `GlobalMemoryStatusEx` 的物理内存使用率采集器；
- 保留为平台无关测试夹具的合成采集器；
- 隐藏 Win32 宿主窗口、托盘图标和弹出面板；
- Direct2D/DirectWrite 绘制路径；
- CTest 测试套件，包含由 Job Object 兜底清理的跨进程 Win32 smoke protocol；
- Visual Studio 2022 x64 Debug/Release 预设和可复用的编译器警告配置。

应用当前通过 Windows `GetSystemTimes` 采集系统 CPU 使用率，并通过 `GlobalMemoryStatusEx` 采集物理内存使用率。CPU 首次成功读取会显示“正在准备”；后续有效区间显示百分比；API 失败或计数器异常显示“暂时不可用”，并在后续采样中自动重新建立基线。内存读取失败不会影响 CPU 基线，CPU 失败也不会抑制有效内存数据。CPU 温度仍明确显示为不支持，`SyntheticCollector` 仅保留为平台无关的确定性测试夹具。

跨进程 smoke protocol 仅在测试以 `--smoke-test` 和唯一 token 启动时启用，用于验证真实进程中的托盘注册、CPU/内存合法展示状态、弹窗切换、隐藏按需绘制、重复切换稳定性、鉴权拒绝和正常退出；普通启动不会创建该协议。尚未实现其他硬件指标、历史、设置或自启。在超过 64 个逻辑处理器且使用多个处理器组的系统上，当前实现不承诺严格的跨组整机聚合。`RESOURCE_MONITOR_BUILD_WIN32_APP` 控制 Windows 应用目标；非 Windows 环境仍可配置和使用平台无关核心。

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
- CSV 中不可用值留空；
- 绝不使用 `0` 冒充缺失的温度、电压、频率或使用率。

项目不会为了读取传感器而自行开发或默认安装内核驱动。Windows CPU 使用率来自系统时间计数器，物理内存使用率来自系统内存状态；尚未实现的其他指标不会由合成数据冒充真实设备数据。

# Win32 托盘与合成采样纵切设计

> 历史设计/实施记录,反映编写时点的范围,不代表当前状态;当前状态见 README.md。

**日期：** 2026-07-11
**状态：** 已确认技术路线

## 目标

在现有纯 C++20 核心上实现 Windows 10/11 x64 的第一条原生 GUI 纵切：程序常驻系统托盘，点击后显示轻量无边框面板，使用 Direct2D/DirectWrite 按需绘制合成 CPU 使用率，并将不支持的 CPU 温度显示为不可用状态。

本纵切用于验证低资源界面的完整数据流、线程边界、托盘生命周期与“真实 0 不等于不可用”规则，不接入真实硬件采集。

## 技术选择

- 窗口、消息循环和菜单：Win32 Unicode API。
- 托盘：`Shell_NotifyIconW`，包含显示/隐藏与退出操作。
- 绘制：Direct2D + DirectWrite，使用 Windows SDK 自带库，不引入 Qt、QML、Electron、WebView 或其他 GUI 框架。
- 核心：继续复用现有 `MetricSample`、`Snapshot`、`ICollector`、`SyntheticCollector` 和 `SamplingCoordinator`。
- 构建：C++20、CMake、Visual Studio 2022 x64。

## 架构

```text
SyntheticCollector
       │
SamplingCoordinator（工作线程）
       │ Snapshot
       ▼
SnapshotMailbox（线程安全，只保留最新快照）
       │ PostMessageW(WM_APP_SNAPSHOT_READY)
       ▼
Win32 UI 主线程
       ├── TrayIcon
       ├── PopupWindow
       └── D2DRenderer / DirectWrite
```

### 核心与 UI 边界

采集线程不得访问 HWND、托盘对象或 Direct2D/DirectWrite 资源。采集回调把最新快照放入 `SnapshotMailbox`，然后通过自定义窗口消息唤醒 UI。邮箱只保存一个最新快照，并使用“通知已挂起”标记避免为每个采样点无限投递消息。

UI 线程收到消息后取走最新快照、更新展示状态，并仅在窗口可见时调用 `InvalidateRect`。Direct2D 和 DirectWrite 对象只在 UI 线程创建、使用和销毁。

## 组件

### `SnapshotMailbox`

- `publish(Snapshot)`：替换旧快照；返回 `true` 表示本次从“无待处理通知”切换到“有待处理通知”，调用方此时投递窗口消息；挂起期间后续发布返回 `false`。
- `takeLatest()`：由 UI 线程取走最新快照并清除通知状态。
- `notificationFailed()`：仅在 `PostMessageW` 返回失败时调用；清除通知挂起标记但保留最新快照，使下一次发布可以重新请求通知。
- 目标是合并高频更新，而不是形成无界队列。

### `MetricFormatter`

- CPU ratio 以百分数显示。
- 真实 `0.0` 显示为 `0%`。
- `NotSupported` 等非 Available 状态显示 `—`，并提供简短状态文本。
- 格式化不依赖 Win32，使用纯 C++ 单元测试覆盖。

### `TrayIcon`

- 使用 `NOTIFYICONDATAW` 和 `Shell_NotifyIconW`。
- 左键切换弹窗显示状态。
- 右键菜单包含“显示/隐藏”和“退出”。
- 资源管理器重启后通过 `TaskbarCreated` 注册消息重新添加托盘图标。
- 程序退出时可靠删除托盘图标。

### `PopupWindow`

- 使用无边框 `WS_POPUP` 窗口，不使用持续动画。
- 面板显示后切换前台采样；隐藏后切换后台采样。
- 首批使用按 DPI 缩放的 360×220 DIP 紧凑尺寸；显示时读取光标所在显示器的工作区，将窗口右下角放在工作区右下角内缩 12 DIP 的位置，并把最终矩形约束在工作区内。复杂的托盘图标精确锚定留待后续切片。
- 失去焦点时隐藏，但右键托盘菜单交互不能造成错误退出。

### `D2DRenderer`

- 延迟创建 D2D render target 和 DirectWrite text formats。
- 在 `WM_PAINT` 中执行 `BeginDraw/EndDraw`。
- 首批只画标题、CPU 使用率和 CPU 温度状态，不创建曲线和持续帧循环。
- 处理 `D2DERR_RECREATE_TARGET`，只丢弃设备相关资源，下一次绘制再创建。
- 使用系统 DPI 调整窗口尺寸与文字，不假设固定 96 DPI。

### `WinMain/AppController`

- 使用 `wWinMain`。
- 设置进程 DPI awareness。
- 注册窗口类、创建消息窗口/弹窗、托盘图标与采样协调器。
- 采样回调只发布快照并投递自定义消息。
- 退出顺序为：停止采样、删除托盘图标、销毁窗口和图形资源、退出消息循环。

## 数据流

1. 应用启动时创建隐藏弹窗和托盘图标。
2. `SamplingCoordinator` 以后台周期启动并立即生成首个合成快照。
3. 回调将快照写入 `SnapshotMailbox`；需要时投递 `WM_APP_SNAPSHOT_READY`。
4. UI 线程消费最新快照。窗口隐藏时只更新内存中的展示状态，不绘制。
5. 用户点击托盘图标显示面板，切换前台采样并立即请求重绘。
6. 用户隐藏面板后切换后台采样，不再发生绘制。
7. 用户选择退出，按既定顺序释放资源。

## 错误处理

- 托盘添加失败时显示一次原生错误对话框并退出，避免形成无法操作的后台进程。
- Direct2D/DirectWrite 初始化失败时报告 HRESULT 并退出首批应用；后续可加入 GDI 文本降级，但不属于本纵切。
- `PostMessageW` 失败时恢复邮箱的可通知状态，使下一次发布能够重试通知。
- 采集器异常不得跨越线程入口；本纵切的合成采集器不抛异常，真实采集器隔离在后续设计中处理。
- UI 不把不可用指标显示为 0。

## 构建调整

- 删除根 CMake 中全部 Qt 探测和 Qt 文档。
- 新增仅 Windows 构建的 `ResourceMonitor` WIN32 可执行目标。
- 链接 `d2d1`、`dwrite`、`shell32`、`user32`、`gdi32`、`ole32`。
- 保留现有 `resource_monitor_core` 和纯 C++ 测试。
- 非 Windows 平台本阶段只构建核心，不生成 Win32 应用。

## 测试与验收

### TDD 单元测试

- `SnapshotMailbox`：多次发布只返回最新快照；挂起通知时不重复请求投递；消费后下一次发布会再次请求通知；`notificationFailed()` 后保留最新快照且允许下一次发布重试通知。
- `MetricFormatter`：真实零值显示 `0%`；有效比例正确格式化；不可用值显示 `—`；状态文本与 Availability 对应。
- 可见性策略：显示映射前台周期，隐藏映射后台周期。

### 构建验证

- Debug 与 Release 均配置、构建、运行 CTest。
- 所有项目代码以 `/W4 /permissive- /Zc:__cplusplus` 编译。
- `git diff --check` 无错误。

### 端到端 smoke test

- 应用启动后托盘图标出现，主面板默认隐藏。
- 左键可以显示与隐藏面板。
- 面板显示合成 CPU 使用率；CPU 温度显示 `—`，不显示 `0 °C`。
- 右键菜单显示正确动作并可正常退出。
- 面板隐藏期间不触发 `WM_PAINT` 持续循环。
- 反复显示/隐藏 50 次不崩溃、不增加窗口或线程数量。

## 明确不在本纵切内

- 真实 CPU、内存、GPU、磁盘、网络采集。
- 历史曲线、CSV、设置窗口、主题、自启。
- 透明度、鼠标穿透、完整多屏托盘锚定。
- macOS/Linux GUI。
- GDI 降级渲染。

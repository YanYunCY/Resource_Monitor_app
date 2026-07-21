# Win32 Tray Synthetic Slice Implementation Plan

> 历史设计/实施记录,反映编写时点的范围,不代表当前状态;当前状态见 README.md。未勾选的 `[ ]` 是冻结的执行前标记,对应工作已在后续提交完成。

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在现有纯 C++20 核心上实现一个低资源占用的 Windows 原生托盘应用，以 Direct2D/DirectWrite 按需显示合成 CPU 使用率和 CPU 温度不可用状态。

**Architecture:** `SamplingCoordinator` 在工作线程采样，将不可变 `Snapshot` 发布到只保留最新值的 `SnapshotMailbox`；邮箱通过 `PostMessageW` 唤醒隐藏的普通顶层宿主窗口。UI 线程把快照映射为纯展示状态，只有弹窗可见时才请求 Direct2D 绘制。退出时必须先停止并 join 采样线程，再销毁 HWND 和图形资源。

**Tech Stack:** C++20、CMake 3.27+、Visual Studio 2022 x64、Win32 Unicode API、Shell_NotifyIconW、Direct2D、DirectWrite、CTest。

## Global Constraints

- 禁止 Qt、QML、Electron、WebView 和第三方 GUI 框架。
- 不实现真实硬件采集、历史曲线、CSV、设置、主题、自启或驱动。
- 真实数值 `0` 必须与不可用严格区分；不可用温度不能显示为 `0 °C`。
- 采集线程不得访问 HWND、托盘、Popup 或 Direct2D/DirectWrite 对象。
- 邮箱只能保留最新快照，不得形成无界队列或无界窗口消息积压。
- Direct2D/DirectWrite 资源只在 UI 线程创建、使用和销毁。
- 面板隐藏时继续后台采样，但不得持续请求绘制。
- `SamplingCoordinator::stop()` 和线程 join 必须早于窗口及 renderer 销毁。
- 所有新增行为严格执行 RED → GREEN；已有行为用特征测试锁定。
- 不自动安装依赖，不创建提交，除非用户明确要求。

---

## File Structure

### Existing files retained

- `src/domain/MetricSample.h/.cpp`：指标值、单位和可用状态。
- `src/domain/Snapshot.h/.cpp`：不可变读取快照。
- `src/core/ICollector.h`：采集器接口。
- `src/core/SyntheticCollector.h/.cpp`：合成 CPU 指标。
- `src/core/SamplingCoordinator.h/.cpp`：后台采样和前后台周期切换。

### New platform-independent files

- `src/core/SnapshotMailbox.h/.cpp`：最新快照与通知代际。
- `src/presentation/MetricFormatter.h/.cpp`：指标文本格式化。
- `src/presentation/MonitorDisplayState.h/.cpp`：Snapshot 到展示状态映射。
- `src/presentation/VisibilityPolicy.h`：可见性到采样模式映射。

### New Windows files

- `src/win32/Win32Messages.h`：消息、命令、窗口类名和 smoke 协议常量。
- `src/win32/TrayIcon.h/.cpp`：托盘图标和菜单 RAII。
- `src/win32/D2DRenderer.h/.cpp`：按需 Direct2D/DirectWrite 绘制。
- `src/win32/PopupWindow.h/.cpp`：无边框弹窗、DPI、定位和焦点行为。
- `src/win32/AppController.h/.cpp`：隐藏宿主窗口、数据流和生命周期。
- `src/win32/WinMain.cpp`：DPI、COM、应用入口。

### New tests

- `tests/snapshot_mailbox_test.cpp`
- `tests/metric_formatter_test.cpp`
- `tests/monitor_display_state_test.cpp`
- `tests/visibility_policy_test.cpp`
- `tests/sampling_coordinator_lifecycle_test.cpp`
- `tests/tray_icon_test.cpp`
- `tests/win32_smoke_test.cpp`

---

### Task 1: Remove Qt residue and establish native Windows build contract

**Files:**
- Modify: `CMakeLists.txt`
- Modify: `CMakePresets.json`
- Modify: `src/CMakeLists.txt`
- Modify: `README.md`
- Test: existing CTest suite

**Interfaces:**
- Produces: `RESOURCE_MONITOR_BUILD_WIN32_APP` CMake option.
- Produces: Windows-only `ResourceMonitor` GUI executable target once Win32 sources exist.
- Preserves: `ResourceMonitor::Core` and all existing tests.

- [ ] **Step 1: Capture the failing residue check**

Run:

```bash
git grep -n -E "Qt6|QML|RESOURCE_MONITOR_BUILD_GUI"
```

Expected: matches in `CMakeLists.txt`, `CMakePresets.json`, and `README.md`.

- [ ] **Step 2: Replace the root build option**

Replace Qt probing with:

```cmake
option(
    RESOURCE_MONITOR_BUILD_WIN32_APP
    "Build the native Win32 tray application"
    ON
)
```

Do not make non-Windows core configuration fail.

- [ ] **Step 3: Remove the obsolete preset cache variable**

In `CMakePresets.json`, replace:

```json
"RESOURCE_MONITOR_BUILD_GUI": "ON"
```

with:

```json
"RESOURCE_MONITOR_BUILD_WIN32_APP": "ON"
```

- [ ] **Step 4: Update README to the native toolchain**

Document Windows SDK, Direct2D/DirectWrite, current pure C++ core, Debug/Release commands, and the explicit absence of Qt and real hardware collection.

- [ ] **Step 5: Verify the residue is gone and core remains green**

Run:

```bash
git grep -n -E "Qt6|QML|RESOURCE_MONITOR_BUILD_GUI" || true
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug --target resource_monitor_core
ctest --preset windows-debug --output-on-failure
```

Expected: grep prints nothing; all existing tests pass.

---

### Task 2: Implement the coalescing SnapshotMailbox with generation tickets

**Files:**
- Create: `src/core/SnapshotMailbox.h`
- Create: `src/core/SnapshotMailbox.cpp`
- Create: `tests/snapshot_mailbox_test.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `Snapshot`.
- Produces:

```cpp
class SnapshotMailbox final {
public:
    struct NotificationTicket final {
        std::uint64_t generation;
        friend bool operator==(const NotificationTicket&, const NotificationTicket&) = default;
    };

    [[nodiscard]] std::optional<NotificationTicket> publish(Snapshot snapshot);
    [[nodiscard]] std::optional<Snapshot> takeLatest();
    void notificationFailed(NotificationTicket ticket) noexcept;

private:
    std::mutex mutex_;
    std::optional<Snapshot> latest_;
    bool notificationPending_ = false;
    std::uint64_t pendingGeneration_ = 0;
    std::uint64_t nextGeneration_ = 0;
};
```

- [ ] **Step 1: Write the failing mailbox test**

Test these exact behaviors:

```cpp
const auto first = mailbox.publish(makeSnapshot(1));
test::require(first.has_value(), "first publish must request notification");
test::require(!mailbox.publish(makeSnapshot(2)).has_value(),
              "pending publications must be coalesced");

auto latest = mailbox.takeLatest();
test::require(latest && latest->sequence() == 2,
              "mailbox must retain only the newest snapshot");
```

Add failure recovery and stale-ticket coverage:

```cpp
const auto ticketA = mailbox.publish(makeSnapshot(10));
mailbox.takeLatest();
const auto ticketB = mailbox.publish(makeSnapshot(11));
mailbox.notificationFailed(*ticketA);
test::require(!mailbox.publish(makeSnapshot(12)).has_value(),
              "stale ticket must not clear the current notification");
mailbox.notificationFailed(*ticketB);
test::require(mailbox.publish(makeSnapshot(13)).has_value(),
              "current failed ticket must re-arm notification");
```

- [ ] **Step 2: Run RED**

```bash
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug --target snapshot_mailbox_test
```

Expected: compile or link failure because `SnapshotMailbox` is absent.

- [ ] **Step 3: Implement minimal mailbox state transitions**

Use one mutex for `latest_`, pending state, and generation. `notificationFailed()` must preserve `latest_` and only clear pending when the supplied generation equals `pendingGeneration_`.

- [ ] **Step 4: Run GREEN and regression**

```bash
cmake --build --preset windows-debug --target snapshot_mailbox_test
ctest --test-dir build/windows-debug -C Debug -R snapshot_mailbox --output-on-failure
ctest --preset windows-debug --output-on-failure
```

Expected: mailbox test and full suite pass.

---

### Task 3: Implement pure presentation formatting and display state

**Files:**
- Create: `src/presentation/MetricFormatter.h/.cpp`
- Create: `src/presentation/MonitorDisplayState.h/.cpp`
- Create: `src/presentation/VisibilityPolicy.h`
- Create: `tests/metric_formatter_test.cpp`
- Create: `tests/monitor_display_state_test.cpp`
- Create: `tests/visibility_policy_test.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**

```cpp
struct FormattedMetric final {
    std::wstring valueText;
    std::wstring statusText;
};

class MetricFormatter final {
public:
    [[nodiscard]] static FormattedMetric formatCpuUsage(const MetricSample& sample);
    [[nodiscard]] static FormattedMetric formatCpuTemperature(const MetricSample& sample);
    [[nodiscard]] static std::wstring availabilityText(Availability availability);
};

struct MonitorDisplayState final {
    std::uint64_t sequence = 0;
    FormattedMetric cpuUsage;
    FormattedMetric cpuTemperature;

    [[nodiscard]] static MonitorDisplayState fromSnapshot(const Snapshot& snapshot);
};

enum class PanelVisibility { Hidden, Visible };
[[nodiscard]] constexpr bool usesForegroundSampling(PanelVisibility visibility) noexcept;
```

- [ ] **Step 1: Write formatter RED tests**

Required assertions:

```cpp
test::require(formatCpuUsage(availableZero).valueText == L"0%",
              "real zero must render as zero percent");
test::require(formatCpuUsage(available42).valueText == L"42%",
              "ratio must render as percent");
test::require(formatCpuTemperature(unsupported).valueText == L"—",
              "unsupported temperature must render as unavailable");
test::require(formatCpuTemperature(unsupported).statusText == L"不支持",
              "unavailable reason must be preserved");
```

Cover all `Availability` values with fixed Chinese status text.

- [ ] **Step 2: Write display-state and visibility RED tests**

Reverse metric order in a Snapshot and prove lookup uses `MetricKey`, not vector position. Assert Visible → foreground and Hidden → background.

- [ ] **Step 3: Run RED**

```bash
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug --target metric_formatter_test monitor_display_state_test visibility_policy_test
```

Expected: missing presentation types.

- [ ] **Step 4: Implement minimal pure C++ presentation layer**

Never use `value_or(0.0)` for unavailable samples. Formatter must inspect `availability()` before `value()`.

- [ ] **Step 5: Run GREEN**

```bash
cmake --build --preset windows-debug --target metric_formatter_test monitor_display_state_test visibility_policy_test
ctest --preset windows-debug -R "metric_formatter|monitor_display_state|visibility_policy" --output-on-failure
ctest --preset windows-debug --output-on-failure
```

---

### Task 4: Lock coordinator shutdown behavior and implement testable TrayIcon

**Files:**
- Create: `tests/sampling_coordinator_lifecycle_test.cpp`
- Create: `src/win32/Win32Messages.h`
- Create: `src/win32/TrayIcon.h/.cpp`
- Create: `tests/tray_icon_test.cpp`
- Modify if test requires: `src/core/SamplingCoordinator.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**

```cpp
class INotifyIconGateway {
public:
    virtual ~INotifyIconGateway() = default;
    [[nodiscard]] virtual BOOL notify(DWORD operation, PNOTIFYICONDATAW data) noexcept = 0;
};

class TrayIcon final {
public:
    explicit TrayIcon(INotifyIconGateway& gateway) noexcept;
    ~TrayIcon();
    [[nodiscard]] bool add(HWND owner, UINT iconId, UINT callbackMessage,
                           HICON icon, const wchar_t* tooltip) noexcept;
    [[nodiscard]] bool restore() noexcept;
    void remove() noexcept;
    [[nodiscard]] bool added() const noexcept;
    [[nodiscard]] static HMENU createContextMenu(bool panelVisible) noexcept;
};
```

- [ ] **Step 1: Add coordinator lifecycle characterization test**

Block inside callback, call `stop()` from a helper thread, prove stop waits; release callback, join stopper, prove no callbacks occur after stop returns. Also cover repeated stop and destruction before start.

- [ ] **Step 2: Run the lifecycle test**

If existing behavior passes, record it as a characterization test rather than manufacturing a failure. If it fails, apply only the minimal synchronization fix.

- [ ] **Step 3: Write TrayIcon RED tests with a fake gateway**

Assert `NIM_ADD → NIM_SETVERSION`, restore repeats that sequence, remove is idempotent, failed `NIM_SETVERSION` rolls back with `NIM_DELETE`, and context menu IDs/text are correct.

Constants in `Win32Messages.h`:

```cpp
inline constexpr UINT kTrayIconId = 1U;
inline constexpr UINT kTrayCallbackMessage = WM_APP + 1U;
inline constexpr UINT kSnapshotReadyMessage = WM_APP + 2U;
inline constexpr UINT kCommandTogglePanel = 1001U;
inline constexpr UINT kCommandExit = 1002U;
```

- [ ] **Step 4: Run TrayIcon RED**

```bash
cmake --build --preset windows-debug --target tray_icon_test
```

Expected: missing TrayIcon definitions.

- [ ] **Step 5: Implement minimal RAII TrayIcon and run GREEN**

```bash
cmake --build --preset windows-debug --target tray_icon_test sampling_coordinator_lifecycle_test
ctest --preset windows-debug -R "tray_icon|sampling_coordinator_lifecycle" --output-on-failure
ctest --preset windows-debug --output-on-failure
```

---

### Task 5: Build the Direct2D renderer and popup window

**Files:**
- Create: `src/win32/D2DRenderer.h/.cpp`
- Create: `src/win32/PopupWindow.h/.cpp`
- Modify: `src/CMakeLists.txt`

**Interfaces:**

```cpp
class D2DRenderer final {
public:
    [[nodiscard]] HRESULT initialize() noexcept;
    [[nodiscard]] HRESULT paint(HWND window, const MonitorDisplayState& state) noexcept;
    void resize(UINT pixelWidth, UINT pixelHeight) noexcept;
    void discardDeviceResources() noexcept;
    void shutdown() noexcept;
};

class PopupWindow final {
public:
    using VisibilityChanged = std::function<void(PanelVisibility)>;
    PopupWindow(D2DRenderer& renderer, VisibilityChanged visibilityChanged);
    [[nodiscard]] bool create(HINSTANCE instance, HWND owner) noexcept;
    void setDisplayState(MonitorDisplayState state);
    void showNearWorkArea() noexcept;
    void hide() noexcept;
    void toggle() noexcept;
    [[nodiscard]] bool visible() const noexcept;
    [[nodiscard]] HWND handle() const noexcept;
    void destroy() noexcept;
};
```

- [ ] **Step 1: Add an initially link-failing ResourceMonitor skeleton target**

Use `add_executable(ResourceMonitor WIN32 ...)`, compile definitions `UNICODE`, `_UNICODE`, `NOMINMAX`, `WIN32_LEAN_AND_MEAN`, and link `ResourceMonitor::Core`, `d2d1`, `dwrite`, `shell32`, `user32`, `gdi32`, `ole32`.

- [ ] **Step 2: Run RED**

```bash
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug --target ResourceMonitor
```

Expected: unresolved or missing renderer/popup implementation.

- [ ] **Step 3: Implement device-independent renderer initialization**

Create D2D and DWrite factories and three text formats. Device-dependent render target and brushes must be lazy.

- [ ] **Step 4: Implement on-demand paint**

Only draw title, CPU usage, CPU temperature, and status. On `D2DERR_RECREATE_TARGET`, discard only render target/brushes. Do not create timers or self-invalidate.

- [ ] **Step 5: Implement popup lifecycle**

Use `WS_POPUP`, initial hidden state, `WM_PAINT`, `WM_SIZE`, `WM_DPICHANGED`, and deactivate-hide. Position at 360×220 DIP in the cursor monitor work area, inset 12 DIP and clamped inside `rcWork`.

- [ ] **Step 6: Run GREEN build**

```bash
cmake --build --preset windows-debug --target ResourceMonitor
```

Expected: target builds without warnings.

---

### Task 6: Assemble AppController, hidden host window, tray flow, and smoke protocol

**Files:**
- Create: `src/win32/AppController.h/.cpp`
- Create: `src/win32/WinMain.cpp`
- Create: `tests/win32_smoke_test.cpp`
- Modify: `src/win32/Win32Messages.h`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**

```cpp
class AppController final {
public:
    [[nodiscard]] int run(HINSTANCE instance, int showCommand,
                          const wchar_t* commandLine);
private:
    [[nodiscard]] bool initialize(HINSTANCE instance);
    int runMessageLoop();
    void publishSnapshot(Snapshot snapshot);
    void consumeLatestSnapshot();
    void requestExit() noexcept;
    void shutdown() noexcept;
};
```

- [ ] **Step 1: Write process-level smoke RED**

Launch `ResourceMonitor.exe --smoke-test --smoke-token=<unique>`, locate the hidden host by token and PID, then assert:

- tray was added;
- popup exists and starts hidden;
- first synthetic snapshot appears;
- temperature value is `—`;
- toggle shows and hides popup;
- hidden paint count remains stable;
- 50 toggles do not grow thread/window counts;
- exit command terminates with exit code 0.

Use `SendMessageTimeoutW`, a Job Object with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, and a CTest timeout of 30 seconds.

- [ ] **Step 2: Run smoke RED**

```bash
cmake --build --preset windows-debug --target ResourceMonitor resource_monitor_win32_smoke_test
ctest --test-dir build/windows-debug -C Debug -R win32_smoke --output-on-failure
```

Expected: host/smoke protocol not found or test timeout/failure.

- [ ] **Step 3: Implement hidden ordinary top-level host window**

Create with parent `nullptr`; do not use `HWND_MESSAGE`; never show it. Register `TaskbarCreated` and restore only the tray icon on receipt.

- [ ] **Step 4: Wire mailbox and asynchronous message delivery**

```cpp
if (auto ticket = mailbox_.publish(std::move(snapshot))) {
    if (!PostMessageW(hostWindow_, kSnapshotReadyMessage, 0, 0)) {
        mailbox_.notificationFailed(*ticket);
    }
}
```

UI consumption updates display state and calls `InvalidateRect` only when popup is visible.

- [ ] **Step 5: Wire visibility and tray commands**

Start sampling with `{1000ms, 5000ms}` and `start(false)`. Visible maps to foreground, hidden maps to background. Left selection toggles; right menu uses `TrackPopupMenuEx(TPM_RETURNCMD)`; exit requests orderly shutdown.

- [ ] **Step 6: Enforce shutdown order**

Implement idempotent order:

```text
shuttingDown = true
sampling.stop() and reset
tray.remove()
popup.destroy() and reset
renderer.shutdown()
DestroyWindow(host)
PostQuitMessage / return loop
```

- [ ] **Step 7: Run smoke GREEN**

```bash
cmake --build --preset windows-debug --target ResourceMonitor resource_monitor_win32_smoke_test
ctest --test-dir build/windows-debug -C Debug -R win32_smoke --output-on-failure
ctest --preset windows-debug --output-on-failure
```

---

### Task 7: Full matrix verification and documentation closeout

**Files:**
- Modify: `README.md`
- Modify: `.superpowers/sdd/progress.md`
- Test: all tests and real application

- [ ] **Step 1: Run fresh Debug matrix**

```bash
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
```

- [ ] **Step 2: Run fresh Release matrix**

```bash
cmake --preset windows-release --fresh
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

- [ ] **Step 3: Run static hygiene checks**

```bash
git grep -n -E "Qt6|QML|RESOURCE_MONITOR_BUILD_GUI" || true
git diff --check
git status --short --branch
```

Expected: no Qt matches, no whitespace errors.

- [ ] **Step 4: Drive the real application**

Verify tray icon, left-click toggle, right-click menu, `0%` rendering, `—` temperature, Explorer restart restore, and normal exit. Confirm no continuous paint while hidden.

- [ ] **Step 5: Update documentation and progress ledger**

README must state exactly what exists and what remains out of scope. Ledger records each reviewed task and verification evidence; do not claim completion for unverified behavior.

---

## Completion Gate

The slice is complete only when:

- Debug and Release full CTest pass.
- Process-level Win32 smoke test passes on an interactive Windows desktop.
- Real tray interaction has been manually driven once.
- Qt residue scan is empty.
- Hidden host is an ordinary top-level window, not `HWND_MESSAGE`.
- Mailbox stale-ticket and failed-post tests pass.
- Temperature unavailable renders `—`, never `0 °C`.
- Hidden state does not continuously repaint.
- 50 show/hide cycles do not cause sustained thread/window/resource growth.
- Shutdown joins sampling before destroying HWND or renderer.

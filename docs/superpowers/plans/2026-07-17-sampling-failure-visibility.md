# Sampling Stop and Recovery Implementation Plan

> Historical design/implementation record reflecting its point-in-time scope; see README.md for current status.

> Execute in order with observed RED -> GREEN evidence. After each implementation
> task, run an independent spec-compliance review and an adversarial quality review.
> Record only observed evidence in `.superpowers/sdd/progress.md`.

For every implementation task, reviews run in this exact order: independent
spec-compliance review -> fix and re-review to PASS -> adversarial quality review ->
fix and re-review to APPROVED -> record evidence. A task is not complete before both
review verdicts and its focused regressions are green.

## Task 1: Freeze stopped presentation and retry-menu behavior

**Files**

- Modify: `src/domain/MetricSample.h`
- Modify: `src/presentation/MetricFormatter.cpp`
- Modify: `src/presentation/MonitorDisplayState.h/.cpp`
- Modify: `src/win32/Win32Messages.h`
- Modify: `src/win32/TrayIcon.h/.cpp`
- Modify: `tests/metric_formatter_test.cpp`
- Modify: `tests/monitor_display_state_test.cpp`
- Modify: `tests/tray_icon_test.cpp`

1. Add tests requiring `Availability::SamplingStopped -> L"采样已停止"`.
2. Add display-state tests for available-to-stopped, empty-initial-to-stopped,
   repeated idempotent transition, unchanged sequence, and temperature capability
   preservation/default `NotSupported`.
3. Add menu tests proving `重新采样` with `kCommandRestartSampling` exists only in
   stopped state and that show/hide/exit behavior is unchanged. Add the stopped
   argument with a backward-compatible default so AppController remains buildable.
4. Build the three focused targets and observe RED from missing enum/API/command.
5. Implement the minimum formatter, display-state method, and menu branch.
6. Run focused CTest and the existing presentation/tray regressions to GREEN, then
   build `ResourceMonitor` to prove the menu API did not break application linkage.

Commands:

```powershell
cmake --build --preset windows-debug --target metric_formatter_test monitor_display_state_test tray_icon_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "metric_formatter|monitor_display_state|tray_icon"
cmake --build --preset windows-debug --target ResourceMonitor
```

## Task 2: Add one-shot coordinator failure notification

**Files**

- Modify: `src/core/SamplingCoordinator.h/.cpp`
- Modify: `tests/sampling_coordinator_exception_test.cpp`

Interface:

```cpp
using FailureCallback = std::function<void()>;

SamplingCoordinator(
    std::unique_ptr<ICollector> collector,
    SamplingIntervals intervals,
    SnapshotCallback callback,
    FailureCallback failureCallback = {}
);

void requestStop() noexcept;
```

1. Replace the current single throwing-collector test with deterministic cases for:
   collector exception, Snapshot-callback exception, throwing failure callback,
   absent failure callback, and clean stop.
2. Collector-fault, Snapshot-callback-fault, and throwing-failure-callback cases each
   prove `running()` becomes false and notification count is exactly one. Record the
   worker thread ID and call `running()`/`setForeground()` inside the failure callback
   to prove it runs on the worker outside the coordinator mutex. Clean stop and the
   default absent callback remain safe with zero notifications.
3. Add a barrier race: block inside a collector/callback that will throw, call the
   narrow non-joining `requestStop()` synchronously, then release the throw and call
   `stop()` to join. This deterministically orders stop-token request before the
   exception without sleeps; prove notification count remains zero. Production
   `stop()` delegates to `requestStop()` and still owns join semantics.
4. Observe RED because the four-argument constructor does not exist.
5. Implement worker exception handling outside the coordinator mutex. Suppress
   notification when the stop token is already requested; contain failure-callback
   exceptions; then mark `running_` false.
6. Run exception, lifecycle, and interval-switch tests to GREEN.

Commands:

```powershell
cmake --build --preset windows-debug --target sampling_coordinator_exception_test sampling_coordinator_lifecycle_test sampling_coordinator_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "sampling_coordinator"
```

## Task 3: Model generation and late-message policy in pure C++

**Files**

- Add: `src/core/SamplingSessionState.h/.cpp`
- Add: `tests/sampling_session_state_test.cpp`
- Modify: `src/core/SnapshotMailbox.h/.cpp`
- Modify: `tests/snapshot_mailbox_test.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

Interface:

```cpp
enum class SamplingSessionPhase { NotStarted, Running, Stopped, Restarting };

[[nodiscard]] constexpr std::uint64_t nextSamplingGeneration(
    std::uint64_t current
) noexcept;

class SamplingSessionState final {
public:
    [[nodiscard]] std::uint64_t beginInitial();
    [[nodiscard]] std::optional<std::uint64_t> beginRestart() noexcept;
    [[nodiscard]] bool markStopped(std::uint64_t generation) noexcept;
    [[nodiscard]] bool acceptSnapshot(std::uint64_t generation) noexcept;
    [[nodiscard]] std::uint64_t activeGeneration() const noexcept;
    [[nodiscard]] SamplingSessionPhase phase() const noexcept;
    [[nodiscard]] bool presentsStopped() const noexcept;
};
```

1. Test non-zero initial generation, stopped latch, same-generation late Snapshot
   rejection, old-generation Snapshot/failure rejection, retry-only-while-stopped,
   restarting presentation, first-fresh-Snapshot transition, duplicate restart
   rejection and startup-failure return to stopped. Test the pure generation helper
   directly, including `0 -> 1` and `UINT64_MAX -> 1`, without billions of transitions.
2. Extend SnapshotMailbox with a source-generation envelope. `publish`,
   `takeLatest`, and explicit discard accept a generation. A mismatched old-generation
   take must preserve the new payload and its pending notification; draining the
   stopped active generation must clear it. Keep default generation `0` overloads or
   arguments so existing callers remain source-compatible until Task 4.
3. Add deterministic mailbox tests in this order: drain generation N, publish N+1,
   deliver a delayed N notification, prove it cannot consume/drop N+1, then consume
   N+1 normally. Preserve stale notification-ticket and failed-post coverage.
4. Register the session test and observe RED from the missing state/envelope APIs.
5. Implement only the specified deterministic transitions and envelope ownership;
   no Win32 types or clocks.
6. Run the focused test and core regression suite to GREEN.

Commands:

```powershell
cmake --build --preset windows-debug --target sampling_session_state_test snapshot_mailbox_test sampling_coordinator_exception_test sampling_coordinator_lifecycle_test sampling_coordinator_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "sampling_session_state|sampling_coordinator|snapshot_mailbox"
```

## Task 4: Wire generation-aware application recovery and protocol v3

**Files**

- Modify: `src/win32/AppController.h/.cpp`
- Modify: `src/win32/Win32Messages.h`
- Modify: `src/win32/SmokeProtocol.h`
- Modify: `tests/win32_smoke_test.cpp`
- Add: `tools/ResourceMonitorSmokeControl.ps1`

AppController additions:

```cpp
[[nodiscard]] bool startSampling(bool foreground) noexcept;
[[nodiscard]] bool restartSampling() noexcept;
void signalSamplingFailure(std::uint64_t generation, bool postWakeup) noexcept;
void handleSamplingFailure(std::uint64_t generation) noexcept;
void consumePendingSamplingFailure() noexcept;
```

1. Extend smoke tests first with literal `kProtocolVersion == 3U`, shared
   `samplingGeneration`/`samplingStopped`, separate authenticated fault/restart
   commands, their wrong-cookie no-op behavior, stable stopped latch, post-fault
   interaction, generation increase, and two fresh recovery Snapshots.
2. Keep all current initialization, legal metric, hidden-paint, 50-toggle,
   thread/window, wrong-cookie query, and clean-exit assertions before fault injection.
3. After the existing 50-toggle checks (which end hidden), explicitly show and paint
   the popup. Record generation G and sequence X. Prove restart while running returns
   `0`. Send wrong-cookie fault and, within 2.8 seconds, observe the same generation
   with a sequence different from X; this proves the worker was not silently stopped.
4. Observe RED from missing protocol fields/commands and unchanged version.
5. Add non-conflicting internal and smoke message IDs. Add
   `std::atomic<std::uint64_t>` pending failure storage.
6. Factor collector/coordinator construction into `startSampling`. Snapshot and
   failure callbacks capture generation. Remove the production Snapshot callback's
   catch-all/noexcept so publication exceptions reach the coordinator; retain
   explicit `PostMessageW` mailbox recovery.
7. Post Snapshot-ready messages with their source generation and consume only the
   matching mailbox envelope. An old-generation message returns without taking or
   draining a new payload. A stopped active generation discards only its own payload.
8. The production failure callback release-stores pending generation and posts the
   internal wakeup. Smoke fault cleanly joins the worker, then calls the same signal
   helper with wakeup disabled; the test's subsequent authenticated query must cause
   host-message-top pending consumption. This deterministically proves PostMessage is
   not the sole failure truth.
9. Restart only from stopped: join/reset old coordinator, drain its generation, clear
   old pending failure with atomic exchange, begin the new generation, then construct
   and start the fresh worker. Never clear pending after worker startup, because an
   immediately failing new worker may already have stored N+1. Use current popup
   visibility and keep stopped presentation until N+1's first real Snapshot.
10. Wire tray `重新采样` and authenticated smoke commands through the same restart
   transition. Publish generation/stopped state in SharedState.
11. After valid fault, assert exact stopped text for at least 1.2 seconds and prove
   hide/show/paint. Reject wrong-cookie restart. Valid restart must increase
   generation, produce a fresh first Snapshot, then a different second sequence
   within 2.8 seconds while the popup remains visible.
12. Add the PowerShell smoke-control helper for manual Query/Fault/Restart/Exit using
   the same token cookie derivation and authenticated message IDs.
13. Run focused Debug app/smoke repeatedly until GREEN.

Commands:

```powershell
cmake --build --preset windows-debug --target resource_monitor_win32_smoke_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "sampling|tray_icon|win32_smoke"
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R resource_monitor.win32_smoke --repeat until-fail:3
```

Timing rule: allow scheduling margin above the 1-second foreground period while
keeping the second-fresh-Snapshot deadline clearly below the 5-second background
period so the test detects a wrong restart mode without becoming boundary-flaky.

## Task 5: Documentation, reviews, and completion gate

**Files**

- Modify: `README.md`
- Modify: `.agents/skills/verify/SKILL.md`
- Modify: `.claude/skills/verify/SKILL.md`
- Modify: `.superpowers/sdd/progress.md`

1. Document stopped text, retry action, no automatic retry, per-generation sequence,
   and protocol v3 without claiming logging/history/single-instance support.
2. Run the exact per-task review sequence. Fix every finding and rerun focused
   regressions before recording PASS/APPROVED.
3. Run the following automated completion commands:

```powershell
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
cmake --preset windows-release --fresh
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
ctest --test-dir build/windows-release -C Release --output-on-failure -R resource_monitor.win32_smoke --repeat until-fail:3
```

4. Probe invalid smoke arguments with a bounded wait; require exit code `2`, elapsed
   time below 2 seconds, and no blocking dialog:

```powershell
$p = Start-Process "build/windows-release/src/Release/ResourceMonitor.exe" -ArgumentList "--smoke-test", "--smoke-token=not-valid" -PassThru -WindowStyle Hidden
if (-not $p.WaitForExit(2000)) { $p.Kill(); $p.WaitForExit(); throw "invalid arguments timed out" }
if ($p.ExitCode -ne 2) { throw "expected exit code 2, got $($p.ExitCode)" }
```
5. Manually drive Release with a unique hex token: launch
   `ResourceMonitor.exe --smoke-test --smoke-token=<token>`, show the popup, run
   `tools/ResourceMonitorSmokeControl.ps1 -Token <token> -Command Fault` followed by
   `-Command Query` (the query intentionally consumes the no-wakeup pending fault),
   verify exact stopped text and right-click `重新采样`, then click it. Opening the
   hidden-icon/context-menu surface may legitimately deactivate and hide the popup;
   in that case require two new-generation snapshots within successive 5.8-second
   background budgets. When Restart is sent while the popup remains visible, retain
   the 2.8-second foreground budget. Observe warming/fresh values, then exit and
   confirm no process remains.
6. Run static hygiene with scoped scans:

```powershell
git diff --check
git status --short --branch
rg -n 'kProtocolVersion = 2|protocol version `2`' README.md src tests .agents .claude/skills/verify
rg -n "Qt6|QML|RESOURCE_MONITOR_BUILD_GUI" . -g "!docs/**" -g "!build/**" -g "!.git/**"
rg -n '#\s*include\s*[<\"]windows(?:\.h)?[>\"]' src/core src/domain src/presentation
Get-Process ResourceMonitor -ErrorAction SilentlyContinue
```

Expected: no whitespace error, no current-surface protocol-v2 residue, no forbidden
GUI residue, no Windows SDK include outside `src/win32`, and no leftover process.

Completion requires observed review PASS/APPROVED, all automated gates, the manual
desktop recovery path, accurate documentation, and an updated Claude handoff.

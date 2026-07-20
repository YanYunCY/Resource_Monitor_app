# Disk and Network Throughput Implementation Plan

> Execute with observed RED -> minimum GREEN evidence. After each implementation
> task, run independent spec-compliance review, fix to PASS, then adversarial quality
> review, fix to APPROVED, and record only observed evidence in
> `.superpowers/sdd/progress.md`.

The frozen design is
`docs/superpowers/specs/2026-07-17-disk-network-throughput-design.md`. Preserve the
existing sampling-generation, stopped-latch, and manual-restart behavior throughout.
Ordinary telemetry failures are metric states and must never stop the worker.

## Task 1: Add byte-domain keys and deterministic presentation

**Files**

- Modify: `src/domain/MetricSample.h`
- Modify: `src/presentation/MetricFormatter.h/.cpp`
- Modify: `tests/metric_sample_test.cpp`
- Modify: `tests/metric_formatter_test.cpp`

1. Add formatter/domain tests first for paired used/total capacity, one rate sample,
   the six missing `MetricKey` values, and `Unit::Bytes` /
   `Unit::BytesPerSecond`; build and observe compile RED from the missing enum/API.
2. Lock inclusive IEC thresholds, every capacity transition through EiB, same-unit
   capacity formatting, half-away-from-zero tenths, removed `.0`, integer B/s,
   available zero, `used == total == static_cast<double>(UINT64_MAX)`,
   `9999.9 GiB/s`, and first-over-limit rejection.
3. Prove negative/non-finite values, nonpositive total, used greater than total,
   mismatched keys/units/availability, and over-limit rates use the frozen precedence:
   same-state unavailable capacity preserves that state; mixed/different/malformed
   present pairs become `TemporarilyUnavailable`; unavailable rates preserve their
   state; malformed available rates become `TemporarilyUnavailable`.
4. Implement the six keys, two units, and minimum pure C++ formatting helpers without
   Win32 types. The presentation API accepts two samples for capacity and one sample
   for a rate.
5. Run focused domain/presentation regressions to GREEN.

```powershell
cmake --build --preset windows-debug --target metric_sample_test metric_formatter_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "metric_sample|metric_formatter"
```

## Task 2: Implement system-volume capacity and persistent PDH rates

**Files**

- Add: `src/win32/WindowsDiskMetricProvider.h/.cpp`
- Add: `tests/windows_disk_metric_provider_test.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

1. Define `IDiskMetricProvider::collect(Snapshot::Timestamp)` returning the four
   capacity/read/write samples as one batch. The concrete provider owns the identity,
   capacity and PDH gateways plus the complete PDH baseline; scripted provider
   implementations require no SDK types. Gateway results retain a normalized category
   and native `DWORD`/`PDH_STATUS`. Resolve one shared identity through
   `GetSystemWindowsDirectoryW -> GetVolumePathNameW`; derive a PDH instance only
   from an ASCII drive root.
2. Add RED tests for non-`C:` roots, directory/GUID roots, resolution error mapping,
   `GetDiskFreeSpaceExW` quota independence, `total == 0`, `totalFree > total`, and
   the three isolation cases: resolution failure affects both groups; capacity failure
   leaves an established PDH baseline advancing; PDH failure leaves capacity
   available and does not poison later capacity samples. A resolution failure after
   PDH becomes available must close/clear the query; recovery starts `WarmingUp`.
   A resolved drive-instance change also closes the old query and warms the new scope.
3. Add RED tests locking `PDH_COUNTER_PATH_ELEMENTS_W` path construction,
   the exact two-call `PdhMakeCounterPathW` contract (initial `PDH_MORE_DATA`, required
   character count including terminator, then successful fill),
   `PdhAddEnglishCounterW`, all-or-nothing open/add cleanup, first-collect warming,
   second-collect atomic available pair, valid zero, status/value validation,
   one-direction failure, close-on-runtime-failure, deferred recreation, recovery
   warming, and exact failure mapping.
4. Implement deterministic RAII ownership for the query/counters. Never use `_Total`,
   never string-concatenate a PDH path, and never call formatted-value APIs on the
   first successful collection.
5. Reject malformed/non-finite/negative or above-`9999.9 GiB/s` PDH values with
   `TemporarilyUnavailable / PDH_INVALID_DATA`, close the complete query, and warm on
   the next successfully recreated query.
6. Register the new target, put `pdh` on `resource_monitor_win32_support` as a PUBLIC
   dependency in this task, reconfigure, and run the provider test plus existing
   CPU/resource collector regressions.

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug --target windows_disk_metric_provider_test windows_cpu_collector_test windows_resource_collector_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "windows_(disk_metric_provider|cpu_collector|resource_collector)"
```

## Task 3: Implement physical-network filtering and rate baseline

**Files**

- Add: `src/win32/WindowsNetworkMetricProvider.h/.cpp`
- Add: `tests/windows_network_metric_provider_test.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

1. Define `INetworkMetricProvider::collect(Snapshot::Timestamp)` returning one atomic
   receive/send sample batch. The concrete provider owns its `GetIfTable2` gateway,
   steady-clock source, and entire per-LUID baseline; scripted provider implementations
   require no SDK types. Map native rows into SDK-free test rows and free every native
   table through RAII.
2. Add RED tests for structural hardware filtering, filter/loopback/tunnel exclusion,
   `OperStatus == Up`, connected-or-unknown media acceptance, disconnected exclusion,
   empty structural set `NotPresent`, and physical-but-inactive `Available 0 B/s`.
3. Lock `Available -> active-empty Available 0 B/s -> reappearing WarmingUp` and
   `Available -> NotPresent -> reappearing WarmingUp`, proving both absence states
   clear established baseline. Lock first observation warming, order-independent LUID
   identity, per-LUID checked deltas, real elapsed seconds, equal-counter zero,
   both-direction atomicity, and independent receive/send sums.
4. Lock resets: non-empty identity change, rollback, nonpositive elapsed, and checked
   delta overflow replace baseline and warm. Duplicate LUID instead returns pair-wide
   `TemporarilyUnavailable / ERROR_INVALID_DATA`, clears baseline, and makes the next
   unique table warm. API failure clears baseline; recovery warms.
5. Lock native failure mapping and code retention:
   `ERROR_ACCESS_DENIED -> PermissionDenied`, `ERROR_NOT_SUPPORTED -> NotSupported`,
   and every other error -> `TemporarilyUnavailable`; each is pair-atomic, clears
   baseline, and the next success warms. Reject either aggregate rate above
   `9999.9 GiB/s` as pair-wide invalid telemetry with `ERROR_INVALID_DATA` and a
   cleared baseline.
6. Implement the minimum provider and production `GetIfTable2` gateway. Put
   `iphlpapi` on `resource_monitor_win32_support` as a PUBLIC dependency in this task,
   reconfigure, then run the focused test repeatedly to detect state/order coupling.

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug --target windows_network_metric_provider_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R windows_network_metric_provider --repeat until-fail:20
```

## Task 4: Compose disk and network into the production collector

**Files**

- Modify: `src/win32/WindowsResourceCollector.h/.cpp`
- Modify: `src/win32/AppController.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/windows_resource_collector_test.cpp`

1. Extend the resource-collector fixture with injected
   `std::unique_ptr<IDiskMetricProvider>` and
   `std::unique_ptr<INetworkMetricProvider>` scripted providers and add
   RED tests requiring exactly nine metrics in stable key/source/unit form, all using
   the CPU snapshot timestamp and CPU-owned sequence.
2. Prove capacity, disk pair, network pair, CPU, and memory failures are mutually
   isolated; paired directions remain atomic. A fresh collector resets CPU/disk/
   network rate baselines and sequence.
3. Compose fresh concrete providers in every `AppController::startSampling`
   generation; do not add a thread or catch telemetry failures as coordinator
   failures.
4. Verify the existing PUBLIC `pdh`/`iphlpapi` dependencies propagate to every
   provider test and `ResourceMonitor` through `resource_monitor_win32_support`.
5. Run collector, session, mailbox, coordinator exception/lifecycle regressions, a
   full app link, and the existing protocol-v3 process smoke once before protocol
   changes begin.

```powershell
cmake --build --preset windows-debug --target windows_resource_collector_test sampling_session_state_test snapshot_mailbox_test sampling_coordinator_test sampling_coordinator_exception_test sampling_coordinator_lifecycle_test resource_monitor_win32_smoke_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "windows_resource_collector|sampling_session_state|snapshot_mailbox|sampling_coordinator|win32_smoke"
```

## Task 5: Extend display state and stopped presentation

**Files**

- Modify: `src/presentation/MonitorDisplayState.h/.cpp`
- Modify: `tests/monitor_display_state_test.cpp`

1. Add five display fields: capacity plus disk read/write and network receive/send.
2. Add RED Snapshot mapping tests for valid capacity/rates, each unavailable state,
   available zero, and longest strings. Missing either capacity member maps to
   `NotPresent`; a present malformed/mixed pair follows Task 1 precedence and maps to
   `TemporarilyUnavailable`.
3. Extend stopped-state tests so CPU, memory, capacity, disk pair, and network pair all
   become exact `L"—" / L"采样已停止"`; sequence and CPU-temperature capability stay
   unchanged and repeated transition is fully idempotent.
4. Implement only presentation mapping/state changes, then run focused formatter and
   display regressions.

```powershell
cmake --build --preset windows-debug --target metric_formatter_test monitor_display_state_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "metric_formatter|monitor_display_state"
```

## Task 6: Build the 360 x 296 DIP operational layout

**Files**

- Modify: `src/win32/D2DRenderer.h/.cpp`
- Modify: `src/win32/PopupWindow.h/.cpp`
- Modify: `tests/popup_window_test.cpp`
- Modify: `tests/CMakeLists.txt`

1. Add RED tests first for the missing pure layout/popup-placement APIs, production
   render-target seam, WIC capture mode, and text/pixel assertions. Build and run the
   new mode to observe compile/behavior RED before changing `D2DRenderer` or
   `PopupWindow`.
2. Require geometry tests for the three
   unframed rows, separators, full-width capacity, two half-width rate rows, and no
   overlap inside 360 x 296 DIP. Use `1023.9 / 1023.9 GiB`, `9999.9 GiB/s`, and the
   longest availability text.
3. Add native size tests at 96/120/144/192 DPI for a 360 x 296 DIP client with a
   12-DIP margin on work areas at least 384 x 320 effective DIP.
4. Add the frozen 320 x 240 effective-DIP fallback test: actual client equals the
   smaller work area, origin is contained, and renderer clips content without
   resizing or overlapping the preferred geometry. Add a negative-origin work area
   such as `{-1920,-1080,0,0}` to catch primary-monitor assumptions.
5. Implement lower-row 18-DIP value and 13-DIP status formats, restrained separators,
   deterministic dimensions, and DPI-resize behavior. Preserve hidden/no-repaint,
   activation, and resource-lifecycle behavior.
6. Extract one production layout/draw routine parameterized by an `ID2D1RenderTarget`;
   the live HWND target and test WIC target are adapters over that exact routine, with
   no test-only layout or renderer. Add a `popup_window_test --capture-dir <path>`
   mode that creates WIC/Direct2D bitmap renders at 96/120/144/192 DPI. Before writing each PNG it must use
   DirectWrite text metrics to prove every longest capacity/rate/status string fits
   its supported rectangle. Pixel assertions use the known background color and
   require at least eight foreground pixels different from that color inside every
   expected label/value/status rectangle, rather than merely checking a nonblank
   bitmap. It writes exactly `popup-96.png`, `popup-120.png`,
   `popup-144.png`, and `popup-192.png`.
7. Initialize COM in the capture test and link `popup_window_test` PRIVATE to `ole32`
   and `windowscodecs`. Build/repeat the native tests, run capture mode into the fixed artifact directory,
   require all four files to exceed 1024 bytes, then visually inspect those exact
   artifacts. Automated metrics/pixel assertions are the acceptance gate; visual
   inspection detects aesthetic regressions only.

```powershell
cmake --build --preset windows-debug --target popup_window_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R popup_window --repeat until-fail:10
$capture = "build/visual-validation/disk-network"
New-Item -ItemType Directory -Force $capture | Out-Null
Get-ChildItem $capture -File | Remove-Item -Force
$captureProcess = Start-Process "build/windows-debug/tests/Debug/popup_window_test.exe" -ArgumentList "--capture-dir", (Resolve-Path $capture) -PassThru -WindowStyle Hidden
try {
    if (-not $captureProcess.WaitForExit(15000)) { throw "popup capture timed out" }
    if ($captureProcess.ExitCode -ne 0) { throw "popup capture validation failed" }
} finally {
    if (-not $captureProcess.HasExited) { $captureProcess.Kill(); $captureProcess.WaitForExit() }
}
$expected = @(96,120,144,192) | ForEach-Object { "popup-$_.png" }
$actual = @(Get-ChildItem $capture -File | Sort-Object Name | ForEach-Object Name)
if (Compare-Object ($expected | Sort-Object) $actual) { throw "unexpected popup capture file set" }
$expected | ForEach-Object { if ((Get-Item "$capture/$_").Length -le 1024) { throw "$_ is empty or truncated" } }
```

## Task 7: Upgrade authenticated smoke protocol to v4

**Files**

- Modify: `src/win32/SmokeProtocol.h`
- Modify: `src/win32/AppController.cpp`
- Modify: `tests/win32_smoke_test.cpp`
- Modify: `tools/ResourceMonitorSmokeControl.ps1`

1. Add compile/behavior tests first for literal version `4`, x64 size `1088`, unchanged
   v3 prefix, every frozen new field offset from 448 through 1024, the five legal
   presentations, stopped/restart behavior, and the helper ABI/Query surface. Build
   and run to observe RED before changing production protocol or publication.
2. Append the five value/status pairs in the exact frozen order and publish them under
   the existing seqlock. Then update the PowerShell sequential Unicode mirror and assert
   `Marshal.SizeOf` plus every prefix/new `Marshal.OffsetOf` before reading. Add an
   offline `-Command ValidateAbi` that executes these assertions without finding a
   running app. Query output includes the five new formatted fields plus computed
   `AllDynamicMetricsStopped` and `AllTelemetryLegal` booleans used by Task 8. Expose
   the existing authenticated popup message as `-Command Toggle` so recovery timing
   can explicitly select foreground sampling. Add `-TimeoutMilliseconds` (range
   1..3000) and pass it to `SendMessageTimeoutW`; Task 8 supplies at most the remaining
   absolute-deadline budget.
3. Make the RED legal-presentation checks GREEN with exact capacity/rate grammars and explicit
   unavailable states; do not require nonzero host traffic.
4. Make the RED fault/restart assertions GREEN: all five new fields enter exact stopped
   presentation; restart increases generation; the first fresh frame permits
   capacity immediately. Disk rates must be warming or an explicit host failure;
   network rates may additionally be the truthful pair `0 B/s` when physical hardware
   exists but no interface is active. A later frame remains fresh and legal. Keep all
   existing authentication, lifecycle, toggle, stopped-latch, cleanup, and wrong-cookie
   checks.
5. Build, execute the offline helper ABI assertions, and run focused process smoke
   three times before review.

```powershell
cmake --build --preset windows-debug --target resource_monitor_win32_smoke_test
powershell -NoProfile -ExecutionPolicy Bypass -File tools/ResourceMonitorSmokeControl.ps1 -Token 1 -Command ValidateAbi
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R resource_monitor.win32_smoke --repeat until-fail:3
```

## Task 8: Documentation and completion gate

**Files**

- Modify: `README.md`
- Modify: `.agents/skills/verify/SKILL.md`
- Modify: `.claude/skills/verify/SKILL.md`
- Modify: `.superpowers/sdd/progress.md`
- Reuse: `tools/ResourceMonitorSmokeControl.ps1`

1. Document system-volume scope, used/total truth source, physical-network scope,
   first-frame warming, real zero, explicit unavailable states, stopped/restart
   behavior, protocol v4, and the CPU-temperature/non-goal boundary.
2. Keep Codex and Claude verification recipes byte-identical. Update the Claude
   handoff after every reviewed task with only observed evidence.
3. Run fresh Debug and Release configure/build/CTest, then Release process smoke 3x.

```powershell
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
cmake --preset windows-release --fresh
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
ctest --test-dir build/windows-release -C Release --output-on-failure -R resource_monitor.win32_smoke --repeat until-fail:3
```

4. Run the exact static and invalid-argument commands below. Every `rg` command must
   return no match; parser errors, recipe mismatch, nonzero unexpected process state,
   or an invalid-argument duration at/above two seconds fails completion.

```powershell
$tokens = $null
$errors = $null
[System.Management.Automation.Language.Parser]::ParseFile(
    (Resolve-Path "tools/ResourceMonitorSmokeControl.ps1"),
    [ref]$tokens,
    [ref]$errors
) | Out-Null
if ($errors.Count -ne 0) { throw ($errors | Out-String) }
git diff --check
if ($LASTEXITCODE -ne 0) { throw "git diff --check failed" }
rg -ni 'kProtocolVersion\s*=\s*3|protocol(?:[\s-]+version)?[\s-]+`?v?3`?' README.md src tests tools .agents .claude/skills/verify
if ($LASTEXITCODE -ne 1) { throw "protocol-v3 residue scan matched or failed" }
rg -n 'Qt6|QML|RESOURCE_MONITOR_BUILD_GUI' . -g '!docs/**' -g '!build/**' -g '!.git/**'
if ($LASTEXITCODE -ne 1) { throw "GUI residue scan matched or failed" }
rg -n '#\s*include\s*[<"]windows(?:\.h)?[>"]' src/core src/domain src/presentation
if ($LASTEXITCODE -ne 1) { throw "platform-boundary scan matched or failed" }
$a = (Get-FileHash .agents/skills/verify/SKILL.md -Algorithm SHA256).Hash
$c = (Get-FileHash .claude/skills/verify/SKILL.md -Algorithm SHA256).Hash
if ($a -ne $c) { throw "Codex and Claude verify recipes differ" }
$sw = [Diagnostics.Stopwatch]::StartNew()
$p = Start-Process "build/windows-release/src/Release/ResourceMonitor.exe" -ArgumentList "--smoke-test", "--smoke-token=not-valid" -PassThru -WindowStyle Hidden
if (-not $p.WaitForExit(2000)) { $p.Kill(); $p.WaitForExit(); throw "invalid arguments timed out" }
$sw.Stop()
if ($p.ExitCode -ne 2 -or $sw.ElapsedMilliseconds -ge 2000) { throw "invalid argument contract failed" }
if (Get-Process ResourceMonitor -ErrorAction SilentlyContinue) { throw "leftover ResourceMonitor process" }
```

5. Drive a real Release helper flow with the bounded script below. Every helper call
   receives no more than the absolute deadline's remaining milliseconds, capped at
   200 ms for polling. Initial Query has an 8-second startup deadline and must report
   this process ID, a nonzero generation, running state, and legal telemetry. After
   Fault, Query must report the same nonzero
   generation, `SamplingStopped == true`, and exact stopped text for all seven dynamic
   values. Restart must produce a different generation with `SamplingStopped == false`
   and a first legal Snapshot within
   2.8 seconds while visible; a second sequence must arrive within another 2.8 seconds.
   Legal fields use the frozen capacity/rate grammars or explicit availability text;
   network `0 B/s` is valid. Exit must complete within five seconds and the `finally`
   block kills any residue.

```powershell
$token = '{0:X16}' -f ((Get-Random -Maximum [int64]::MaxValue))
$exe = Resolve-Path 'build/windows-release/src/Release/ResourceMonitor.exe'
$helper = Resolve-Path 'tools/ResourceMonitorSmokeControl.ps1'
$p = Start-Process $exe -ArgumentList '--smoke-test', "--smoke-token=$token" -PassThru -WindowStyle Hidden
function Invoke-Control([string]$command, [DateTime]$deadline, [int]$cap = 200) {
    $remaining = [int][Math]::Floor(($deadline - [DateTime]::UtcNow).TotalMilliseconds)
    if ($remaining -le 0) { throw "$command deadline expired" }
    $result = & $helper -Token $token -Command $command -TimeoutMilliseconds ([Math]::Min($cap, $remaining))
    if ([DateTime]::UtcNow -gt $deadline) { throw "$command completed after its deadline" }
    return $result
}
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(8)
    do { try { $before = Invoke-Control Query $deadline } catch { $before = $null }; $ready = $before -and $before.ProcessId -eq $p.Id -and $before.SamplingGeneration -ne 0 -and -not $before.SamplingStopped -and $before.AllTelemetryLegal; if (-not $ready) { Start-Sleep -Milliseconds 25 } } while (-not $ready -and [DateTime]::UtcNow -lt $deadline)
    if (-not $before -or $before.ProcessId -ne $p.Id -or $before.SamplingGeneration -eq 0 -or $before.SamplingStopped -or -not $before.AllTelemetryLegal) { throw 'initial Query timed out or was invalid' }
    $deadline = [DateTime]::UtcNow.AddSeconds(3)
    Invoke-Control Toggle $deadline 1000 | Out-Null
    do { $before = Invoke-Control Query $deadline; if (-not $before.PopupVisible) { Start-Sleep -Milliseconds 25 } } while (-not $before.PopupVisible -and [DateTime]::UtcNow -lt $deadline)
    if (-not $before.PopupVisible) { throw 'popup did not enter foreground mode' }
    $deadline = [DateTime]::UtcNow.AddSeconds(3)
    Invoke-Control Fault $deadline 1000 | Out-Null
    $stopped = Invoke-Control Query $deadline
    if (-not $stopped.SamplingStopped -or $stopped.SamplingGeneration -ne $before.SamplingGeneration -or -not $stopped.AllDynamicMetricsStopped) { throw 'stopped contract failed' }
    $deadline = [DateTime]::UtcNow.AddMilliseconds(2800)
    Invoke-Control Restart $deadline 1000 | Out-Null
    do { $first = Invoke-Control Query $deadline; $ready = $first.ProcessId -eq $p.Id -and $first.SamplingGeneration -ne $before.SamplingGeneration -and -not $first.SamplingStopped -and $first.PopupVisible -and $first.AllTelemetryLegal; if (-not $ready) { Start-Sleep -Milliseconds 25 } } while (-not $ready -and [DateTime]::UtcNow -lt $deadline)
    if ($first.ProcessId -ne $p.Id -or $first.SamplingGeneration -eq $before.SamplingGeneration -or $first.SamplingStopped -or -not $first.PopupVisible -or -not $first.AllTelemetryLegal) { throw 'first recovery Snapshot timed out' }
    $newGeneration = $first.SamplingGeneration
    $deadline = [DateTime]::UtcNow.AddMilliseconds(2800)
    do { $second = Invoke-Control Query $deadline; $ready = $second.SamplingGeneration -eq $newGeneration -and -not $second.SamplingStopped -and $second.PopupVisible -and $second.SnapshotSequence -ne $first.SnapshotSequence -and $second.AllTelemetryLegal; if (-not $ready) { Start-Sleep -Milliseconds 25 } } while (-not $ready -and [DateTime]::UtcNow -lt $deadline)
    if ($second.SamplingGeneration -ne $newGeneration -or $second.SamplingStopped -or -not $second.PopupVisible -or $second.SnapshotSequence -eq $first.SnapshotSequence -or -not $second.AllTelemetryLegal) { throw 'second recovery Snapshot timed out' }
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    Invoke-Control Exit $deadline 1000 | Out-Null
    $remaining = [int][Math]::Floor(($deadline - [DateTime]::UtcNow).TotalMilliseconds)
    if ($remaining -le 0 -or -not $p.WaitForExit($remaining) -or $p.ExitCode -ne 0) { throw 'helper scenario exit failed' }
} finally {
    if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit() }
}
```

6. Run the final Release capture command below and inspect its four exact PNGs.

```powershell
cmake --build --preset windows-release --target popup_window_test
$capture = "build/visual-validation/disk-network-release"
New-Item -ItemType Directory -Force $capture | Out-Null
Get-ChildItem $capture -File | Remove-Item -Force
$captureProcess = Start-Process "build/windows-release/tests/Release/popup_window_test.exe" -ArgumentList "--capture-dir", (Resolve-Path $capture) -PassThru -WindowStyle Hidden
try {
    if (-not $captureProcess.WaitForExit(15000)) { throw "Release popup capture timed out" }
    if ($captureProcess.ExitCode -ne 0) { throw "Release popup capture validation failed" }
} finally {
    if (-not $captureProcess.HasExited) { $captureProcess.Kill(); $captureProcess.WaitForExit() }
}
$expected = @(96,120,144,192) | ForEach-Object { "popup-$_.png" }
$actual = @(Get-ChildItem $capture -File | Sort-Object Name | ForEach-Object Name)
if (Compare-Object ($expected | Sort-Object) $actual) { throw "unexpected Release popup capture file set" }
$expected | ForEach-Object { if ((Get-Item "$capture/$_").Length -le 1024) { throw "$_ is empty or truncated" } }
```

Completion requires all task reviews
   PASS/APPROVED, all automated gates, native visual evidence, accurate docs, and an
   updated Claude handoff. Do not commit or push unless explicitly requested.

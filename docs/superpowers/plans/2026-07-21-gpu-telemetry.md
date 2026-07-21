# GPU Telemetry Implementation Plan

> Execute with observed RED -> minimum GREEN evidence. After each implementation
> task, run independent spec-compliance review, fix to PASS, then adversarial quality
> review, fix to APPROVED, and record only observed evidence in
> `.superpowers/sdd/progress.md`.

The frozen design is
`docs/superpowers/specs/2026-07-21-gpu-telemetry-design.md`. Preserve the existing
sampling-generation, stopped-latch, manual-restart, v4-prefix, and metric-level
failure behavior throughout. Ordinary GPU telemetry failures must never stop the
worker.

## Task 1: Add GPU keys and deterministic presentation

**Files**

- Modify: `src/domain/MetricSample.h`
- Modify: `src/presentation/MetricFormatter.h/.cpp`
- Modify: `tests/metric_sample_test.cpp`
- Modify: `tests/metric_formatter_test.cpp`

1. Add tests first for the missing `GpuUsage`,
   `GpuDedicatedMemoryUsedBytes`, and `GpuDedicatedMemoryTotalBytes` keys; build and
   observe compile RED.
2. Add RED formatter tests requiring `GpuUsage` plus `Unit::Ratio`, inclusive
   `[0, 1]`, real `0%`, `100%`, existing whole-percent rounding, and preservation of
   every explicit unavailable state. Lock wrong key/unit, missing available value,
   negative zero, negative, NaN, infinity, and over-one values to
   `TemporarilyUnavailable`.
3. Add RED paired-VRAM tests reusing all disk capacity IEC boundaries and grammar but
    requiring the two GPU keys. Lock real zero used bytes, positive total, shared
    scale, same-state unavailable preservation, mixed/malformed temporary precedence,
    duplicate handling at display level, used greater than total, and the maximum
    byte-domain boundary. For all-three-GPU-key `Availability::NotPresent`, lock the
    GPU-specific display pair `—` / `未检测到独立显卡`, not generic `未检测到`.
4. Implement the three keys and minimum pure C++ GPU formatting entry points. Share
   generic ratio/capacity mechanics only where key validation and existing CPU/disk
   behavior remain explicit and unchanged.
5. Run focused domain/presentation regressions to GREEN.

```powershell
cmake --build --preset windows-debug --target metric_sample_test metric_formatter_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "metric_sample|metric_formatter"
```

## Task 2: Lock GPU instance parsing and aggregation

**Files**

- Add: `src/win32/WindowsGpuMetricProvider.h/.cpp`
- Add: `tests/windows_gpu_metric_provider_test.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

1. Define SDK-free value types for LUID, PCI identity, adapter inventory rows, copied
   PDH array rows, normalized native results, and `GpuMetricBatch`. Define pure seams
   `IGpuAdapterGateway`, `IGpuPdhApi`, and
   `IGpuMetricProvider::collect(Snapshot::Timestamp)`; no SDK type may cross those
   test-facing interfaces.
2. Add compile RED for the missing provider and parsing API. Then add table tests for
   exact high/low hexadecimal LUID parsing, decimal `phys_N`, non-empty and empty
   `engtype`, terminal `#n`, malformed/truncated/overflow tokens, and names containing
   `eng_N` distinct from `phys_N`.
3. Add RED busiest-engine tests. Group selected-LUID items by
   `(luid, phys, engtype)`, sum across process instances, clamp only a sum whose every
   input is legal `[0, 100]`, take the maximum group, and divide by 100. Lock empty
   engine type as a separate group, duplicate-name suffix participation, real zero,
   and proof that engines or LUIDs are never summed together.
4. Reject any matching selected-LUID item with invalid PDH counter status, NaN,
   infinity, negative zero, negative, or over-100 input. Lock checked accumulation
   and no invalid-before-clamp acceptance. Unrelated LUIDs and structurally
   unparsable unrelated rows do not poison the selected adapter.
5. Add RED dedicated-usage tests that match only the selected LUID, accept real zero,
   sum legal finite nonnegative instances with checks, and reject no match, invalid
   status, malformed matching identity, negative/non-finite data, overflow, and used
   greater than selected DXGI total. Prove used failure does not change a valid total.
6. Implement only the pure parser/aggregation core and minimum provider declarations,
   register the test target, and run it repeatedly before adding native calls.

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug --target windows_gpu_metric_provider_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R windows_gpu_metric_provider --repeat until-fail:20
```

## Task 3: Implement adapter selection and persistent PDH arrays

**Files**

- Modify: `src/win32/WindowsGpuMetricProvider.h/.cpp`
- Modify: `tests/windows_gpu_metric_provider_test.cpp`
- Modify: `src/CMakeLists.txt`

1. Add RED scripted-inventory tests for hardware/non-hardware, Basic Render/software,
   integrated exclusion, a dGPU-only primary, multiple physical dGPUs preferring
   largest DXGI dedicated memory, and deterministic PCI/LUID ties. A structural
   inventory with no dGPU must return all three samples as `NotPresent` without
   opening a PDH query.
2. Lock duplicate PCI identity behavior with the observed RTX shape: three rows share
   `(VendorId, DeviceId, SubSysId, Revision)`, have different LUIDs, and only one LUID
   occurs in GPU Engine instances. Require that LUID regardless of enumeration order
   and prove neither utilization nor memory is summed across the other records. Add
   multi-match deterministic tie tests.
3. Add RED lifecycle tests for all-or-nothing query setup with exact English wildcard
    counters `\GPU Engine(*)\Utilization Percentage` and
    `\GPU Adapter Memory(*)\Dedicated Usage`; the C++ literals are
    `L"\\GPU Engine(*)\\Utilization Percentage"` and
    `L"\\GPU Adapter Memory(*)\\Dedicated Usage"`. Lock `PdhAddEnglishCounterW`,
    open/add counts, partial-add cleanup, and one complete query owning both counters.
4. Lock the two-call `PdhGetFormattedCounterArrayW` contract for each array: first
   call returns normal `PDH_MORE_DATA (0x800007D2)` with required item/buffer counts,
   second fills copied rows. Test resized negotiation, empty results, bad counts,
   second-call failure, and deterministic temporary diagnostics.
5. Add RED state tests: first successful collect selects by names and returns usage/
   used `WarmingUp` with total available; second same-primary collect returns all
   available; real zero remains available. Do not request or publish formatted values
   as available on the first collect.
6. Lock runtime isolation and cleanup. Engine-array failure, memory-array failure,
   invalid item, missing matching instance, and collect failure return the affected
   PDH state, allow a valid peer result for that Snapshot, preserve an independently
   valid DXGI total, close the whole query, and make the next successful query warm.
   Inventory/total failure must not fabricate a primary or poison other resource
   providers.
7. Lock hot-plug and identity transitions. A changed selected LUID or PCI identity
    closes the old query and warms the new primary; disappearance publishes no stale
    data; no engine-matched dGPU is temporary rather than iGPU fallback; return to a
    valid primary warms again.
8. Add a scripted provider current-array churn test after the baseline: an engine
    row for `pid_A` disappears and one for `pid_B` appears, while the same valid
    `(luid, phys, engtype)` group remains. Aggregate the new current array normally;
    do not treat process-instance churn as an adapter identity failure or reset the
    baseline.
9. Implement production DXGI enumeration, LUID-matched DXCore `IsHardware` /
   `IsIntegrated` classification, DXGI `DedicatedVideoMemory`, and PDH RAII. Never use
   `QueryVideoMemoryInfo().CurrentUsage`, Budget, `_Total`, D3DKMT, vendor APIs, admin,
   or adapter-description/vendor heuristics.
10. Put `dxgi`, `dxcore`, and the existing `pdh` dependency on
   `resource_monitor_win32_support` as PUBLIC dependencies. Run provider tests plus
   current disk/network provider regressions.

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug --target windows_gpu_metric_provider_test windows_disk_metric_provider_test windows_network_metric_provider_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "windows_(gpu|disk|network)_metric_provider"
```

## Task 4: Compose GPU into the production collector

**Files**

- Modify: `src/win32/WindowsResourceCollector.h/.cpp`
- Modify: `src/win32/AppController.cpp`
- Modify: `src/CMakeLists.txt`
- Modify: `tests/windows_resource_collector_test.cpp`

1. Extend the collector fixture with an injected `std::unique_ptr<IGpuMetricProvider>`
   and add RED tests requiring exactly 12 metrics in stable key/source/unit order:
   existing nine followed by GPU usage, dedicated used, and dedicated total.
2. Prove all 12 samples use the CPU Snapshot timestamp and CPU-owned sequence. Lock
   GPU batch insertion without changing the established CPU/memory/disk/network
   ordering.
3. Prove GPU inventory, usage, and memory failures do not suppress CPU, memory, disk,
   or network; valid GPU total survives used failure. Ordinary provider failure
   results remain data and never become coordinator exceptions.
4. Compose a fresh `WindowsGpuMetricProvider` in every
    `AppController::startSampling` generation. A fresh collector resets CPU, disk,
    network, and GPU baselines and sequence. In an AppController factory test, count
    collector and GPU-provider constructions across Fault/Restart and require one new
    instance of each for the restarted generation; pair that evidence with the Task 7
    first-Snapshot reset/warming assertions. Do not add a thread or UI-side native
    collection.
5. Reconfigure and run collector, provider, session, mailbox, coordinator lifecycle/
   exception, and full application-link regressions.

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug --target windows_resource_collector_test windows_gpu_metric_provider_test sampling_session_state_test snapshot_mailbox_test sampling_coordinator_test sampling_coordinator_exception_test sampling_coordinator_lifecycle_test ResourceMonitor
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "windows_(resource_collector|gpu_metric_provider)|sampling_session_state|snapshot_mailbox|sampling_coordinator"
```

## Task 5: Extend display state and stopped presentation

**Files**

- Modify: `src/presentation/MonitorDisplayState.h/.cpp`
- Modify: `tests/monitor_display_state_test.cpp`

1. Add `gpuUsage`, `gpuDedicatedMemory`, and `gpuTemperature` display fields. Add RED
   Snapshot tests for valid usage/VRAM, every unavailable state, real zeros, longest
   strings, malformed values, missing members, and duplicate GPU keys.
2. Require `gpuTemperature` to be the standard `NotSupported` capability for every
   Snapshot without adding a fourth GPU metric key. Test that Snapshot contents
   cannot turn it into a fabricated numeric temperature.
3. Lock pair precedence: missing used or total is `NotPresent`; either duplicate is
   `TemporarilyUnavailable`; matching non-available states are preserved; mixed or
   malformed present pairs are temporary. GPU failures must not suppress existing
   display fields.
4. Extend stopped-state RED tests to exactly nine dynamic fields: existing seven plus
    GPU usage and GPU dedicated memory. CPU temperature preserves its current
    capability status (normally `NotSupported` in production); GPU temperature is
    fixed `NotSupported`; sequence is unchanged, and repeated transition is fully
    idempotent.
5. Implement only display mapping/state changes and run focused regressions.

```powershell
cmake --build --preset windows-debug --target metric_formatter_test monitor_display_state_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R "metric_formatter|monitor_display_state"
```

## Task 6: Add the 360 x 366 DIP GPU band

**Files**

- Modify: `src/win32/D2DRenderer.h/.cpp`
- Modify: `src/win32/PopupWindow.cpp`
- Modify: `tests/popup_window_test.cpp`

1. Add RED pure-layout tests for three GPU slots between the top summary and disk,
   revised metric/separator counts, 360 x 366 DIP client bounds, and the unchanged
   12-DIP placement margin. Existing disk/network rectangles shift down exactly
   70 DIP without internal distortion.
2. Use equal side cells for GPU usage/temperature and a wider center VRAM cell. Lock
    all labels/value/status rectangles inside the client with no overlap. Measure
    `100%`, `1023.9 / 1023.9 GiB`, every longest availability string, and the GPU
    labels through the production DirectWrite formats before rendering. Lock the
    exact labels `独显使用率`, `独显显存`, and `独显温度` in production-label and UI
    tests; the no-dGPU value/status pairs are exactly `—` /
    `未检测到独立显卡`.
3. Add size/containment RED tests at 96/120/144/192 DPI on work areas at least
   384 x 390 effective DIP. Update the below-boundary test to a fixed smaller work
   area, including negative-origin coordinates, and require contained clipping with
   preferred geometry rather than reflow or viewport-dependent font scaling.
4. Implement one added unframed GPU band, restrained separators, and fixed text
   formats. Preserve hidden/no-repaint, activation, DPI-change, clipping, device-loss,
   and resource-lifecycle behavior. Do not add a Budget row or adapter controls.
5. Update production WIC capture assertions so every one of the 11 visible metric
   cells has foreground pixels in its label and value/status region. Generate exactly
   four nonblank PNGs and visually inspect the real production render at all DPIs.

```powershell
cmake --build --preset windows-debug --target popup_window_test
ctest --test-dir build/windows-debug -C Debug --output-on-failure -R popup_window --repeat until-fail:10
$capture = "build/visual-validation/gpu"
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

## Task 7: Upgrade authenticated smoke protocol to v5

**Files**

- Modify: `src/win32/SmokeProtocol.h/.cpp`
- Modify: `src/win32/AppController.cpp`
- Modify: `tests/win32_smoke_test.cpp`
- Modify: `tools/ResourceMonitorSmokeControl.ps1`

1. Add compile/behavior RED for literal version `5`, x64 size `1344`, and a byte- and
   offset-identical 1088-byte v4 prefix. Lock offsets `1088`, `1152`, `1216`, and
   `1280` for `gpuUsageValue/status` then
   `gpuDedicatedMemoryValue/status`.
2. Append exactly those two value/status pairs after `networkSendRateStatus`; never
   insert a GPU field into the frozen prefix. Publish them under the existing seqlock
   and keep CPU-temperature fields unchanged. GPU temperature is intentionally not a
   v5 appended field.
3. Update the PowerShell sequential Unicode mirror and offline `ValidateAbi` command
   to assert literal version, size, every v4 offset, and all four v5 offsets before
   reading. Extend Query output with both GPU displays.
4. Add RED legal-presentation checks: GPU usage is a valid percentage or explicit
    availability; VRAM is the existing capacity grammar or explicit availability;
    real zero passes; no-dGPU `NotPresent` is exactly `—` /
    `未检测到独立显卡` for both GPU fields; NaN/negative/over-100 text cannot pass.
    `AllTelemetryLegal` includes both fields without requiring nonzero values.
5. Extend sampling-fault assertions so `AllDynamicMetricsStopped` covers exactly nine
    fields. For each wrong-cookie Query, Fault, and Restart attempt, snapshot both
    GPU value/status pairs before the attempt and require all four buffers to be
    byte-identical afterwards. Restart increases generation and keeps stopped
    presentation until a fresh Snapshot. Prove through the production AppController
    path that its first new-generation Snapshot has sequence `0`, a timestamp owned by
    that new Snapshot rather than an old/stopped one, and, on dGPU hosts, GPU usage
    and GPU dedicated-memory used both `WarmingUp` (not carried-over `Available`);
    total may be available. On no-dGPU hosts, both GPU pairs are exactly `—` /
    `未检测到独立显卡`. Retain this timestamp in a test-only AppController observation
    seam, not the frozen v5 shared ABI. A later Snapshot must advance from sequence
    `0` and remain legal. Preserve authentication, toggle, timeouts, lifecycle,
    invalid-argument, and cleanup checks.
6. Build, execute offline ABI validation, and run focused process smoke three times.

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

1. Document single-primary-dGPU scope, LUID/PCI deduplication, busiest-engine
    semantics, PDH/DXGI VRAM truth sources, first-frame warming, real zero,
    no-dGPU `NotPresent` with exact display `未检测到独立显卡`, the fixed popup labels
    `独显使用率`, `独显显存`, `独显温度`, explicit temperature `NotSupported`,
    stopped/restart behavior, protocol v5, and every out-of-scope vendor/D3DKMT
    boundary.
2. Include the 2026-07-21 probe facts as evidence, never as hard-coded counts,
   adapter names, PCI IDs, or LUIDs. Explicitly retain the D3DKMT 100-nanosecond-tick
   warning against microsecond-comment arithmetic.
3. Keep Codex and Claude verification recipes byte-identical. Update progress after
   every reviewed task with only commands actually run and results actually observed.
4. Run fresh Debug and Release configure/build/CTest, then Release process smoke 3x.

```powershell
cmake --preset windows-debug --fresh
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure
cmake --preset windows-release --fresh
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
ctest --test-dir build/windows-release -C Release --output-on-failure -R resource_monitor.win32_smoke --repeat until-fail:3
```

5. Run ABI, parser, diff, forbidden-backend, platform-boundary, recipe-identity,
    invalid-argument, and process-cleanup gates. These gates use `git grep` because
    plain PowerShell environments need not provide `rg`. Every forbidden scan must
    return no match; unexpected command failure, parser error, ABI drift, recipe mismatch,
   two-second invalid-argument timeout, or leftover process fails completion.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/ResourceMonitorSmokeControl.ps1 -Token 1 -Command ValidateAbi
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
git grep -n -i -E 'kProtocolVersion[[:space:]]*=[[:space:]]*4|protocol([[:space:]-]+version)?[[:space:]-]+`?v?4`?' -- README.md src tests tools
if ($LASTEXITCODE -ne 1) { throw "protocol-v4 residue scan matched or failed" }
git grep -n -i -E 'NvAPI|NVML|D3DKMT|QueryVideoMemoryInfo|CurrentUsage' -- src tests tools
if ($LASTEXITCODE -ne 1) { throw "forbidden GPU backend/source scan matched or failed" }
git grep -n -i -w 'ADL' -- src tests tools
if ($LASTEXITCODE -ne 1) { throw "forbidden ADL backend scan matched or failed" }
git grep -n -E '#[[:space:]]*include[[:space:]]*[<"]windows(\.h)?[>"]' -- src/core src/domain src/presentation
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

6. Run one final focused hardware-agnostic smoke observation. Record whether the host
   followed the legal dGPU or no-dGPU branch, but do not turn that host observation
   into a portable test expectation. Require protocol 5, size 1344, fresh generation,
   legal GPU values/statuses, fault latch, nine stopped dynamic fields, restart, and
   clean exit.

```powershell
ctest --test-dir build/windows-release -C Release --output-on-failure -R resource_monitor.win32_smoke
if (Get-Process ResourceMonitor -ErrorAction SilentlyContinue) { throw "leftover ResourceMonitor process" }
git status --short
```

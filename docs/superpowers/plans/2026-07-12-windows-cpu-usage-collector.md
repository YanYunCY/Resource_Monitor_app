# Windows CPU Usage Collector Implementation Plan

> Historical design/implementation record reflecting its point-in-time scope; see README.md for current status.

> Execute in order. New behavior follows RED -> GREEN. Record only observed verification evidence in `.superpowers/sdd/progress.md`.

## Task 1: Freeze the collector contract

1. Add `tests/windows_cpu_collector_test.cpp` with a scripted `ISystemTimesGateway` fake.
2. Register a Windows-only test target in `tests/CMakeLists.txt` linked to `ResourceMonitor::Win32Support`.
3. Cover warming up, calculation, available 0/100%, API failure recovery, each counter regression, zero total delta, idle greater than total, addition overflow, continuous sequence/timestamps, and temperature NotSupported.
4. Build the focused target and record the expected RED before implementation exists.

## Task 2: Implement the minimum collector

1. Add `src/win32/WindowsCpuCollector.h/.cpp`.
2. Keep `SystemTimes` and the gateway seam free of Windows SDK types; include `<windows.h>` only in the implementation.
3. Implement safe `FILETIME` conversion, baseline state machine, validated delta calculation, Snapshot construction, and stable sources.
4. Add the implementation to `resource_monitor_win32_support`.
5. Build and run only `windows_cpu_collector_test` until GREEN.
6. Run focused domain/presentation regression tests.

## Task 3: Wire the production composition

1. Replace `SyntheticCollector` with `WindowsCpuCollector(GetSystemTimesGateway)` in `AppController.cpp`.
2. Preserve the 1-second foreground and 5-second background intervals and existing callback/shutdown order.
3. Keep SyntheticCollector and its tests as a platform-independent deterministic fixture.

## Task 4: Update process smoke behavior

1. Replace the first-snapshot percentage-only assertion with a predicate accepting only Available, WarmingUp, or TemporarilyUnavailable presentation.
2. Preserve the temperature `— / 不支持` assertion.
3. Add an authenticated-protocol negative check proving a wrong cookie returns 0.
4. Run the focused Win32 smoke test.

## Task 5: Document product behavior

1. Update README current-stage text for real CPU usage, warming-up/recovery semantics, remaining unsupported temperature, SyntheticCollector's test role, and the processor-group limitation.
2. Do not claim support for other hardware metrics, history, settings, or startup integration.

## Task 6: Full verification and closeout

1. Run full Debug build and CTest.
2. Run full Release build and CTest.
3. Launch and inspect the real application: warming-up/percentage transition, temperature unsupported, tray toggle, and exit.
4. Drive Release smoke query/toggle/wrong-cookie/exit; verify exit code 0.
5. Verify invalid smoke token exits quickly with code 2 and no blocking dialog.
6. Run `git diff --check`, status, forbidden Qt/QML residue scan, and confirm no Windows SDK include entered core/domain/presentation.
7. Update `.superpowers/sdd/progress.md` with actual counts and any remaining manual-only checks.

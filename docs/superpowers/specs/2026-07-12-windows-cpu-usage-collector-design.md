# Windows CPU Usage Collector Design

> Historical design/implementation record reflecting its point-in-time scope; see README.md for current status.

**Date:** 2026-07-12

## Goal

Replace the Win32 application's synthetic CPU usage with a low-overhead real system CPU usage sample while preserving the platform-independent core, explicit availability semantics, and existing sampling/UI lifecycle.

## Scope

The first implementation targets ordinary Windows 10/11 x64 desktop systems and uses `GetSystemTimes`. It does not promise strict whole-machine aggregation across multiple processor groups on systems with more than 64 logical processors.

In scope:

- total CPU usage as a ratio;
- first-sample warming-up state;
- recoverable failure and invalid-counter handling;
- deterministic fake-driven unit tests;
- production composition and smoke coverage.

Out of scope:

- CPU temperature acquisition;
- per-core usage;
- PDH, WMI, native NT APIs, kernel drivers, or vendor sensor APIs;
- history, settings, startup integration, or a new logging system.

## Architecture

`WindowsCpuCollector` implements the existing synchronous `ICollector` interface and lives in `src/win32`. `SamplingCoordinator` continues to own and invoke it from its single worker thread. The collector does not create threads, sleep, schedule work, or touch HWND, tray, Direct2D, or DirectWrite resources.

A narrow `ISystemTimesGateway` returns three standard C++ `uint64_t` counters. The production `GetSystemTimesGateway` performs the only `FILETIME`/Win32 conversion in the `.cpp`; tests inject scripted results without including Windows SDK types.

The existing path remains unchanged after collection:

`SamplingCoordinator -> SnapshotMailbox -> AppController UI message -> MonitorDisplayState -> PopupWindow`.

## State machine

Each `collect()` returns a complete Snapshot containing CPU usage and CPU package temperature and consumes one sequence number.

- Successful read without a baseline: save the counters and publish CPU `WarmingUp`.
- Successful read with a valid baseline: publish CPU `Available` with the computed ratio and advance the baseline.
- API failure or invalid counters: clear the baseline and publish CPU `TemporarilyUnavailable`.
- The next successful read after a failure is therefore `WarmingUp`; the following valid read can be `Available`.
- CPU temperature remains `NotSupported` in every state.

All metrics in a Snapshot share the Snapshot timestamp. CPU source is `windows.get_system_times`; temperature source is `windows`.

## Calculation and validation

Windows kernel time includes idle time:

```text
totalDelta = kernelDelta + userDelta
busyDelta  = totalDelta - idleDelta
usageRatio = busyDelta / totalDelta
```

Before subtraction, reject any idle/kernel/user counter regression. Before addition, reject `kernelDelta + userDelta` overflow. Reject `totalDelta == 0` and `idleDelta > totalDelta`. Invalid intervals are unavailable rather than clamped into a plausible value.

A valid interval with `busyDelta == 0` is real, available `0%`, not missing data.

## Failure semantics

`GetSystemTimes` failure and malformed counter intervals are normal runtime failures and must not throw from the collector. They map to `TemporarilyUnavailable`, clear the baseline, and allow the coordinator to keep sampling. Constructor misuse such as a null gateway is a programming error and may be rejected explicitly.

## Verification boundary

Algorithm and recovery behavior are covered with a scripted gateway. The process smoke test accepts only these legal CPU presentations:

- percentage with an empty status;
- `— / 正在准备`;
- `— / 暂时不可用`.

It does not assert a host-specific percentage or require the CI machine to reach Available. Existing lifecycle, tray, hidden-paint, repeated-toggle, authenticated protocol, wrong-cookie, and clean-exit checks remain.

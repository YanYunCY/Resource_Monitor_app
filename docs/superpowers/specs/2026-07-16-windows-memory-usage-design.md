# Windows Memory Usage Design

> Historical design/implementation record reflecting its point-in-time scope; see README.md for current status.

**Date:** 2026-07-16

## Goal

Add low-overhead physical-memory usage to the native Windows monitor without
coupling memory availability to the existing CPU baseline state machine.

## Scope

- physical-memory usage as a ratio;
- `GlobalMemoryStatusEx` as the production source;
- deterministic gateway-driven tests;
- a third metric in the popup and smoke protocol;
- independent CPU and memory failure semantics.

Out of scope:

- committed/page-file usage, process memory, NUMA detail, or memory pressure events;
- byte-count presentation or history;
- settings, alerts, CSV, or startup integration.

## Architecture

`WindowsCpuCollector` remains unchanged and continues to own CPU baseline state.
`WindowsResourceCollector` owns it plus an `IMemoryStatusGateway`. Each collection
starts with the CPU Snapshot, preserves its sequence and timestamp, and appends one
memory sample. The wrapper does not create threads and remains on the existing
`SamplingCoordinator` worker.

The gateway boundary exposes only standard C++ counters:

```text
MemoryStatus { totalPhysical, availablePhysical }
```

Only the production `.cpp` includes Windows SDK types.

## Calculation and Failure Semantics

For a successful, valid read:

```text
usedPhysical = totalPhysical - availablePhysical
usageRatio   = usedPhysical / totalPhysical
```

Reject `totalPhysical == 0` and `availablePhysical > totalPhysical`. API failure or
invalid counters publish `TemporarilyUnavailable` with no value. A valid 0% or 100%
remains `Available`. Memory failures do not clear the CPU baseline, and CPU failures
do not suppress a valid memory sample.

Memory uses `MetricKey::MemoryUsage`, `Unit::Ratio`, and source
`windows.global_memory_status_ex`. Its timestamp matches the containing Snapshot.

## Presentation and Protocol

`MonitorDisplayState` adds `memoryUsage`, formatted with the same percentage rules
as CPU usage. The popup keeps its fixed 360 x 220 DIP footprint and uses three equal
metric columns: CPU usage, memory usage, and CPU temperature.

The smoke shared state adds memory value/status fields and increments the protocol
version. Process coverage accepts a percentage with empty status or an explicit
temporarily-unavailable presentation; it does not assert host-specific usage.

# Disk and Network Telemetry Design

**Date:** 2026-07-17

## Goal

Extend the native Windows resource monitor with low-overhead, truthful visibility
for the Windows system volume and active physical network interfaces:

- system-volume used and total capacity;
- system-volume read and write throughput;
- aggregate physical-interface receive and send throughput.

The slice must preserve the existing sampling-failure generation contract. Ordinary
disk or network API failures are metric-level states and must not stop the worker.

## Product Scope

### Disk

The disk capacity and throughput scope is the logical volume containing the Windows
installation. The implementation resolves the Windows directory to its volume root;
it never assumes `C:`. It does not add together unrelated volumes.

Resolution is one shared pipeline:

1. `GetSystemWindowsDirectoryW` returns the Windows installation path.
2. `GetVolumePathNameW` resolves the capacity root passed to
   `GetDiskFreeSpaceExW`.
3. A root exactly matching ASCII drive-root `[A-Za-z]:\` is normalized to the PDH
   `LogicalDisk` instance `[A-Za-z]:`.
4. Directory mount points, volume-GUID roots, or other roots that cannot be mapped to
   a stable LogicalDisk instance keep capacity support but report disk throughput as
   `NotSupported`; they never fall back to `_Total` or another scope.

The popup presents three disk values:

- `系统盘 已用/总量`: used bytes and total bytes, for example
  `238 / 477 GiB`;
- `系统盘读取`: current system-volume read rate;
- `系统盘写入`: current system-volume write rate.

System-volume resolution is a shared prerequisite: if Windows-directory or volume-root
resolution fails, both capacity and throughput lack an identity and report the mapped
failure. After a root is resolved, capacity reads and the PDH rate pair are independent;
a `GetDiskFreeSpaceExW` failure does not reset a valid PDH query, and a PDH failure does
not suppress valid capacity.

Capacity comes from `GetDiskFreeSpaceExW`. Used bytes are
`totalNumberOfBytes - totalNumberOfFreeBytes`; the quota-sensitive
`freeBytesAvailableToCaller` is not used as total free space. Throughput comes from
one persistent PDH query using English `LogicalDisk(<system-volume>)` read/write
byte-rate counters. Counter paths are built with `PDH_COUNTER_PATH_ELEMENTS_W` and
the two-call `PdhMakeCounterPathW` buffer-size pattern before being passed to
`PdhAddEnglishCounterW`; paths are not assembled by string concatenation.
`PdhAddEnglishCounterW` avoids localized object/counter names but does not replace
instance normalization or path escaping. If a system-volume PDH instance cannot be
derived or the counters do not exist, capacity may remain available while throughput
reports an explicit unavailable state.

### Network

Network throughput is the sum of interfaces returned by `GetIfTable2` that are:

- operationally up;
- marked as hardware interfaces;
- not marked as filter interfaces;
- not explicitly media-disconnected (connected and unknown media states are allowed
  for drivers such as WWAN);
- not software loopback or tunnel interfaces.

This is physical-interface traffic, not VPN-layer, virtual-switch, per-process, or
internet speed-test traffic. Interface identity is the stable `NET_LUID` value.

The popup presents:

- `物理网卡接收`: aggregate `InOctets` delta per actual elapsed second;
- `物理网卡发送`: aggregate `OutOctets` delta per actual elapsed second.

These labels describe observed interface traffic; they do not claim internet
download/upload speed-test results.

## Domain and Formatting

Add metric keys for:

- system-disk used bytes;
- system-disk total bytes;
- system-disk read bytes per second;
- system-disk write bytes per second;
- network receive bytes per second;
- network send bytes per second.

Add `Unit::Bytes` and `Unit::BytesPerSecond`. Capacity uses the paired used/total
samples to produce one presentation value. Formatting is deterministic:

- IEC thresholds are inclusive powers of 1024.
- Capacity selects one unit from `B`, `KiB`, `MiB`, `GiB`, `TiB`, `PiB`, `EiB`
  using the largest threshold not greater than total bytes; used and total share it.
- Rates below 1024 use `B/s`; otherwise they select the largest threshold through
  `GiB/s`. Values above one TiB/s remain expressed in GiB/s rather than growing the
  grammar. The maximum available rate is `9999.9 GiB/s`; a finite value above that
  bound is invalid telemetry and is not formatted as available.
- Scaled values round to the nearest tenth with halfway cases away from zero. A
  trailing `.0` is removed. Unscaled B/s rounds to the nearest whole byte per second.
- Capacity renders `<used> / <total> <unit>`; rate renders `<value> <unit>/s`.
- Negative, non-finite, used-greater-than-total, or nonpositive-total inputs are not
  formatted as available values.

Presentation error precedence is fixed. A present rate sample that is unavailable
preserves its own availability text; a sample marked available but carrying the wrong
key/unit or an invalid/over-limit value renders `TemporarilyUnavailable`. Capacity
preserves an unavailable status only when both present used/total samples carry the
same non-available status with the expected keys and byte units. A present capacity
pair with mixed availability, different unavailable states, wrong keys/units, or
invalid available values renders `TemporarilyUnavailable`. If either required sample
is absent from a Snapshot, display-state mapping renders capacity as `NotPresent`.
Duplicate `MetricKey` entries are malformed Snapshot data rather than first- or
last-wins. A duplicated single-value metric renders `TemporarilyUnavailable` without
suppressing its peers; duplication of either used or total makes the whole capacity
presentation `TemporarilyUnavailable`.

Exact boundary tests include 0, 1023, 1024, 1536, every capacity IEC transition
through EiB, the maximum representable byte input, GiB/s and beyond-GiB/s rates,
the exact rate ceiling, and the first value above it. The longest accepted rate is
`9999.9 GiB/s`. Examples include `0 B/s`, `1023 B/s`, `1 KiB/s`, `1.5 KiB/s`,
`0.5 / 1 KiB`, and `1024 GiB/s`.

A successfully measured idle interval is the real value `0 B/s`; it is never
replaced by unavailable text. Protocol/smoke accepts available strings only when they
match these grammars:

```text
capacity: ^[0-9]+(?:\.[0-9])? / [0-9]+(?:\.[0-9])? (?:B|KiB|MiB|GiB|TiB|PiB|EiB)$
rate:     ^[0-9]+(?:\.[0-9])? (?:B|KiB|MiB|GiB)/s$
```

## Sampling State

After shared volume identity resolves, capacity, the disk-rate pair, the network-rate
pair, CPU, and memory are independent source groups. A failure in one group must not
suppress another group. Read/write
share one PDH query and therefore transition atomically. Receive/send share one
interface set, elapsed interval, and baseline and also transition atomically; the
design never publishes a partial direction pair.

Rate state transitions are deterministic:

```text
No baseline --valid observation--> WarmingUp
WarmingUp --same identities, nondecreasing counters, positive elapsed--> Available
Available --same identities, nondecreasing counters, positive elapsed--> Available
Any state --API failure--> explicit failure state, baseline cleared
Any state --non-empty identity change/counter rollback/nonpositive elapsed--> WarmingUp
Any state --hardware exists but active identity set is empty--> Available 0 B/s,
                                                            baseline cleared
```

PDH owns one two-sample baseline for its read/write pair. The first successful collection is
`WarmingUp`: it performs only `PdhCollectQueryData`, retains the same query and both
counters, and does not call formatted-value APIs or rebuild because rate data is not
yet available. Starting with the second successful collection, both formatted values
must have `PDH_CSTATUS_VALID_DATA` or `PDH_CSTATUS_NEW_DATA` and finite,
nonnegative values. A later invalid status, negative/non-finite direction, or query
failure atomically marks the read/write pair unavailable, closes the complete query,
and recreates it before recovery; the next successful first collection warms again.
Valid formatted values may be zero.

Network classification first creates the structural physical set: rows with
`HardwareInterface == TRUE`, `FilterInterface == FALSE`, and a type other than
software-loopback or tunnel, regardless of current link state. An empty structural
set is `NotPresent`. The active subset additionally requires `OperStatus == Up` and
`MediaConnectState != Disconnected`; Connected and Unknown both qualify.

Rows are sorted by `InterfaceLuid.Value`, duplicate LUID values are invalid, and
identity comparison is order-independent. For each matching LUID, receive and send
deltas are calculated separately. Each directional aggregate is a checked
`uint64_t` sum of per-LUID deltas; an addition that would overflow resets the pair.
Raw absolute counters are never summed to decide overflow.

Network rate calculation uses the observed steady-clock interval, not the configured
one-second/five-second sampling period. A changed non-empty active set, any counter
rollback (`current < baseline`), invalid elapsed time, or checked delta-sum overflow
publishes `WarmingUp` and replaces the entire baseline with the current sorted rows
and time. Duplicate LUIDs instead publish `TemporarilyUnavailable` with
`ERROR_INVALID_DATA` and clear the entire baseline; the next valid table with unique
LUIDs starts with `WarmingUp`. Equal counters over a positive interval are valid and
produce `Available 0 B/s`; the collector never publishes a partial or negative
aggregate. A successful table with an empty structural set reports `NotPresent` and
clears baseline. If the structural set is non-empty but the active subset is empty,
both rates are the truthful available value `0 B/s` and baseline is cleared; a later
eligible set starts with `WarmingUp`. API failure clears baseline rather than
replacing it.

Failure mapping is explicit:

- Win32 `ERROR_ACCESS_DENIED` and PDH `PDH_ACCESS_DENIED` map to
  `PermissionDenied`.
- Volume resolution/space `ERROR_FILE_NOT_FOUND`, `ERROR_PATH_NOT_FOUND`,
  `ERROR_INVALID_DRIVE`, and `ERROR_NOT_READY` map to `NotPresent`.
- PDH `PDH_CSTATUS_NO_OBJECT`, `PDH_CSTATUS_NO_COUNTER`,
  `PDH_CSTATUS_NO_COUNTERNAME`, `PDH_CSTATUS_BAD_COUNTERNAME`, and
  `PDH_INVALID_PATH` map to `NotSupported`.
- PDH `PDH_CSTATUS_NO_INSTANCE` maps to `NotPresent`.
- `GetIfTable2` `ERROR_NOT_SUPPORTED` maps to `NotSupported`; an empty structural
  physical set after a successful call maps to `NotPresent`.
- Other native failures map to `TemporarilyUnavailable`.
- Successful capacity data with `total == 0` or `totalFree > total`, duplicate network
  LUIDs, and malformed or over-limit rate values map to `TemporarilyUnavailable`.
  Win32/network data uses `ERROR_INVALID_DATA`; PDH data uses `PDH_INVALID_DATA` as
  the normalized native code. Every such failure clears its rate-pair baseline.
- First valid rate observation or a non-empty baseline reset maps to `WarmingUp`.

Win32 gateways do not reduce native results to `bool`. Each read returns a normalized
category (`Success`, `WarmingUp`, `NotPresent`, `NotSupported`, `PermissionDenied`,
or `TemporaryFailure`) plus the native `DWORD`/`PDH_STATUS` code for diagnostics and
tests. Providers map that category to domain `Availability`. Disk read/write use one
atomic result, and network receive/send use one atomic result. Ordinary API failures
are returned as data and never throw into `SamplingCoordinator`; only programming or
allocation failures may escape.

PDH initialization is all-or-nothing. Failure after opening the query or adding only
one direction closes every acquired handle during that same call. A runtime collect,
format, or one-direction validation failure also closes the complete query during the
failed call and returns its mapped unavailable pair. Query recreation is deferred to
the next collection; that collection initializes, performs its first collect, and
returns `WarmingUp`. Tests lock open/add/collect/format call counts and cleanup for
first sample, second sample, partial initialization, one-direction failure, and
successful recovery.

Creating a fresh `WindowsResourceCollector` resets CPU, disk, and network baselines
and its snapshot sequence. Process-level identity remains
`(samplingGeneration, snapshotSequence)`.

## Sampling Stop and Recovery

When the coordinator enters `SamplingStopped`, CPU, memory, system-disk capacity,
disk read/write, and network receive/send all display exact
`— / 采样已停止`. CPU temperature preserves its capability state.

Manual restart keeps the stopped presentation until the new generation's first real
Snapshot. On that first Snapshot, capacity may be immediately available while all
rates are normally `WarmingUp`. A later Snapshot can make rates available. Late old
generation messages cannot restore old capacity or throughput.

## Architecture

`WindowsResourceCollector` remains the only production `ICollector` and owns the
process-visible sequence. It composes:

- the existing CPU collector;
- the existing memory gateway;
- a disk metric provider with independently testable capacity and PDH seams;
- a network metric provider with a testable interface-table gateway and pure
  per-interface baseline calculation.

The providers append metrics using the CPU Snapshot timestamp. Network elapsed time
uses `std::chrono::steady_clock`. Windows SDK types stay under `src/win32`; domain and
presentation remain platform-independent.

`resource_monitor_win32_support` publicly carries the `pdh.lib` and `iphlpapi.lib`
link dependencies so every executable and provider test resolves the SDK symbols.
PDH query/counter handles and
`GetIfTable2` tables use deterministic RAII cleanup. No worker-side UI access or
additional polling thread is introduced.

## Popup Layout

The popup remains a quiet, dense operational surface. It uses three unframed rows
separated by subtle horizontal rules:

```text
CPU 使用率       内存使用率       CPU 温度

系统盘 已用/总量                  238 / 477 GiB
系统盘读取                       系统盘写入

物理网卡接收                     物理网卡发送
```

The exact preferred client size is 360 x 296 DIP with a 12 DIP work-area margin. The
top row keeps the existing three-column hierarchy. A full-width system-capacity line
uses a label on the left and the value/status region on the right; disk read/write and
network receive/send each use two half-width cells on their own row. Lower rows use an
18 DIP value format and the existing 13 DIP status format. Worst-case geometry tests
use `1023.9 / 1023.9 GiB`, `9999.9 GiB/s`, and every longest unavailable status.

Full text-fit acceptance at 100%, 125%, 150%, and 200% DPI applies to monitor work
areas of at least 384 x 320 effective DIP (preferred client plus two margins). Below
that boundary, placement is best effort: each actual client dimension is reduced to
the lesser of its preferred dimension and the work-area dimension, the window origin
is clamped inside the work area, and child content is clipped to the reduced client.
No margin or full-text-fit guarantee applies in this fallback. Pure geometry tests
assert every label/value/status rectangle is inside 360 x 296 DIP and non-overlapping.
Native popup tests assert preferred scaled pixel size and work-area containment at 96,
120, 144, and 192 DPI, plus reduced 320 x 240 effective-DIP client size, clipping,
and containment on a below-boundary work area. Rendered bitmap captures at the
supported DPIs are nonblank and receive visual inspection for the worst-case strings
before completion.

## Smoke Protocol

The authenticated smoke protocol increments to version 4. Shared state adds five
formatted value/status pairs:

- system-disk capacity;
- disk read rate;
- disk write rate;
- network receive rate;
- network send rate.

The pairs are appended after the existing CPU-temperature status in this exact order:

1. `systemDiskCapacityValue`, `systemDiskCapacityStatus`;
2. `diskReadRateValue`, `diskReadRateStatus`;
3. `diskWriteRateValue`, `diskWriteRateStatus`;
4. `networkReceiveRateValue`, `networkReceiveRateStatus`;
5. `networkSendRateValue`, `networkSendRateStatus`.

Each field remains `std::array<wchar_t, 32>`. On the required Windows x64 ABI the
v3 prefix remains unchanged and version 4 `SharedState` is 1088 bytes. C++ tests lock
literal version `4`, total size, and each appended field offset. The PowerShell
`StructLayout(LayoutKind.Sequential, CharSet.Unicode)` mirror appends five matching
`ByValTStr(SizeConst=32)` value/status pairs and asserts the same size/version before
reading. It also asserts `Marshal.OffsetOf` for the complete v3 prefix and every new
field. Required x64 offsets are:

```text
publicationSequence 0, size 4, version 8, processId 12,
trayAdded 16, popupVisible 20, snapshotReady 24, samplingStopped 28,
popupHandle 32, samplingGeneration 40, snapshotSequence 48, paintCount 56,
cpuUsageValue 64, cpuUsageStatus 128,
memoryUsageValue 192, memoryUsageStatus 256,
cpuTemperatureValue 320, cpuTemperatureStatus 384,
systemDiskCapacityValue 448, systemDiskCapacityStatus 512,
diskReadRateValue 576, diskReadRateStatus 640,
diskWriteRateValue 704, diskWriteRateStatus 768,
networkReceiveRateValue 832, networkReceiveRateStatus 896,
networkSendRateValue 960, networkSendRateStatus 1024
```

Existing lifecycle, authentication, toggle stability, stopped latch, and generation
recovery checks remain. Process smoke accepts a valid numeric/unit presentation or an
explicit availability state; it never requires nonzero host traffic. Sampling fault
must put every new dynamic field into exact stopped presentation. Restart must expose
a new generation and continuing fresh Snapshots; focused provider tests own exact
first-frame warming and second-frame rate assertions.

`ResourceMonitorSmokeControl.ps1` mirrors the version-4 shared-state ABI and prints
the five new values.

## Out of Scope

- all-volume aggregation, per-volume selection, removable drives, and network shares;
- physical-disk busy percentage, IOPS, latency, queue depth, SMART, or disk temperature;
- per-interface/VPN/virtual-switch breakdown and per-process traffic;
- internet speed testing;
- CPU temperature, fan, voltage, power, or vendor sensor backends;
- history, persistence, alerts, settings, startup integration, or single-instance work.

## Acceptance Boundary

- System-volume resolution is not hard-coded to `C:`. Capacity validates
  `total > 0` and `totalFree <= total`, computes used bytes from total free rather
  than caller-available quota, and labels the pair as used/total.
- Capacity, disk-rate-pair, network-rate-pair, CPU, and memory failures are isolated;
  paired directions deliberately share one availability transition.
- First valid rate samples warm up; real zero rates are available values; actual
  elapsed time drives network rates.
- Interface changes, rollbacks, invalid elapsed time, and API failures reset baseline
  without negative, partial, stale, or fabricated rates.
- Every dynamic metric participates in exact sampling-stopped presentation and fresh
  generation recovery.
- On work areas at least 384 x 320 effective DIP, popup text is non-overlapping and
  the preferred client plus margins fits at the required DPI values; smaller work
  areas use the specified clipped, contained fallback.
- Protocol version 4, helper ABI, Debug/Release suites, repeated Release smoke, invalid
  argument behavior, static hygiene, and process cleanup all pass.

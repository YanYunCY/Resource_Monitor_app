# GPU Telemetry Design

**Date:** 2026-07-21

## Goal

Extend the native Windows resource monitor with truthful, low-overhead telemetry for
one primary discrete GPU:

- busiest-engine utilization;
- dedicated video-memory used and total bytes;
- an explicit GPU-temperature capability state.

The slice preserves the existing sampling-generation and metric-level failure
contracts. GPU discovery or sampling failures must not suppress CPU, memory, disk, or
network data and must never stop the sampling worker.

## Product Scope

### Primary Discrete Adapter

Version 1 reports exactly one primary discrete GPU. Integrated-GPU reporting is a
future enhancement. The production inventory joins DXGI adapter data to DXCore
hardware/integrated classification by LUID:

- the adapter must be hardware;
- it must not be the Microsoft Basic Render Driver or another software adapter;
- DXCore must classify it as non-integrated;
- its LUID must occur in at least one parsable `GPU Engine` PDH instance.

DXGI remains the source of LUID, PCI identity, and `DedicatedVideoMemory`. DXCore is
used only to avoid guessing whether an adapter is integrated. Failure to classify a
present adapter is an unavailable inventory result, not permission to infer a dGPU
from a vendor name or memory size.

PCI identity is the tuple `(VendorId, DeviceId, SubSysId, Revision)`. DXGI may expose
several logical adapters with that same tuple but different LUIDs. Such records form
one physical-adapter candidate. Within a duplicate group, selection first keeps only
LUIDs with parsable PDH GPU Engine instances; it then chooses the record with the
largest `DedicatedVideoMemory`, with unsigned LUID order as a deterministic final
tie-breaker. Duplicate logical records are never summed. Across distinct physical
dGPU candidates, the primary adapter is likewise the eligible candidate with the
largest dedicated memory, followed by PCI tuple and unsigned LUID tie-breakers.

A machine with no hardware non-integrated adapter reports `NotPresent` for
`GpuUsage`, `GpuDedicatedMemoryUsedBytes`, and
`GpuDedicatedMemoryTotalBytes`. A hardware dGPU inventory with no LUID that can be
matched to a GPU Engine instance is a temporary identity failure, not `NotPresent`.
The implementation never falls back to the iGPU, `_Total`, a process-local adapter,
or an arbitrary first DXGI record.

For this GPU-specific `NotPresent` branch, the two visible GPU display pairs use the
value `—` and exact status `未检测到独立显卡`; generic `未检测到` is not sufficient.
The domain availability remains `Availability::NotPresent`, but the GPU presentation
makes the missing discrete-GPU scope explicit.

### GPU Utilization

GPU utilization comes from one persistent English PDH wildcard counter:

```text
\GPU Engine(*)\Utilization Percentage
```

The query is created with `PdhAddEnglishCounterW` so object and counter names are
locale-independent. `PdhGetFormattedCounterArrayW` uses its required two-call
buffer negotiation. `PDH_MORE_DATA` from the size call is expected success-path
control flow, not a telemetry failure.

An engine instance has a form such as:

```text
pid_1234_luid_0x00000000_0x0000ABCD_phys_0_engtype_3D
```

PDH may append `#n` to duplicate instance names. The parser accepts hexadecimal high
and low LUID halves, decimal `phys_N`, and an empty `engtype_` value. It strips only a
terminal PDH duplicate suffix. A separate `eng_N` token is an engine ordinal and must
not be mistaken for `phys_N` or added to the aggregation key.

For the selected LUID, every formatted item must have `PDH_CSTATUS_VALID_DATA` or
`PDH_CSTATUS_NEW_DATA` and a finite value in the inclusive range `[0, 100]`.
Per-process items are grouped by `(luid, phys, engtype)`. Values in each group are
summed, that legal-input sum alone is clamped to `[0, 100]`, and the maximum group
sum becomes adapter utilization. Empty `engtype` participates as its own ordinary
group. The published value is the maximum percentage divided by 100 and therefore
uses `Unit::Ratio`.

This is per-adapter busiest-engine behavior, matching the useful Task-Manager-like
answer to "how busy is this GPU?" It is deliberately not a sum across engines,
processes after grouping, LUIDs, or logical duplicate adapters. A successfully
measured idle GPU is the real available ratio `0.0`.

### Dedicated Video Memory

The popup presents dedicated VRAM as used/total, using the same paired byte grammar
as system-disk capacity. There is no Budget row.

Used bytes come from a second persistent English PDH wildcard counter in the same
query:

```text
\GPU Adapter Memory(*)\Dedicated Usage
```

Only instances whose parsed LUID equals the selected adapter participate. Legal
finite nonnegative matching values are added with overflow checks; a legal sum of
zero is available. A missing matching instance, bad counter status, negative or
non-finite value, overflow, or used-greater-than-total result makes used bytes
`TemporarilyUnavailable` and resets the PDH baseline. It does not hide a valid total.

Total bytes come only from the selected DXGI adapter's
`DXGI_ADAPTER_DESC1::DedicatedVideoMemory`. A positive representable value is
available immediately after adapter selection, including on the first PDH sample.
DXGI `QueryVideoMemoryInfo(...).CurrentUsage` is process-local for this use and must
not be published as system-wide used VRAM. No DXGI budget value is displayed.

The PDH usage and memory arrays are validated independently after the shared query
collect. If one formatted array fails, the other may still publish its valid result
for that Snapshot, and DXGI total remains independent. Any PDH-side failure closes
the complete query after producing that Snapshot so the next successful query must
warm again.

### GPU Temperature

GPU temperature is explicitly `NotSupported`, like the current CPU-temperature
capability. Version 1 does not use NVML, ADL, vendor DLLs, private drivers, kernel
drivers, administrator elevation, or fabricated values.

The frozen domain addition contains exactly three GPU metric keys, so temperature is
a presentation capability field rather than a fourth sampled `MetricKey`.
`MonitorDisplayState` initializes `gpuTemperature` to the standard formatted
`NotSupported` state on every Snapshot and when constructing stopped presentation.
It remains a capability state when sampling stops. The v5 smoke append therefore
contains GPU usage and dedicated-memory display pairs only.

## Domain and Formatting

Add these keys:

- `GpuUsage`, `Unit::Ratio`;
- `GpuDedicatedMemoryUsedBytes`, `Unit::Bytes`;
- `GpuDedicatedMemoryTotalBytes`, `Unit::Bytes`.

`WindowsResourceCollector` emits exactly 12 samples in stable order: the existing
nine, followed by GPU usage, GPU dedicated-memory used, and GPU dedicated-memory
total. Every sample uses the CPU Snapshot timestamp and CPU-owned sequence.

GPU usage formatting accepts only the `GpuUsage` key, `Unit::Ratio`, finite values in
the inclusive range `[0, 1]`, and the existing availability precedence. Available
values render with the existing whole-percent grammar; real zero renders `0%`.
Wrong keys/units, missing values on `Available`, NaN, infinity, negative zero,
negative values, and values over one render `TemporarilyUnavailable` rather than
leaking an invalid percentage.

The fixed GPU-row labels are exact Chinese strings: `独显使用率`, `独显显存`, and
`独显温度`. They identify the selected primary discrete adapter rather than implying
all adapters or an integrated GPU are represented.

Dedicated-memory formatting reuses the disk capacity scale and grammar, but requires
the two GPU memory keys. Used and total share the total-selected IEC unit. Total must
be positive, used must be nonnegative and no greater than total, and both must remain
within the existing byte-domain bound. When both expected samples have the same
non-available state that state is preserved. Mixed states, malformed available data,
wrong keys/units, or duplicate keys render `TemporarilyUnavailable`. A missing member
in a Snapshot renders `NotPresent`.

No formatter converts missing telemetry to zero. No NaN, infinity, negative value,
negative zero, or utilization above 100 percent reaches display or smoke state.

## Sampling State

The GPU provider owns the adapter identity, both wildcard counters, their PDH query,
and the one-collect baseline. Adapter inventory is refreshed on collection so
hot-plug and logical-LUID changes cannot retain stale identity. CPU, memory, disk,
network, GPU PDH data, and GPU DXGI total are independent source groups.

The primary transition is deterministic:

```text
No hardware dGPU --------------------------------------> all three NotPresent
Hardware dGPU, no PDH engine-matched LUID -------------> all three TemporarilyUnavailable
No baseline --valid inventory and first PDH collect ---> usage/used WarmingUp,
                                                          total Available
WarmingUp --same primary, valid second collect --------> usage/used Available,
                                                          total Available
Available --same primary, valid collect ----------------> usage/used Available,
                                                          total Available
Any state --primary PCI identity or selected LUID change> first-sample state for new primary
Any state --PDH collect/array/validation failure -------> affected PDH metric unavailable,
                                                          PDH baseline/query reset
Any state --DXGI total failure --------------------------> total unavailable only
```

The first successful `PdhCollectQueryData` establishes a baseline and returns
`WarmingUp` for both PDH-backed metrics. It may inspect instance names to select the
adapter but does not publish formatted utilization or dedicated usage. Starting with
the second successful collect, formatted arrays may produce available data. Real
zero percent and real zero dedicated bytes are available values.

A runtime query failure, failed array-size or array-fill call, invalid formatted
status, malformed matching instance, missing required matching instance, illegal
numeric value, or checked-sum overflow returns `TemporarilyUnavailable` for the
affected PDH result and closes the complete query. Query recreation is deferred to
the next collection; its first successful collect returns `WarmingUp` again. A valid
peer array may be published for the failure Snapshot, but it also warms after the
shared query is recreated.

If the selected primary disappears, its PCI identity changes, or duplicate
resolution selects a different LUID, no old value crosses the identity boundary.
The old query is closed and the new primary starts with `WarmingUp`; DXGI total may
be immediately available for the new identity. A fresh `WindowsResourceCollector`
resets CPU, disk, network, and GPU baselines plus its process-visible Snapshot
sequence. Each `AppController` sampling generation constructs that fresh collector
and a fresh `WindowsGpuMetricProvider`; restart tests observe those factory creations
as well as the new-generation Snapshot contract.

Failure mapping follows the established native categories:

- no structural hardware dGPU is `NotPresent` for all three keys;
- first successful PDH collection or a non-empty identity reset is `WarmingUp` for
  usage and used bytes;
- runtime PDH failures, malformed array data, and no matching instance are
  `TemporarilyUnavailable` with a reset baseline;
- access denied maps to `PermissionDenied` and resets the baseline;
- an unavailable DXGI/DXCore inventory maps its native failure independently and
  never falls back to an iGPU;
- invalid native data uses `ERROR_INVALID_DATA` for adapter inventory or
  `PDH_INVALID_DATA` for PDH arrays as the normalized diagnostic code.

Win32 gateways retain normalized category and native `HRESULT`, `DWORD`, or
`PDH_STATUS` diagnostics rather than reducing calls to `bool`. Ordinary native
failures are returned as metric data and do not throw into `SamplingCoordinator`.
Only programming or allocation failures may escape.

## Empirical Probe Evidence

The design is grounded in a non-admin probe run on 2026-07-21 on the development
machine:

- `GPU Engine` returned 435 PDH instances; 421 had parsable non-empty `engtype`
  values and 14 Intel instances had an empty `engtype`;
- the first `PdhGetFormattedCounterArrayW` size call returned
  `PDH_MORE_DATA (0x800007D2)`, confirming normal two-call negotiation;
- observed names followed
  `pid_1234_luid_0x00000000_0x0000ABCD_phys_0_engtype_3D`, with possible `#n`
  suffixes and a separate `eng_N` ordinal distinct from `phys_N`;
- the RTX 4060 Laptop GPU appeared as three logical adapters with the same PCI
  identity and different LUIDs, while only one LUID had PDH instances;
- Basic Render Driver D3DKMT node queries returned `STATUS_INVALID_PARAMETER`;
- DXGI/PDH discovery and all required data were available without administrator
  privileges;
- English counter addition worked through `PdhAddEnglishCounterW`, avoiding
  localized object and counter names.

These observations are evidence for the parser, wildcard negotiation, locale,
deduplication, and privilege contracts. They are not hard-coded instance counts,
adapter names, vendor IDs, or LUIDs.

## Sampling Stop and Recovery

When the coordinator enters `SamplingStopped`, exactly nine dynamic display fields
show the standard stopped value/status: CPU usage, memory usage, disk capacity, disk
read, disk write, network receive, network send, GPU usage, and GPU dedicated memory.
CPU temperature preserves its existing capability status when sampling stops
(the production path is normally `NotSupported`); GPU temperature is fixed
`NotSupported`. Reapplying the transition is fully idempotent.

Manual restart retains stopped presentation until the new generation's first real
Snapshot. That Snapshot may publish GPU total immediately while GPU usage and used
VRAM are normally `WarmingUp`. A later Snapshot can make both PDH-backed GPU values
available. A machine without a dGPU instead publishes all three GPU samples as
`NotPresent`. Late old-generation messages cannot restore old adapter identity or
GPU values.

## Architecture

`WindowsResourceCollector` remains the only production `ICollector`. It adds an
injected `IGpuMetricProvider` beside the existing CPU collector, memory gateway, disk
provider, and network provider. `IGpuMetricProvider::collect(timestamp)` returns one
`GpuMetricBatch` containing the three samples and separate inventory, usage, and
memory diagnostics.

`WindowsGpuMetricProvider` owns:

- an SDK-free adapter-inventory gateway returning LUID, PCI identity, hardware,
  integrated, software/Basic-Render, and DXGI dedicated-memory fields;
- an SDK-free PDH array gateway returning copied instance name/status/value rows;
- the selected primary identity and persistent wildcard query baseline;
- pure parsing, duplicate resolution, busiest-engine aggregation, and dedicated-usage
  summation functions directly exercised by provider tests.

COM interfaces, PDH handles, and SDK structures stay under `src/win32`. DXGI/DXCore
COM objects, PDH queries, and buffers use deterministic RAII cleanup. The support
library publicly carries `dxgi`, `dxcore`, and `pdh` so the application and provider
tests resolve the same native implementation. No UI-side collection, worker-side UI
access, administrator path, or additional polling thread is introduced.

## Popup Layout

The popup gains one quiet GPU band between the existing top summary and disk band.
It contains three aligned cells: GPU usage, dedicated VRAM used/total, and GPU
temperature. There is no budget cell and no adapter picker.

```text
CPU usage             Memory usage          CPU temperature

独显使用率             独显显存              独显温度
                      used / total

System disk used / total
System disk read      System disk write

Physical receive      Physical send
```

Preferred client size becomes 360 x 366 DIP with the existing 12-DIP work-area
margin. The top summary remains unchanged. The inserted GPU band consumes 70 DIP;
all existing disk/network geometry shifts down by 70 DIP without changing its
internal dimensions. GPU usage and temperature use equal side cells and dedicated
VRAM uses the wider center cell. A fixed smaller lower-value format is permitted for
the paired VRAM string, but text never scales with viewport width.

Pure geometry and DirectWrite measurement tests must prove all label, value, and
status rectangles are contained and non-overlapping. Worst-case strings include
`100%`, `1023.9 / 1023.9 GiB`, and every longest availability status. Full text-fit
acceptance at 100%, 125%, 150%, and 200% DPI applies to work areas of at least
384 x 390 effective DIP. Smaller work areas use the existing clipped, contained
fallback: each actual client dimension is the lesser of preferred and available,
with no reflow, overlap, or off-work-area placement. WIC captures at all four DPIs
must be nonblank, pass per-cell foreground-pixel checks, and receive visual review.

## Smoke Protocol

The authenticated smoke protocol increments from version 4 to version 5. The entire
1088-byte v4 layout is a frozen prefix. Append these `std::array<wchar_t, 32>` pairs
in exact order:

1. `gpuUsageValue`, `gpuUsageStatus`;
2. `gpuDedicatedMemoryValue`, `gpuDedicatedMemoryStatus`.

On the required Windows x64 ABI, v5 `SharedState` is 1344 bytes. Required offsets
are:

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
networkSendRateValue 960, networkSendRateStatus 1024,
gpuUsageValue 1088, gpuUsageStatus 1152,
gpuDedicatedMemoryValue 1216, gpuDedicatedMemoryStatus 1280
```

C++ tests lock literal version `5`, total size, the complete v4 prefix, and every new
offset. The PowerShell sequential Unicode mirror appends the same four fields and
asserts `Marshal.SizeOf` and every `Marshal.OffsetOf` before reading. Query output
includes both GPU displays. `AllDynamicMetricsStopped` covers the frozen nine dynamic
fields. `AllTelemetryLegal` accepts only valid numeric/unit grammar or an explicit
availability state; it never requires nonzero utilization or VRAM use.

Sampling fault puts both appended GPU displays into exact stopped presentation.
Restart must expose a new generation and a fresh Snapshot: dGPU hosts may show total
with PDH warming, no-dGPU hosts show `NotPresent`, and subsequent frames remain legal.
Existing authentication, seqlock, lifecycle, toggle, timeout, stopped latch,
generation recovery, invalid-argument, and cleanup checks remain unchanged.

The production-AppController restart smoke test must prove reconstruction rather than
only a generation change. The first published Snapshot of the new generation has
sequence `0`, a test-observed timestamp from that new Snapshot (not the stopped or
old-generation Snapshot), and on a dGPU host both GPU usage and dedicated-memory
used display `WarmingUp` rather than carrying an `Available` pair. The total may be
available. A no-dGPU host instead displays the exact GPU-specific `NotPresent` pair
`—` / `未检测到独立显卡` for both appended fields. This timestamp observation uses an
AppController test seam and does not add a field to the frozen v5 shared ABI.

Wrong-cookie Query, Fault, and Restart attempts must leave both appended GPU
value/status pairs byte-identical to their values immediately before each attempt.

## Validation

Provider tests use scripted SDK-free gateways and lock:

- dGPU-only selection, iGPU exclusion, Basic Render exclusion, no-dGPU
  `NotPresent`, and no-match temporary failure;
- PCI-duplicate deduplication where only one LUID has PDH data, deterministic ties,
  and proof that values from duplicate LUIDs are never summed;
- LUID parsing, terminal `#n`, empty `engtype`, and `eng_N` versus `phys_N`;
- process aggregation by `(luid, phys, engtype)`, legal per-item validation,
  group-only clamp, busiest-group maximum, real zero, and no cross-engine sum;
- a scripted current-array churn case: after a baseline, `pid_A` disappears and
  `pid_B` appears while the same valid `(luid, phys, engtype)` group remains. The
  provider aggregates that current array normally, without an identity failure or a
  baseline reset;
- first-collect warming, second-collect availability, all native failure paths,
  close/recreate cleanup, identity change, and recovery warming;
- dedicated-memory zero, used/total independence, missing memory instance, checked
  overflow, and rejection of used greater than DXGI total;
- exact source/key/unit/timestamp/order for all 12 collector samples.

Presentation, native popup, protocol, Debug/Release, repeated process-smoke, static
hygiene, and process-cleanup gates retain the existing suite structure. Runtime smoke
must be hardware-agnostic: both legal dGPU telemetry and explicit no-dGPU states pass.

## Out of Scope

- integrated-GPU display or an adapter selector;
- multiple-dGPU aggregation, per-GPU rows, per-process GPU usage, or per-engine UI;
- GPU memory budget, shared memory, process-local DXGI `CurrentUsage`, PCIe traffic,
  clock, fan, voltage, power, throttle, encoder detail, or history;
- GPU temperature backends, NVML, ADL, vendor APIs/DLLs, drivers, administrator
  elevation, or installation work;
- D3DKMT in version 1.

D3DKMT is documented only as a possible future fallback after independent design and
validation. Any future timing implementation must treat D3DKMT running-time values
as 100-nanosecond ticks; comments or probes that describe them as microseconds are a
known unit pitfall and must not drive arithmetic. The observed Basic Render Driver
`STATUS_INVALID_PARAMETER` node-query behavior is another reason it is not a v1
fallback.

## Acceptance Boundary

- One hardware non-integrated adapter is selected only through LUID-correlated PDH
  evidence, with PCI-duplicate logical adapters deduplicated and never summed.
- Utilization is the maximum legal `(luid, phys, engtype)` group sum divided by 100;
  empty engine type is valid, and `eng_N` is never substituted for `phys_N`.
- VRAM used is matching-LUID PDH Dedicated Usage; total is DXGI
  DedicatedVideoMemory; used failure never hides valid total and CurrentUsage/Budget
  never appears.
- First PDH data warms, real zero is available, failures reset baseline, malformed
  numeric data never leaks, and machines without a dGPU report all three keys as
  `NotPresent`.
- The collector contains exactly 12 stable samples; stopped presentation contains
  nine dynamic stopped fields and two `NotSupported` temperature capabilities.
- The popup adds exactly one GPU band, remains contained and non-overlapping at the
  required DPIs, uses the exact labels `独显使用率`, `独显显存`, `独显温度`, and uses
  the existing clipped fallback below 384 x 390 effective DIP. No-dGPU display is
  exactly `—` / `未检测到独立显卡` for both GPU value/status pairs.
- Protocol v5 is exactly 1344 bytes on x64 and preserves every byte/offset of the
  frozen 1088-byte v4 prefix before appending the two GPU display pairs.
- Fresh Debug/Release suites, repeated Release smoke, ABI validation, visual
  captures, invalid-argument behavior, static hygiene, and process cleanup pass.

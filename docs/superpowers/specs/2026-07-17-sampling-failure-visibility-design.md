# Sampling Stop and Recovery Design

> Historical design/implementation record reflecting its point-in-time scope; see README.md for current status.

**Date:** 2026-07-17

## Goal

Prevent the tray application from silently presenting frozen CPU and memory values
after the sampling worker stops, and give the user an explicit in-app recovery path.

## User-visible behavior

- Normal Win32 API failures remain metric-level `TemporarilyUnavailable` samples and
  do not stop sampling.
- If an exception escapes collection or Snapshot publication, CPU and memory change
  to `— / 采样已停止`. This uses a new `Availability::SamplingStopped`; `Stale`
  remains reserved for future age-based expiry.
- CPU temperature stays at its existing capability state. With the current Windows
  collector it remains `— / 不支持`, including a failure before the first Snapshot.
- The tray, popup, context menu, and normal exit remain responsive.
- While stopped, the tray context menu exposes `重新采样`. Selecting it creates a
  fresh collector/coordinator. The stopped presentation remains until the first
  Snapshot from that new sampling generation arrives.
- A successful restart re-establishes the CPU baseline, so its first CPU sample is
  normally `WarmingUp`; memory may be immediately available. A second foreground
  sample proves continuing recovery rather than a one-off text change.
- If restart construction or thread startup fails, the application remains in
  `SamplingStopped` and keeps the retry action available without showing a dialog.

No stopped or restart path preserves the last percentage, substitutes `0%`, or
restores an old Snapshot.

## Coordinator failure contract

`SamplingCoordinator` gains an optional failure callback. For each `start()`
generation, the worker invokes it at most once when an exception escapes
`ICollector::collect()` or the Snapshot callback. The callback runs on the worker
thread, outside the coordinator mutex, and must not destroy or stop that same
coordinator. Exceptions from the failure callback are contained before the worker
marks itself stopped.

A stop request wins races with an in-flight failure: if the stop token is requested
when the exception is handled, no failure callback is emitted. Clean stop and normal
destruction therefore never produce a stopped-state notification. Automatic retry
is not attempted in the worker because it cannot classify allocation failures or
arbitrary collector defects.

The production Snapshot callback is allowed to propagate `SnapshotMailbox`
allocation/publication exceptions into this contract. `PostMessageW` delivery
failure remains a recoverable mailbox notification failure and does not throw.

## Application sampling generations

`AppController` owns a non-zero `samplingGeneration` incremented for every initial
start or manual restart. Snapshot and failure callbacks capture their generation;
their posted messages carry it. The UI accepts only the active generation.

The application state machine is:

```text
Running(N) --worker failure--> SamplingStopped(N)
SamplingStopped(N) --retry--> Restarting(N+1)
Restarting(N+1) --first Snapshot--> Running(N+1)
Restarting(N+1) --startup/worker failure--> SamplingStopped(N+1)
```

Entering `SamplingStopped` latches the stopped state, drains the latest mailbox
payload, and rejects every later Snapshot message for that generation. Restart joins
and destroys the old coordinator, drains the mailbox again, increments the active
generation, constructs a fresh `WindowsResourceCollector`, and starts it using the
popup's current foreground/background sampling mode.

Collector-local `Snapshot::sequence()` resets when a fresh collector is created.
The pair `(samplingGeneration, snapshotSequence)` is the process-level identity;
callers must not compare bare sequence values across generations.

## Reliable worker-to-UI notification

The failure callback does not touch popup, renderer, tray, or smoke shared memory.
It release-stores the failed generation in an atomic pending-failure field, then
posts `kSamplingFailedMessage` as a wakeup. `AppController` acquire-checks the pending
field while handling host messages, so `PostMessageW` queue failure during normal
operation cannot leave the worker stopped with no UI state transition. Old-generation
pending failures are cleared and ignored.

Internal `kSamplingFailedMessage` and externally driven smoke commands use distinct
message IDs. Shutdown still joins/resets sampling before destroying tray, popup,
renderer, host window, or the atomic state owner.

## Presentation and menu ownership

`MonitorDisplayState::markDynamicMetricsSamplingStopped()` owns the display rule:

- CPU usage -> `SamplingStopped`;
- memory usage -> `SamplingStopped`;
- CPU temperature -> preserve its current capability presentation; if no Snapshot
  has ever arrived, initialize it to the current collector invariant `NotSupported`;
- sequence -> unchanged.

Repeated calls are idempotent. `TrayIcon::createContextMenu` receives the stopped
state and includes `重新采样` only while retry is valid. Running and restarting states
do not expose or accept duplicate restarts.

## Smoke boundary

The authenticated smoke protocol increments to version 3. Shared state adds
`samplingGeneration` and `samplingStopped`; its existing metric strings expose the
exact stopped and recovered presentations.

Two authenticated test-only commands are added:

- inject sampling failure for the active generation after cleanly joining its worker;
- request the same restart transition as the tray menu.

Wrong-cookie variants of both commands return `0` and cause no state change. The
fault command, restart command, and internal failure wakeup have separate message IDs.

Process smoke first preserves all current lifecycle/resource assertions, then:

1. keeps the popup visible and proves a wrong-cookie fault does not stop sequence
   progress;
2. injects a valid fault and observes exact stopped text and a stable stopped latch
   for longer than one foreground interval;
3. proves hide/show/paint still works after failure;
4. proves wrong-cookie restart is rejected;
5. restarts, observes generation increase, waits for the first fresh Snapshot, then
   waits for a different second sequence within the foreground interval budget;
6. exits cleanly.

## Scope

In scope:

- coordinator exception notification for collector and Snapshot callback failures;
- generation-aware stopped/restarting/running application state;
- explicit stopped availability and presentation;
- tray retry action and authenticated process-smoke recovery;
- deterministic unit/process coverage and protocol/documentation updates.

Out of scope:

- automatic retry, backoff, logging, crash reporting, or error dialogs;
- stale timeouts while the worker is still running;
- history curves, persistence, alerts, settings, or startup integration;
- single-instance behavior;
- broader metric-value validation or collector aggregation refactors.

## Acceptance boundary

- Collector and Snapshot-callback exceptions each stop the coordinator and notify
  exactly once for that generation; failure-callback exceptions remain contained.
- Optional failure callback and clean stop are safe and notify zero times.
- Existing values, empty initial state, and repeated stopped transitions all render
  exact CPU/memory `— / 采样已停止`, preserve temperature capability semantics, and
  never change sequence or fabricate zero.
- Late same-generation and every old-generation Snapshot/failure message cannot
  overwrite stopped or restarted state.
- Retry is accepted only while stopped, uses the current popup visibility, creates a
  new non-zero generation, and requires two fresh Snapshots to prove continued work.
- Protocol tests assert literal version `3`, not only self-consistency with a constant.
- Fresh Debug/Release builds and full CTest pass; Release smoke repeats 3/3; invalid
  smoke arguments still exit quickly with code 2; static hygiene remains clean.

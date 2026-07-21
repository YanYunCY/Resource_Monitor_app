# Windows Memory Usage Implementation Plan

> Historical design/implementation record reflecting its point-in-time scope; see README.md for current status.

> Execute RED -> GREEN and record only observed evidence in
> `.superpowers/sdd/progress.md`.

## Task 1: Freeze domain and presentation behavior

1. Add `MetricKey::MemoryUsage` and `MonitorDisplayState::memoryUsage`.
2. Add formatter/display tests for available, unavailable, reordered, and missing
   memory samples.
3. Confirm focused tests fail before the implementation is complete.

## Task 2: Implement collection

1. Add `WindowsResourceCollector.h/.cpp` with `MemoryStatus`, an injectable gateway,
   and the `GlobalMemoryStatusEx` production adapter.
2. Cover 0%, ordinary usage, 100%, API failure, invalid counters, timestamp/source,
   sequence preservation, and CPU/memory failure independence.
3. Register the source and focused test, then run it to GREEN.

## Task 3: Wire presentation and process coverage

1. Compose `WindowsResourceCollector` in `AppController`.
2. Render CPU, memory, and temperature in stable equal-width columns.
3. Extend `SharedState`, increment the smoke protocol version, publish memory text,
   and accept only legal memory presentations.
4. Run focused presentation and Win32 smoke tests.

## Task 4: Document and verify

1. Update README with the real memory source and remaining scope.
2. Run full Debug and Release builds and CTest.
3. Repeat Release smoke, probe invalid arguments, and run static hygiene checks.
4. Update the shared Claude handoff with actual evidence and remaining manual checks.

# Verification History

> Retrospective record migrated from the local progress ledger
> (`.superpowers/sdd/progress.md`, which is gitignored). It captures the final
> verification evidence observed at the completion of each shipped slice. Going
> forward, update this file whenever a slice is completed so the verification
> evidence lives in version control.

## Win32 tray synthetic slice (2026-07-11)

- Debug CTest 13/13 and Release CTest 13/13 passed.
- Release runtime smoke driven manually through query / toggle / wrong-cookie /
  exit; an invalid token exited with code 2 immediately.
- `git diff --check` clean apart from line-ending warnings; Qt/QML grep hit docs
  only. Explorer restart and DPI / multi-display placement remained manual-only
  acceptance items.

## Windows CPU usage collector slice (2026-07-12)

- Full Debug build and CTest 14/14; full Release build and CTest 14/14.
- Release process smoke repeated 3/3 (authenticated query, wrong-cookie
  rejection, legal CPU presentation, tray popup toggles, hidden-paint stability,
  repeated-toggle resource stability, clean exit).
- Invalid smoke arguments exited with code 2 in about one second with no blocking
  dialog.

## Windows memory usage slice (2026-07-16)

- Full Debug build and CTest 15/15; full Release build and CTest 15/15.
- Release process smoke repeated 3/3 with protocol v2 (real CPU/memory
  presentation, wrong-cookie rejection, popup lifecycle, hidden-paint stability,
  repeated-toggle resource stability, clean exit).
- Invalid smoke arguments exited with code 2 in about 1.05 seconds.

## Sampling-failure visibility slice (2026-07-17)

- Fresh Debug configure/build/CTest 16/16; fresh Release configure/build/CTest
  16/16, followed by Release process smoke 3/3.
- Invalid smoke arguments exited with code 2 in about 45 ms.
- Real tray UI Automation and Release helper-driven recovery observed
  generation 1 stopped, then generation 2 with two fresh sequences and exit 0.

## Disk/network throughput slice (2026-07-17)

- Fresh Debug configure/build/CTest 18/18; fresh Release configure/build/CTest
  18/18, followed by Release process smoke 3/3.
- Protocol v4 preserves the 448-byte v3 prefix and appends five value/status
  pairs; the x64 `SharedState` ABI is frozen at 1088 bytes.
- Release WIC captures at 96 / 120 / 144 / 192 DPI produced the exact four
  expected files with no clipping, overlap, missing text, spacing drift, or DPI
  reflow on visual inspection.

## PR #4 pre-merge verification (2026-07-17)

- Fresh Debug 18/18 and fresh Release 18/18.
- Release process smoke 3/3.

## GPU telemetry slice (2026-07-21)

- Design and plan passed product, architecture, and adversarial-test review after
  eight findings were fixed; re-review PASS 9/9.
- A live interactive-desktop probe caught a real-path production bug the scripted
  unit tests missed: DXCore classification fails with `E_INVALIDARG` for two of
  the three duplicate RTX logical LUIDs, which broke adapter selection and made
  every frame `TemporarilyUnavailable`. The fix inherits hardware classification
  from an exact-PCI-match verified peer; PDH instance evidence still selects the
  active LUID. A three-duplicate-LUID regression test now covers this.
- Real-path frame-by-frame diagnostic after the fix: frame 1 `WarmingUp` with
  DXGI total available, frames 2+ `Available` with plausible usage and ~0.9 GiB
  dedicated VRAM used on the RTX 4060 host.
- Fresh Debug configure/build/CTest 19/19; fresh Release configure/build/CTest
  19/19, followed by Release process smoke 3/3 (interactive desktop).
- Interactive Debug smoke passed 5/5 including the restart assertions: fresh
  generation first snapshot sequence 0 with GPU usage warming again.
- Protocol v5 preserves the 1088-byte v4 prefix and appends two GPU value/status
  pairs at offsets 1088/1152/1216/1280; the x64 `SharedState` ABI is 1344 bytes.
  Offline `ValidateAbi`: ProtocolVersion=5, SharedStateSize=1344, AbiValid=True,
  GrammarValid=True.
- Release helper recovery flow: generation 1 first snapshot showed GPU
  `— / 正在准备`; fault latched `— / 采样已停止`; restart reached generation 2
  sequence 0 warming, then sequence 1 `2%` usage with `0.9 / 7.8 GiB` VRAM;
  exit code 0.
- Release WIC captures at 96 / 120 / 144 / 192 DPI produced the exact four
  expected files (28,506 / 40,135 / 42,289 / 45,562 bytes) with the new GPU band
  and no clipping, overlap, missing text, or DPI reflow on visual inspection.
- Invalid smoke arguments exited with code 2 in 54 ms.
- Static gates passed: PowerShell AST, `git diff --check`, protocol-v4 residue,
  forbidden GPU backend (NvAPI/NVML/word-boundary ADL/D3DKMT/QueryVideoMemoryInfo/
  CurrentUsage), GUI residue, platform boundary, byte-identical verify recipes,
  and process cleanup.

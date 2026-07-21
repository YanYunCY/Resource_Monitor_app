# Resource Monitor verification

Use this recipe after runtime-affecting changes to the native Win32 resource monitor.

1. Run fresh Debug and Release verification.

   ```powershell
   cmake --preset windows-debug --fresh
   if ($LASTEXITCODE -ne 0) { throw "Debug configure failed" }
   cmake --build --preset windows-debug
   if ($LASTEXITCODE -ne 0) { throw "Debug build failed" }
   ctest --preset windows-debug --output-on-failure
   if ($LASTEXITCODE -ne 0) { throw "Debug tests failed" }
   cmake --preset windows-release --fresh
   if ($LASTEXITCODE -ne 0) { throw "Release configure failed" }
   cmake --build --preset windows-release
   if ($LASTEXITCODE -ne 0) { throw "Release build failed" }
   ctest --preset windows-release --output-on-failure
   if ($LASTEXITCODE -ne 0) { throw "Release tests failed" }
   ctest --test-dir build/windows-release -C Release --output-on-failure -R resource_monitor.win32_smoke --repeat until-fail:3
   if ($LASTEXITCODE -ne 0) { throw "Release smoke repetition failed" }
   ```

2. Validate the protocol v5 ABI and case-sensitive presentation grammar offline.

   ```powershell
   $abi = powershell -NoProfile -ExecutionPolicy Bypass -File tools/ResourceMonitorSmokeControl.ps1 -Token 1 -Command ValidateAbi
   if ($LASTEXITCODE -ne 0) { throw "protocol v5 ABI validation failed" }
   $abi
   ```

   Require protocol 5, SharedStateSize 1344, AbiValid=True, and GrammarValid=True.

3. Drive the real Release helper recovery flow with absolute deadlines.

   ```powershell
   $token = [Guid]::NewGuid().ToString('N')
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
       do {
           try { $before = Invoke-Control Query $deadline } catch { $before = $null }
           $ready = $before -and $before.ProcessId -eq $p.Id -and
               $before.SamplingGeneration -ne 0 -and
               -not $before.SamplingStopped -and $before.AllTelemetryLegal
           if (-not $ready) { Start-Sleep -Milliseconds 25 }
       } while (-not $ready -and [DateTime]::UtcNow -lt $deadline)
       if (-not $ready) { throw 'initial Query timed out or was invalid' }

       $deadline = [DateTime]::UtcNow.AddSeconds(3)
       Invoke-Control Toggle $deadline 1000 | Out-Null
       do {
           $before = Invoke-Control Query $deadline
           if (-not $before.PopupVisible) { Start-Sleep -Milliseconds 25 }
       } while (-not $before.PopupVisible -and [DateTime]::UtcNow -lt $deadline)
       if (-not $before.PopupVisible) { throw 'popup did not enter foreground mode' }

       $deadline = [DateTime]::UtcNow.AddSeconds(3)
       Invoke-Control Fault $deadline 1000 | Out-Null
       $stopped = Invoke-Control Query $deadline
       if (-not $stopped.SamplingStopped -or
           $stopped.SamplingGeneration -ne $before.SamplingGeneration -or
           -not $stopped.AllDynamicMetricsStopped) {
           throw 'stopped contract failed'
       }

       $deadline = [DateTime]::UtcNow.AddMilliseconds(2800)
       Invoke-Control Restart $deadline 1000 | Out-Null
       do {
           $first = Invoke-Control Query $deadline
           $ready = $first.ProcessId -eq $p.Id -and
               $first.SamplingGeneration -ne $before.SamplingGeneration -and
               -not $first.SamplingStopped -and $first.PopupVisible -and
               $first.AllTelemetryLegal
           if (-not $ready) { Start-Sleep -Milliseconds 25 }
       } while (-not $ready -and [DateTime]::UtcNow -lt $deadline)
       if (-not $ready) { throw 'first recovery Snapshot timed out' }

       $newGeneration = $first.SamplingGeneration
       $deadline = [DateTime]::UtcNow.AddMilliseconds(2800)
       do {
           $second = Invoke-Control Query $deadline
           $ready = $second.SamplingGeneration -eq $newGeneration -and
               -not $second.SamplingStopped -and $second.PopupVisible -and
               $second.SnapshotSequence -gt $first.SnapshotSequence -and
               $second.AllTelemetryLegal
           if (-not $ready) { Start-Sleep -Milliseconds 25 }
       } while (-not $ready -and [DateTime]::UtcNow -lt $deadline)
       if (-not $ready) { throw 'second recovery Snapshot timed out' }

       $deadline = [DateTime]::UtcNow.AddSeconds(5)
       Invoke-Control Exit $deadline 1000 | Out-Null
       $remaining = [int][Math]::Floor(($deadline - [DateTime]::UtcNow).TotalMilliseconds)
       if ($remaining -le 0 -or -not $p.WaitForExit($remaining) -or $p.ExitCode -ne 0) {
           throw 'helper scenario exit failed'
       }
   } finally {
       if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit() }
   }
   ```

4. Generate and inspect the four exact Release popup captures with a 15-second process deadline.

   ```powershell
   cmake --build --preset windows-release --target popup_window_test
   if ($LASTEXITCODE -ne 0) { throw "Release popup capture build failed" }
   $capture = "build/visual-validation/gpu-release"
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
   $expected | ForEach-Object {
       if ((Get-Item "$capture/$_").Length -le 1024) { throw "$_ is empty or truncated" }
   }
   ```

   Inspect all four images for clipping, overlap, missing text, inconsistent spacing, and DPI-dependent reflow.

5. Probe invalid smoke arguments. Require exit code 2 and total elapsed time below two seconds.

   ```powershell
   $sw = [Diagnostics.Stopwatch]::StartNew()
   $p = Start-Process "build/windows-release/src/Release/ResourceMonitor.exe" -ArgumentList "--smoke-test", "--smoke-token=not-valid" -PassThru -WindowStyle Hidden
   if (-not $p.WaitForExit(2000)) { $p.Kill(); $p.WaitForExit(); throw "invalid arguments timed out" }
   $sw.Stop()
   if ($p.ExitCode -ne 2 -or $sw.ElapsedMilliseconds -ge 2000) {
       throw "invalid argument contract failed"
   }
   ```

6. Finish with fail-closed static hygiene and process cleanup.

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

   git grep -n -i -E 'kProtocolVersion[[:space:]]*=[[:space:]]*4|protocol([[:space:]-]+version)?[[:space:]-]+`?v?4`?' -- README.md src tests tools
   if ($LASTEXITCODE -ne 1) { throw "obsolete protocol residue scan matched or failed" }

   git grep -n -i -E 'NvAPI|NVML|D3DKMT|QueryVideoMemoryInfo|CurrentUsage' -- src tests tools
   if ($LASTEXITCODE -ne 1) { throw "forbidden GPU backend/source scan matched or failed" }

   git grep -n -i -w 'ADL' -- src tests tools
   if ($LASTEXITCODE -ne 1) { throw "forbidden ADL backend scan matched or failed" }

   git grep -n -E 'Qt6|QML|RESOURCE_MONITOR_BUILD_GUI' -- README.md src tests tools
   if ($LASTEXITCODE -ne 1) { throw "GUI residue scan matched or failed" }

   git grep -n -E '#[[:space:]]*include[[:space:]]*[<"]windows(\.h)?[>"]' -- src/core src/domain src/presentation
   if ($LASTEXITCODE -ne 1) { throw "platform-boundary scan matched or failed" }

   $a = (Get-FileHash .agents/skills/verify/SKILL.md -Algorithm SHA256).Hash
   $c = (Get-FileHash .claude/skills/verify/SKILL.md -Algorithm SHA256).Hash
   if ($a -ne $c) { throw "Codex and Claude verify recipes differ" }

   if (Get-Process ResourceMonitor -ErrorAction SilentlyContinue) {
       throw "leftover ResourceMonitor process"
   }
   ```

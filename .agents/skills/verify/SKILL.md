# Resource Monitor verification

Use this project recipe after making runtime-affecting changes to the native Win32 resource monitor.

1. Build and run the full Debug suite:
   ```bash
   cmake --build --preset windows-debug
   ctest --preset windows-debug --output-on-failure
   ```
2. Build and run the full Release suite:
   ```bash
   cmake --build --preset windows-release
   ctest --preset windows-release --output-on-failure
   ```
3. Drive the real Release app through the smoke interface when Win32 app behavior changed:
   - Launch `build/windows-release/src/Release/ResourceMonitor.exe --smoke-test --smoke-token=<hex>`.
   - Find the hidden `ResourceMonitor.HostWindow` for that PID.
   - Send the smoke query/toggle/exit messages from `src/win32/SmokeProtocol.h` with the derived token cookie.
   - Confirm protocol version `2`, legal CPU and memory presentations, popup visible after toggle, popup hidden after second toggle, wrong-cookie query returns `0`, and process exits `0`.
4. Probe invalid smoke arguments:
   ```bash
   build/windows-release/src/Release/ResourceMonitor.exe --smoke-test --smoke-token=not-valid
   ```
   Expected: exits quickly with code `2` and no blocking GUI error dialog.
5. Finish with static hygiene:
   ```bash
   git diff --check
   git status --short --branch
   git grep -n -E "Qt6|QML|RESOURCE_MONITOR_BUILD_GUI" -- ':!docs'
   ```

Notes:
- The broader grep without `:!docs` intentionally hits historical design documents that describe forbidden GUI routes.
- Explorer restart recovery and DPI/multi-display placement still require an interactive manual desktop check when those areas change.

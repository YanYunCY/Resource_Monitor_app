#pragma once

#include <windows.h>

namespace resource_monitor::win32 {

inline constexpr UINT kTrayIconId = 1U;
inline constexpr UINT kTrayCallbackMessage = WM_APP + 1U;
inline constexpr UINT kSnapshotReadyMessage = WM_APP + 2U;
inline constexpr UINT kSamplingFailedMessage = WM_APP + 3U;
inline constexpr UINT kCommandTogglePanel = 1001U;
inline constexpr UINT kCommandExit = 1002U;
inline constexpr UINT kCommandRestartSampling = 1003U;

} // namespace resource_monitor::win32

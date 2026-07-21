#pragma once

#include "presentation/MonitorDisplayState.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace resource_monitor::win32::smoke {

inline constexpr std::uint32_t kProtocolVersion = 5U;
inline constexpr int kInvalidArgumentsExitCode = 2;
inline constexpr std::size_t kMaximumTokenLength = 32U;
inline constexpr std::size_t kMetricTextLength = 32U;
inline constexpr UINT kQueryMessage = WM_APP + 10U;
inline constexpr UINT kToggleMessage = WM_APP + 11U;
inline constexpr UINT kExitMessage = WM_APP + 12U;
inline constexpr UINT kFaultMessage = WM_APP + 13U;
inline constexpr UINT kRestartMessage = WM_APP + 14U;
inline constexpr UINT kSnapshotTimestampMessage = WM_APP + 15U;
inline constexpr wchar_t kHostClassName[] = L"ResourceMonitor.HostWindow";

enum class ParseStatus {
    Disabled,
    Enabled,
    Invalid
};

struct Configuration final {
    std::wstring token;
    std::wstring mappingName;
    std::wstring hostWindowName;
    std::uint32_t cookie = 0U;
};

struct ParseResult final {
    ParseStatus status = ParseStatus::Disabled;
    Configuration configuration;
};

struct SharedState final {
    alignas(4) volatile LONG publicationSequence = 0;
    std::uint32_t size = sizeof(SharedState);
    std::uint32_t version = kProtocolVersion;
    std::uint32_t processId = 0U;
    std::uint32_t trayAdded = 0U;
    std::uint32_t popupVisible = 0U;
    std::uint32_t snapshotReady = 0U;
    std::uint32_t samplingStopped = 0U;
    std::uint64_t popupHandle = 0U;
    std::uint64_t samplingGeneration = 0U;
    std::uint64_t snapshotSequence = 0U;
    std::uint64_t paintCount = 0U;
    std::array<wchar_t, kMetricTextLength> cpuUsageValue{};
    std::array<wchar_t, kMetricTextLength> cpuUsageStatus{};
    std::array<wchar_t, kMetricTextLength> memoryUsageValue{};
    std::array<wchar_t, kMetricTextLength> memoryUsageStatus{};
    std::array<wchar_t, kMetricTextLength> cpuTemperatureValue{};
    std::array<wchar_t, kMetricTextLength> cpuTemperatureStatus{};
    std::array<wchar_t, kMetricTextLength> systemDiskCapacityValue{};
    std::array<wchar_t, kMetricTextLength> systemDiskCapacityStatus{};
    std::array<wchar_t, kMetricTextLength> diskReadRateValue{};
    std::array<wchar_t, kMetricTextLength> diskReadRateStatus{};
    std::array<wchar_t, kMetricTextLength> diskWriteRateValue{};
    std::array<wchar_t, kMetricTextLength> diskWriteRateStatus{};
    std::array<wchar_t, kMetricTextLength> networkReceiveRateValue{};
    std::array<wchar_t, kMetricTextLength> networkReceiveRateStatus{};
    std::array<wchar_t, kMetricTextLength> networkSendRateValue{};
    std::array<wchar_t, kMetricTextLength> networkSendRateStatus{};
    std::array<wchar_t, kMetricTextLength> gpuUsageValue{};
    std::array<wchar_t, kMetricTextLength> gpuUsageStatus{};
    std::array<wchar_t, kMetricTextLength> gpuDedicatedMemoryValue{};
    std::array<wchar_t, kMetricTextLength> gpuDedicatedMemoryStatus{};
};

[[nodiscard]] ParseResult parseCommandLine(const wchar_t* commandLine);
[[nodiscard]] bool isValidToken(std::wstring_view token) noexcept;
[[nodiscard]] std::uint32_t deriveCookie(std::wstring_view token) noexcept;
[[nodiscard]] std::wstring makeMappingName(std::wstring_view token);
[[nodiscard]] std::wstring makeHostWindowName(std::wstring_view token);
void copyMetricText(std::wstring_view source,
                    std::array<wchar_t, kMetricTextLength>& destination) noexcept;
void copyDisplayMetrics(
    const MonitorDisplayState& display,
    SharedState& destination
) noexcept;

} // namespace resource_monitor::win32::smoke

#pragma once

#include <chrono>
#include <optional>
#include <string>

namespace resource_monitor {

enum class MetricKey {
    CpuUsage,
    MemoryUsage,
    CpuPackageTemperature,
    DiskUsedBytes,
    DiskTotalBytes,
    DiskReadBytesPerSecond,
    DiskWriteBytesPerSecond,
    NetworkReceiveBytesPerSecond,
    NetworkSendBytesPerSecond,
    GpuUsage,
    GpuDedicatedMemoryUsedBytes,
    GpuDedicatedMemoryTotalBytes
};

enum class Unit {
    Ratio,
    Celsius,
    Bytes,
    BytesPerSecond
};

enum class Availability {
    Available,
    WarmingUp,
    NotSupported,
    NotPresent,
    PermissionDenied,
    TemporarilyUnavailable,
    TimedOut,
    Stale,
    SamplingStopped
};

class MetricSample final {
public:
    using Timestamp = std::chrono::system_clock::time_point;

    static MetricSample available(
        MetricKey key,
        double value,
        Unit unit,
        std::string source,
        Timestamp timestamp
    );

    static MetricSample unavailable(
        MetricKey key,
        Unit unit,
        Availability availability,
        std::string source,
        Timestamp timestamp
    );

    [[nodiscard]] MetricKey key() const noexcept;
    [[nodiscard]] Unit unit() const noexcept;
    [[nodiscard]] Availability availability() const noexcept;
    [[nodiscard]] const std::optional<double>& value() const noexcept;
    [[nodiscard]] const std::string& source() const noexcept;
    [[nodiscard]] Timestamp timestamp() const noexcept;

private:
    friend struct MetricSampleTestAccess;

    MetricSample(
        MetricKey key,
        std::optional<double> value,
        Unit unit,
        Availability availability,
        std::string source,
        Timestamp timestamp
    );

    MetricKey key_;
    std::optional<double> value_;
    Unit unit_;
    Availability availability_;
    std::string source_;
    Timestamp timestamp_;
};

} // namespace resource_monitor

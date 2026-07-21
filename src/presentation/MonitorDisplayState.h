#pragma once

#include "domain/Snapshot.h"
#include "presentation/MetricFormatter.h"

#include <cstdint>

namespace resource_monitor {

struct MonitorDisplayState final {
    std::uint64_t sequence = 0;
    FormattedMetric cpuUsage;
    FormattedMetric memoryUsage;
    FormattedMetric cpuTemperature;
    FormattedMetric gpuUsage;
    FormattedMetric gpuDedicatedMemory;
    FormattedMetric gpuTemperature;
    FormattedMetric systemDiskCapacity;
    FormattedMetric diskReadRate;
    FormattedMetric diskWriteRate;
    FormattedMetric networkReceiveRate;
    FormattedMetric networkSendRate;

    [[nodiscard]] static MonitorDisplayState fromSnapshot(const Snapshot& snapshot);
    void markDynamicMetricsSamplingStopped();
};

} // namespace resource_monitor

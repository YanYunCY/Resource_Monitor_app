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

    [[nodiscard]] static MonitorDisplayState fromSnapshot(const Snapshot& snapshot);
};

} // namespace resource_monitor

#pragma once

#include "domain/MetricSample.h"

#include <string>

namespace resource_monitor {

struct FormattedMetric final {
    std::wstring valueText;
    std::wstring statusText;
};

class MetricFormatter final {
public:
    [[nodiscard]] static FormattedMetric formatCpuUsage(const MetricSample& sample);
    [[nodiscard]] static FormattedMetric formatMemoryUsage(const MetricSample& sample);
    [[nodiscard]] static FormattedMetric formatCpuTemperature(const MetricSample& sample);
    [[nodiscard]] static std::wstring availabilityText(Availability availability);
};

} // namespace resource_monitor

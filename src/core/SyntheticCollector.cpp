#include "core/SyntheticCollector.h"

#include <chrono>
#include <vector>

namespace resource_monitor {

Snapshot SyntheticCollector::collect()
{
    const auto timestamp = std::chrono::system_clock::now();
    const double usage = static_cast<double>(sequence_ % 11U) / 10.0;

    std::vector<MetricSample> metrics;
    metrics.reserve(2);
    metrics.push_back(MetricSample::available(
        MetricKey::CpuUsage,
        usage,
        Unit::Ratio,
        "synthetic",
        timestamp
    ));
    metrics.push_back(MetricSample::unavailable(
        MetricKey::CpuPackageTemperature,
        Unit::Celsius,
        Availability::NotSupported,
        "synthetic",
        timestamp
    ));

    return Snapshot(sequence_++, timestamp, std::move(metrics));
}

} // namespace resource_monitor

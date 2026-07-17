#include "presentation/MonitorDisplayState.h"

#include <algorithm>

namespace resource_monitor {
namespace {

const MetricSample* findMetric(const Snapshot& snapshot, MetricKey key) noexcept
{
    const auto& metrics = snapshot.metrics();
    const auto match = std::find_if(
        metrics.begin(),
        metrics.end(),
        [key](const MetricSample& sample) { return sample.key() == key; }
    );
    return match == metrics.end() ? nullptr : &*match;
}

FormattedMetric missingMetric()
{
    return {L"—", MetricFormatter::availabilityText(Availability::NotPresent)};
}

} // namespace

MonitorDisplayState MonitorDisplayState::fromSnapshot(const Snapshot& snapshot)
{
    MonitorDisplayState state;
    state.sequence = snapshot.sequence();

    const auto* usage = findMetric(snapshot, MetricKey::CpuUsage);
    state.cpuUsage = usage == nullptr
        ? missingMetric()
        : MetricFormatter::formatCpuUsage(*usage);

    const auto* memory = findMetric(snapshot, MetricKey::MemoryUsage);
    state.memoryUsage = memory == nullptr
        ? missingMetric()
        : MetricFormatter::formatMemoryUsage(*memory);

    const auto* temperature = findMetric(snapshot, MetricKey::CpuPackageTemperature);
    state.cpuTemperature = temperature == nullptr
        ? missingMetric()
        : MetricFormatter::formatCpuTemperature(*temperature);

    return state;
}

} // namespace resource_monitor

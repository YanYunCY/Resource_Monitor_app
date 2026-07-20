#include "presentation/MonitorDisplayState.h"

namespace resource_monitor {
namespace {

struct MetricLookup final {
    const MetricSample* sample = nullptr;
    bool duplicated = false;
};

MetricLookup findMetric(const Snapshot& snapshot, MetricKey key) noexcept
{
    MetricLookup result;
    for (const MetricSample& sample : snapshot.metrics()) {
        if (sample.key() != key) {
            continue;
        }
        if (result.sample != nullptr) {
            result.duplicated = true;
        } else {
            result.sample = &sample;
        }
    }
    return result;
}

FormattedMetric unavailableMetric(Availability availability)
{
    return {L"—", MetricFormatter::availabilityText(availability)};
}

FormattedMetric missingMetric()
{
    return unavailableMetric(Availability::NotPresent);
}

FormattedMetric formatRate(const Snapshot& snapshot, MetricKey key)
{
    const MetricLookup metric = findMetric(snapshot, key);
    if (metric.duplicated) {
        return unavailableMetric(Availability::TemporarilyUnavailable);
    }
    return metric.sample == nullptr
        ? missingMetric()
        : MetricFormatter::formatByteRate(*metric.sample);
}

} // namespace

MonitorDisplayState MonitorDisplayState::fromSnapshot(const Snapshot& snapshot)
{
    MonitorDisplayState state;
    state.sequence = snapshot.sequence();

    const MetricLookup usage = findMetric(snapshot, MetricKey::CpuUsage);
    state.cpuUsage = usage.duplicated
        ? unavailableMetric(Availability::TemporarilyUnavailable)
        : usage.sample == nullptr
        ? missingMetric()
        : MetricFormatter::formatCpuUsage(*usage.sample);

    const MetricLookup memory = findMetric(snapshot, MetricKey::MemoryUsage);
    state.memoryUsage = memory.duplicated
        ? unavailableMetric(Availability::TemporarilyUnavailable)
        : memory.sample == nullptr
        ? missingMetric()
        : MetricFormatter::formatMemoryUsage(*memory.sample);

    const MetricLookup temperature = findMetric(
        snapshot,
        MetricKey::CpuPackageTemperature
    );
    state.cpuTemperature = temperature.duplicated
        ? unavailableMetric(Availability::TemporarilyUnavailable)
        : temperature.sample == nullptr
        ? missingMetric()
        : MetricFormatter::formatCpuTemperature(*temperature.sample);

    const MetricLookup diskUsed = findMetric(snapshot, MetricKey::DiskUsedBytes);
    const MetricLookup diskTotal = findMetric(snapshot, MetricKey::DiskTotalBytes);
    state.systemDiskCapacity = diskUsed.duplicated || diskTotal.duplicated
        ? unavailableMetric(Availability::TemporarilyUnavailable)
        : diskUsed.sample == nullptr || diskTotal.sample == nullptr
        ? missingMetric()
        : MetricFormatter::formatDiskCapacity(*diskUsed.sample, *diskTotal.sample);

    state.diskReadRate = formatRate(snapshot, MetricKey::DiskReadBytesPerSecond);
    state.diskWriteRate = formatRate(snapshot, MetricKey::DiskWriteBytesPerSecond);
    state.networkReceiveRate = formatRate(
        snapshot,
        MetricKey::NetworkReceiveBytesPerSecond
    );
    state.networkSendRate = formatRate(snapshot, MetricKey::NetworkSendBytesPerSecond);

    return state;
}

void MonitorDisplayState::markDynamicMetricsSamplingStopped()
{
    cpuUsage = unavailableMetric(Availability::SamplingStopped);
    memoryUsage = unavailableMetric(Availability::SamplingStopped);
    systemDiskCapacity = unavailableMetric(Availability::SamplingStopped);
    diskReadRate = unavailableMetric(Availability::SamplingStopped);
    diskWriteRate = unavailableMetric(Availability::SamplingStopped);
    networkReceiveRate = unavailableMetric(Availability::SamplingStopped);
    networkSendRate = unavailableMetric(Availability::SamplingStopped);
    if (cpuTemperature.valueText.empty() && cpuTemperature.statusText.empty()) {
        cpuTemperature = unavailableMetric(Availability::NotSupported);
    }
}

} // namespace resource_monitor

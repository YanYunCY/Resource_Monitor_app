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

FormattedMetric unavailableGpuMetric(Availability availability)
{
    if (availability == Availability::NotPresent) {
        return {L"—", L"未检测到独立显卡"};
    }
    return unavailableMetric(availability);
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

    const MetricLookup gpuUsage = findMetric(snapshot, MetricKey::GpuUsage);
    state.gpuUsage = gpuUsage.duplicated
        ? unavailableMetric(Availability::TemporarilyUnavailable)
        : gpuUsage.sample == nullptr
        ? unavailableGpuMetric(Availability::NotPresent)
        : MetricFormatter::formatGpuUsage(*gpuUsage.sample);

    const MetricLookup gpuMemoryUsed = findMetric(
        snapshot,
        MetricKey::GpuDedicatedMemoryUsedBytes
    );
    const MetricLookup gpuMemoryTotal = findMetric(
        snapshot,
        MetricKey::GpuDedicatedMemoryTotalBytes
    );
    state.gpuDedicatedMemory = gpuMemoryUsed.duplicated || gpuMemoryTotal.duplicated
        ? unavailableMetric(Availability::TemporarilyUnavailable)
        : gpuMemoryUsed.sample == nullptr || gpuMemoryTotal.sample == nullptr
        ? unavailableGpuMetric(Availability::NotPresent)
        : MetricFormatter::formatGpuDedicatedMemory(
            *gpuMemoryUsed.sample,
            *gpuMemoryTotal.sample
        );
    state.gpuTemperature = unavailableMetric(Availability::NotSupported);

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
    gpuUsage = unavailableMetric(Availability::SamplingStopped);
    gpuDedicatedMemory = unavailableMetric(Availability::SamplingStopped);
    gpuTemperature = unavailableMetric(Availability::NotSupported);
    if (cpuTemperature.valueText.empty() && cpuTemperature.statusText.empty()) {
        cpuTemperature = unavailableMetric(Availability::NotSupported);
    }
}

} // namespace resource_monitor

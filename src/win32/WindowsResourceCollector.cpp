#include "win32/WindowsResourceCollector.h"

#include <windows.h>

#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace resource_monitor::win32 {
namespace {

constexpr const char* kMemorySource = "windows.global_memory_status_ex";

MetricSample memorySample(
    IMemoryStatusGateway& gateway,
    MetricSample::Timestamp timestamp
)
{
    MemoryStatus status{};
    if (gateway.read(status)
        && status.totalPhysical != 0
        && status.availablePhysical <= status.totalPhysical) {
        const std::uint64_t usedPhysical = status.totalPhysical - status.availablePhysical;
        const double ratio = static_cast<double>(usedPhysical)
            / static_cast<double>(status.totalPhysical);
        return MetricSample::available(
            MetricKey::MemoryUsage,
            ratio,
            Unit::Ratio,
            kMemorySource,
            timestamp
        );
    }

    return MetricSample::unavailable(
        MetricKey::MemoryUsage,
        Unit::Ratio,
        Availability::TemporarilyUnavailable,
        kMemorySource,
        timestamp
    );
}

} // namespace

bool GlobalMemoryStatusGateway::read(MemoryStatus& status) noexcept
{
    MEMORYSTATUSEX nativeStatus{};
    nativeStatus.dwLength = sizeof(nativeStatus);
    if (GlobalMemoryStatusEx(&nativeStatus) == FALSE) {
        return false;
    }

    status = {
        nativeStatus.ullTotalPhys,
        nativeStatus.ullAvailPhys,
    };
    return true;
}

WindowsResourceCollector::WindowsResourceCollector(
    std::unique_ptr<ISystemTimesGateway> systemTimesGateway,
    std::unique_ptr<IMemoryStatusGateway> memoryStatusGateway,
    std::unique_ptr<IDiskMetricProvider> diskMetricProvider,
    std::unique_ptr<INetworkMetricProvider> networkMetricProvider,
    std::unique_ptr<IGpuMetricProvider> gpuMetricProvider
)
    : cpuCollector_(std::move(systemTimesGateway)),
      memoryStatusGateway_(std::move(memoryStatusGateway)),
      diskMetricProvider_(std::move(diskMetricProvider)),
      networkMetricProvider_(std::move(networkMetricProvider)),
      gpuMetricProvider_(std::move(gpuMetricProvider))
{
    if (!memoryStatusGateway_ || !diskMetricProvider_ || !networkMetricProvider_
        || !gpuMetricProvider_) {
        throw std::invalid_argument("WindowsResourceCollector requires all metric providers");
    }
}

Snapshot WindowsResourceCollector::collect()
{
    const Snapshot cpuSnapshot = cpuCollector_.collect();
    DiskMetricBatch disk = diskMetricProvider_->collect(cpuSnapshot.timestamp());
    NetworkMetricBatch network = networkMetricProvider_->collect(cpuSnapshot.timestamp());
    GpuMetricBatch gpu = gpuMetricProvider_->collect(cpuSnapshot.timestamp());
    std::vector<MetricSample> metrics;
    metrics.reserve(12U);
    metrics.insert(
        metrics.end(),
        cpuSnapshot.metrics().begin(),
        cpuSnapshot.metrics().end()
    );
    metrics.push_back(memorySample(*memoryStatusGateway_, cpuSnapshot.timestamp()));
    metrics.insert(
        metrics.end(),
        std::make_move_iterator(disk.samples.begin()),
        std::make_move_iterator(disk.samples.end())
    );
    metrics.push_back(std::move(network.receive));
    metrics.push_back(std::move(network.send));
    metrics.push_back(std::move(gpu.usage));
    metrics.push_back(std::move(gpu.dedicatedMemoryUsed));
    metrics.push_back(std::move(gpu.dedicatedMemoryTotal));
    return Snapshot(cpuSnapshot.sequence(), cpuSnapshot.timestamp(), std::move(metrics));
}

} // namespace resource_monitor::win32

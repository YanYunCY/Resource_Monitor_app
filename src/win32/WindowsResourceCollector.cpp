#include "win32/WindowsResourceCollector.h"

#include <windows.h>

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
    std::unique_ptr<IMemoryStatusGateway> memoryStatusGateway
)
    : cpuCollector_(std::move(systemTimesGateway)),
      memoryStatusGateway_(std::move(memoryStatusGateway))
{
    if (!memoryStatusGateway_) {
        throw std::invalid_argument("WindowsResourceCollector requires a memory-status gateway");
    }
}

Snapshot WindowsResourceCollector::collect()
{
    const Snapshot cpuSnapshot = cpuCollector_.collect();
    std::vector<MetricSample> metrics;
    metrics.reserve(cpuSnapshot.metrics().size() + 1U);
    metrics.insert(
        metrics.end(),
        cpuSnapshot.metrics().begin(),
        cpuSnapshot.metrics().end()
    );
    metrics.push_back(memorySample(*memoryStatusGateway_, cpuSnapshot.timestamp()));
    return Snapshot(cpuSnapshot.sequence(), cpuSnapshot.timestamp(), std::move(metrics));
}

} // namespace resource_monitor::win32

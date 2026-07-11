#include "domain/Snapshot.h"

#include <utility>

namespace resource_monitor {

Snapshot::Snapshot(
    std::uint64_t sequence,
    Timestamp timestamp,
    std::vector<MetricSample> metrics
)
    : sequence_(sequence),
      timestamp_(timestamp),
      metrics_(std::move(metrics))
{
}

std::uint64_t Snapshot::sequence() const noexcept
{
    return sequence_;
}

Snapshot::Timestamp Snapshot::timestamp() const noexcept
{
    return timestamp_;
}

const std::vector<MetricSample>& Snapshot::metrics() const noexcept
{
    return metrics_;
}

} // namespace resource_monitor

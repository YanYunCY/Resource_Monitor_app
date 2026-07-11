#pragma once

#include "domain/MetricSample.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace resource_monitor {

class Snapshot final {
public:
    using Timestamp = std::chrono::system_clock::time_point;

    Snapshot(std::uint64_t sequence, Timestamp timestamp, std::vector<MetricSample> metrics);

    [[nodiscard]] std::uint64_t sequence() const noexcept;
    [[nodiscard]] Timestamp timestamp() const noexcept;
    [[nodiscard]] const std::vector<MetricSample>& metrics() const noexcept;

private:
    std::uint64_t sequence_;
    Timestamp timestamp_;
    std::vector<MetricSample> metrics_;
};

} // namespace resource_monitor

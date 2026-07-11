#pragma once

#include "core/ICollector.h"

#include <cstdint>

namespace resource_monitor {

class SyntheticCollector final : public ICollector {
public:
    [[nodiscard]] Snapshot collect() override;

private:
    std::uint64_t sequence_ = 0;
};

} // namespace resource_monitor

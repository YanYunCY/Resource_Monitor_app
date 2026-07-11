#pragma once

#include "domain/Snapshot.h"

namespace resource_monitor {

class ICollector {
public:
    virtual ~ICollector() = default;
    [[nodiscard]] virtual Snapshot collect() = 0;
};

} // namespace resource_monitor

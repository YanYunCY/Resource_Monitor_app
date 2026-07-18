#pragma once

#include <cstdint>

namespace resource_monitor::win32 {

enum class NativeMetricCategory {
    Success,
    WarmingUp,
    NotPresent,
    NotSupported,
    PermissionDenied,
    TemporaryFailure
};

struct NativeMetricStatus final {
    NativeMetricCategory category = NativeMetricCategory::TemporaryFailure;
    std::uint32_t nativeCode = 0;
};

} // namespace resource_monitor::win32

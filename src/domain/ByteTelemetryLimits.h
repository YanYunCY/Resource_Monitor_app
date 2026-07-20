#pragma once

#include <cstdint>
#include <limits>

namespace resource_monitor {

inline constexpr double kKibibyte = 1024.0;
inline constexpr double kMebibyte = kKibibyte * 1024.0;
inline constexpr double kGibibyte = kMebibyte * 1024.0;
inline constexpr double kTebibyte = kGibibyte * 1024.0;
inline constexpr double kPebibyte = kTebibyte * 1024.0;
inline constexpr double kExbibyte = kPebibyte * 1024.0;
inline constexpr double kMaximumByteValue = static_cast<double>(
    (std::numeric_limits<std::uint64_t>::max)()
);
inline constexpr double kMaximumByteRate = 9999.9 * kGibibyte;

} // namespace resource_monitor

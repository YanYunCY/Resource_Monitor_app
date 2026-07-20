#include "win32/WindowsCpuCollector.h"

#include <windows.h>

#include <chrono>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace resource_monitor::win32 {
namespace {

constexpr const char* kCpuSource = "windows.get_system_times";
constexpr const char* kTemperatureSource = "windows";

std::uint64_t fileTimeValue(const FILETIME& time) noexcept
{
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32U)
        | static_cast<std::uint64_t>(time.dwLowDateTime);
}

std::optional<double> usageRatio(
    const SystemTimes& baseline,
    const SystemTimes& current
) noexcept
{
    if (current.idle < baseline.idle
        || current.kernel < baseline.kernel
        || current.user < baseline.user) {
        return std::nullopt;
    }

    const std::uint64_t idleDelta = current.idle - baseline.idle;
    const std::uint64_t kernelDelta = current.kernel - baseline.kernel;
    const std::uint64_t userDelta = current.user - baseline.user;
    if (kernelDelta > (std::numeric_limits<std::uint64_t>::max)() - userDelta) {
        return std::nullopt;
    }

    const std::uint64_t totalDelta = kernelDelta + userDelta;
    if (totalDelta == 0 || idleDelta > totalDelta) {
        return std::nullopt;
    }

    const std::uint64_t busyDelta = totalDelta - idleDelta;
    return static_cast<double>(busyDelta) / static_cast<double>(totalDelta);
}

} // namespace

bool GetSystemTimesGateway::read(SystemTimes& times) noexcept
{
    FILETIME idle{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetSystemTimes(&idle, &kernel, &user) == FALSE) {
        return false;
    }

    times = {
        fileTimeValue(idle),
        fileTimeValue(kernel),
        fileTimeValue(user),
    };
    return true;
}

WindowsCpuCollector::WindowsCpuCollector(std::unique_ptr<ISystemTimesGateway> gateway)
    : gateway_(std::move(gateway))
{
    if (!gateway_) {
        throw std::invalid_argument("WindowsCpuCollector requires a system-times gateway");
    }
}

Snapshot WindowsCpuCollector::collect()
{
    const auto timestamp = std::chrono::system_clock::now();
    SystemTimes current{};
    Availability availability = Availability::TemporarilyUnavailable;
    std::optional<double> usage;

    if (!gateway_->read(current)) {
        baseline_.reset();
    } else if (!baseline_) {
        baseline_ = current;
        availability = Availability::WarmingUp;
    } else {
        usage = usageRatio(*baseline_, current);
        if (usage) {
            baseline_ = current;
            availability = Availability::Available;
        } else {
            baseline_.reset();
        }
    }

    std::vector<MetricSample> metrics;
    metrics.reserve(2);
    if (usage) {
        metrics.push_back(MetricSample::available(
            MetricKey::CpuUsage,
            *usage,
            Unit::Ratio,
            kCpuSource,
            timestamp
        ));
    } else {
        metrics.push_back(MetricSample::unavailable(
            MetricKey::CpuUsage,
            Unit::Ratio,
            availability,
            kCpuSource,
            timestamp
        ));
    }
    metrics.push_back(MetricSample::unavailable(
        MetricKey::CpuPackageTemperature,
        Unit::Celsius,
        Availability::NotSupported,
        kTemperatureSource,
        timestamp
    ));

    return Snapshot(sequence_++, timestamp, std::move(metrics));
}

} // namespace resource_monitor::win32

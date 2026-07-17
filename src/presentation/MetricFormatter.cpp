#include "presentation/MetricFormatter.h"

#include <cmath>
#include <stdexcept>
#include <string>

namespace resource_monitor {
namespace {

FormattedMetric unavailableMetric(Availability availability)
{
    return {L"—", MetricFormatter::availabilityText(availability)};
}

const double& availableValue(const MetricSample& sample)
{
    if (!sample.value().has_value()) {
        throw std::logic_error("available metric must carry a value");
    }
    return *sample.value();
}

FormattedMetric formatRatio(const MetricSample& sample)
{
    if (sample.availability() != Availability::Available) {
        return unavailableMetric(sample.availability());
    }

    const auto percent = std::lround(availableValue(sample) * 100.0);
    return {std::to_wstring(percent) + L"%", L""};
}

} // namespace

FormattedMetric MetricFormatter::formatCpuUsage(const MetricSample& sample)
{
    return formatRatio(sample);
}

FormattedMetric MetricFormatter::formatMemoryUsage(const MetricSample& sample)
{
    return formatRatio(sample);
}

FormattedMetric MetricFormatter::formatCpuTemperature(const MetricSample& sample)
{
    if (sample.availability() != Availability::Available) {
        return unavailableMetric(sample.availability());
    }

    const auto degrees = std::lround(availableValue(sample));
    return {std::to_wstring(degrees) + L" °C", L""};
}

std::wstring MetricFormatter::availabilityText(Availability availability)
{
    switch (availability) {
    case Availability::Available:
        return L"";
    case Availability::WarmingUp:
        return L"正在准备";
    case Availability::NotSupported:
        return L"不支持";
    case Availability::NotPresent:
        return L"未检测到";
    case Availability::PermissionDenied:
        return L"权限不足";
    case Availability::TemporarilyUnavailable:
        return L"暂时不可用";
    case Availability::TimedOut:
        return L"超时";
    case Availability::Stale:
        return L"数据已过期";
    }

    throw std::invalid_argument("unknown availability");
}

} // namespace resource_monitor

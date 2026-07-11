#include "domain/MetricSample.h"

#include <stdexcept>
#include <utility>

namespace resource_monitor {

MetricSample MetricSample::available(
    MetricKey key,
    double value,
    Unit unit,
    std::string source,
    Timestamp timestamp
)
{
    return MetricSample(key, value, unit, Availability::Available, std::move(source), timestamp);
}

MetricSample MetricSample::unavailable(
    MetricKey key,
    Unit unit,
    Availability availability,
    std::string source,
    Timestamp timestamp
)
{
    if (availability == Availability::Available) {
        throw std::invalid_argument("unavailable metrics cannot use Availability::Available");
    }

    return MetricSample(key, std::nullopt, unit, availability, std::move(source), timestamp);
}

MetricSample::MetricSample(
    MetricKey key,
    std::optional<double> value,
    Unit unit,
    Availability availability,
    std::string source,
    Timestamp timestamp
)
    : key_(key),
      value_(value),
      unit_(unit),
      availability_(availability),
      source_(std::move(source)),
      timestamp_(timestamp)
{
}

MetricKey MetricSample::key() const noexcept
{
    return key_;
}

Unit MetricSample::unit() const noexcept
{
    return unit_;
}

Availability MetricSample::availability() const noexcept
{
    return availability_;
}

const std::optional<double>& MetricSample::value() const noexcept
{
    return value_;
}

const std::string& MetricSample::source() const noexcept
{
    return source_;
}

MetricSample::Timestamp MetricSample::timestamp() const noexcept
{
    return timestamp_;
}

} // namespace resource_monitor

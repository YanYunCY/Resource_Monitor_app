#include "domain/MetricSample.h"
#include "TestSupport.h"

#include <chrono>
#include <stdexcept>

int main()
{
    using namespace resource_monitor;

    const auto timestamp = std::chrono::system_clock::time_point{};
    const auto zero = MetricSample::available(
        MetricKey::CpuUsage,
        0.0,
        Unit::Ratio,
        "synthetic",
        timestamp
    );

    test::require(zero.availability() == Availability::Available,
                  "a real zero must remain available");
    test::require(zero.value().has_value(),
                  "an available metric must carry a value");
    test::require(*zero.value() == 0.0,
                  "a real zero must not be converted to missing");

    const auto missing = MetricSample::unavailable(
        MetricKey::CpuPackageTemperature,
        Unit::Celsius,
        Availability::NotSupported,
        "synthetic",
        timestamp
    );

    test::require(!missing.value().has_value(),
                  "an unavailable metric must never carry a numeric value");
    test::require(missing.availability() == Availability::NotSupported,
                  "the reason for missing data must be preserved");

    bool rejectedAvailableAsUnavailable = false;
    try {
        static_cast<void>(MetricSample::unavailable(
            MetricKey::CpuUsage,
            Unit::Ratio,
            Availability::Available,
            "synthetic",
            timestamp
        ));
    } catch (const std::invalid_argument&) {
        rejectedAvailableAsUnavailable = true;
    }

    test::require(rejectedAvailableAsUnavailable,
                  "the unavailable factory must reject Availability::Available");

    return EXIT_SUCCESS;
}

#include "domain/MetricSample.h"
#include "TestSupport.h"

#include <array>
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

    constexpr std::array byteMetricKeys{
        MetricKey::DiskUsedBytes,
        MetricKey::DiskTotalBytes,
        MetricKey::DiskReadBytesPerSecond,
        MetricKey::DiskWriteBytesPerSecond,
        MetricKey::NetworkReceiveBytesPerSecond,
        MetricKey::NetworkSendBytesPerSecond,
    };
    for (std::size_t index = 0; index < byteMetricKeys.size(); ++index) {
        const Unit unit = index < 2U ? Unit::Bytes : Unit::BytesPerSecond;
        const auto sample = MetricSample::available(
            byteMetricKeys[index],
            static_cast<double>(index),
            unit,
            "test",
            timestamp
        );
        test::require(sample.key() == byteMetricKeys[index],
                      "every disk/network metric key must round-trip");
        test::require(sample.unit() == unit,
                      "byte capacity and rate units must remain distinct");
    }

    constexpr std::array gpuMetricKeys{
        MetricKey::GpuUsage,
        MetricKey::GpuDedicatedMemoryUsedBytes,
        MetricKey::GpuDedicatedMemoryTotalBytes,
    };
    constexpr std::array gpuMetricUnits{
        Unit::Ratio,
        Unit::Bytes,
        Unit::Bytes,
    };
    for (std::size_t index = 0; index < gpuMetricKeys.size(); ++index) {
        const auto sample = MetricSample::available(
            gpuMetricKeys[index],
            static_cast<double>(index),
            gpuMetricUnits[index],
            "test",
            timestamp
        );
        test::require(sample.key() == gpuMetricKeys[index],
                      "every GPU metric key must round-trip");
        test::require(sample.unit() == gpuMetricUnits[index],
                      "GPU usage and dedicated memory units must remain distinct");
    }

    return EXIT_SUCCESS;
}

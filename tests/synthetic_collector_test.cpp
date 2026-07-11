#include "core/SyntheticCollector.h"
#include "TestSupport.h"

#include <algorithm>

int main()
{
    using namespace resource_monitor;

    SyntheticCollector collector;
    const Snapshot snapshot = collector.collect();

    const auto cpuUsage = std::ranges::find_if(snapshot.metrics(), [](const MetricSample& sample) {
        return sample.key() == MetricKey::CpuUsage;
    });
    const auto cpuTemperature = std::ranges::find_if(snapshot.metrics(), [](const MetricSample& sample) {
        return sample.key() == MetricKey::CpuPackageTemperature;
    });

    test::require(cpuUsage != snapshot.metrics().end(),
                  "the synthetic snapshot must contain CPU usage");
    test::require(cpuUsage->availability() == Availability::Available,
                  "synthetic CPU usage must be available");
    test::require(cpuUsage->value().has_value(),
                  "available synthetic CPU usage must contain a value");

    test::require(cpuTemperature != snapshot.metrics().end(),
                  "the synthetic snapshot must expose CPU temperature capability");
    test::require(cpuTemperature->availability() == Availability::NotSupported,
                  "unsupported synthetic temperature must be explicit");
    test::require(!cpuTemperature->value().has_value(),
                  "unsupported temperature must not be represented by zero");

    return EXIT_SUCCESS;
}

#include "presentation/MonitorDisplayState.h"
#include "TestSupport.h"

#include <cstdlib>
#include <utility>
#include <vector>

namespace {

using namespace resource_monitor;

MetricSample availableUsage(double value)
{
    return MetricSample::available(
        MetricKey::CpuUsage,
        value,
        Unit::Ratio,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample unavailableTemperature(Availability availability)
{
    return MetricSample::unavailable(
        MetricKey::CpuPackageTemperature,
        Unit::Celsius,
        availability,
        "test",
        MetricSample::Timestamp{}
    );
}

MetricSample availableMemory(double value)
{
    return MetricSample::available(
        MetricKey::MemoryUsage,
        value,
        Unit::Ratio,
        "test",
        MetricSample::Timestamp{}
    );
}

Snapshot makeSnapshot(std::uint64_t sequence, std::vector<MetricSample> metrics)
{
    return Snapshot(sequence, Snapshot::Timestamp{}, std::move(metrics));
}

} // namespace

int main()
{
    using resource_monitor::MonitorDisplayState;

    const auto reversed = makeSnapshot(
        42,
        {
            unavailableTemperature(Availability::NotSupported),
            availableMemory(0.625),
            availableUsage(0.42),
        }
    );
    const auto state = MonitorDisplayState::fromSnapshot(reversed);

    test::require(state.sequence == 42, "display state must preserve snapshot sequence");
    test::require(state.cpuUsage.valueText == L"42%",
                  "CPU usage must be found by MetricKey instead of vector position");
    test::require(state.memoryUsage.valueText == L"63%",
                  "memory usage must be found by MetricKey instead of vector position");
    test::require(state.cpuTemperature.valueText == L"—",
                  "CPU temperature must be found by MetricKey instead of vector position");
    test::require(state.cpuTemperature.statusText == L"不支持",
                  "temperature unavailability reason must be preserved");

    const auto missingTemperature = MonitorDisplayState::fromSnapshot(
        makeSnapshot(43, {availableUsage(0.0), availableMemory(0.5)})
    );
    test::require(missingTemperature.cpuUsage.valueText == L"0%",
                  "an available zero must remain visible as zero");
    test::require(missingTemperature.cpuTemperature.valueText == L"—",
                  "a completely missing metric must render as unavailable");
    test::require(missingTemperature.cpuTemperature.statusText
                      == L"未检测到",
                  "a completely missing metric must be equivalent to NotPresent");

    const auto missingUsage = MonitorDisplayState::fromSnapshot(
        makeSnapshot(44, {unavailableTemperature(Availability::TimedOut), availableMemory(0.5)})
    );
    test::require(missingUsage.cpuUsage.valueText == L"—",
                  "missing CPU usage must not fabricate zero");
    test::require(missingUsage.cpuUsage.statusText == L"未检测到",
                  "missing CPU usage must be equivalent to NotPresent");

    const auto missingMemory = MonitorDisplayState::fromSnapshot(
        makeSnapshot(45, {availableUsage(0.25), unavailableTemperature(Availability::NotSupported)})
    );
    test::require(missingMemory.memoryUsage.valueText == L"—",
                  "missing memory usage must not fabricate zero");
    test::require(missingMemory.memoryUsage.statusText == L"未检测到",
                  "missing memory usage must be equivalent to NotPresent");

    return EXIT_SUCCESS;
}

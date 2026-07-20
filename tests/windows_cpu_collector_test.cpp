#include "win32/WindowsCpuCollector.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {

using resource_monitor::Availability;
using resource_monitor::MetricKey;
using resource_monitor::MetricSample;
using resource_monitor::Snapshot;
using resource_monitor::Unit;
using resource_monitor::win32::ISystemTimesGateway;
using resource_monitor::win32::SystemTimes;
using resource_monitor::win32::WindowsCpuCollector;

struct ReadResult final {
    bool success;
    SystemTimes times;
};

class ScriptedSystemTimesGateway final : public ISystemTimesGateway {
public:
    explicit ScriptedSystemTimesGateway(std::vector<ReadResult> results)
        : results_(std::move(results))
    {
    }

    bool read(SystemTimes& times) noexcept override
    {
        if (next_ >= results_.size()) {
            return false;
        }
        const ReadResult& result = results_[next_++];
        times = result.times;
        return result.success;
    }

private:
    std::vector<ReadResult> results_;
    std::size_t next_ = 0;
};

const MetricSample& metric(const Snapshot& snapshot, MetricKey key)
{
    const auto found = std::ranges::find_if(snapshot.metrics(), [key](const MetricSample& sample) {
        return sample.key() == key;
    });
    test::require(found != snapshot.metrics().end(), "snapshot must contain the requested metric");
    return *found;
}

void requireCpuState(const Snapshot& snapshot, Availability availability)
{
    const MetricSample& cpu = metric(snapshot, MetricKey::CpuUsage);
    test::require(cpu.availability() == availability, "CPU availability must match");
    test::require(cpu.unit() == Unit::Ratio, "CPU usage must use ratio units");
    test::require(cpu.source() == "windows.get_system_times", "CPU source must remain stable");
    test::require(cpu.timestamp() == snapshot.timestamp(), "CPU timestamp must match its snapshot");
    test::require(cpu.value().has_value() == (availability == Availability::Available),
                  "only available CPU usage may contain a value");

    const MetricSample& temperature = metric(snapshot, MetricKey::CpuPackageTemperature);
    test::require(temperature.availability() == Availability::NotSupported,
                  "CPU temperature must remain explicitly unsupported");
    test::require(temperature.unit() == Unit::Celsius,
                  "CPU temperature must use Celsius units");
    test::require(temperature.source() == "windows",
                  "CPU temperature source must remain stable");
    test::require(!temperature.value().has_value(),
                  "unsupported CPU temperature must not contain a value");
    test::require(temperature.timestamp() == snapshot.timestamp(),
                  "temperature timestamp must match its snapshot");
}

WindowsCpuCollector collectorFor(std::vector<ReadResult> results)
{
    return WindowsCpuCollector(
        std::make_unique<ScriptedSystemTimesGateway>(std::move(results))
    );
}

void requireNear(double actual, double expected)
{
    test::require(std::abs(actual - expected) < 1e-12, "CPU ratio must match expected value");
}

void testWarmingUpAndCalculation()
{
    auto collector = collectorFor({
        {true, {100, 200, 300}},
        {true, {130, 250, 350}},
        {true, {170, 310, 390}},
    });

    const Snapshot warming = collector.collect();
    test::require(warming.sequence() == 0, "first snapshot sequence must be zero");
    requireCpuState(warming, Availability::WarmingUp);

    const Snapshot available = collector.collect();
    test::require(available.sequence() == 1, "second snapshot sequence must be one");
    requireCpuState(available, Availability::Available);
    requireNear(*metric(available, MetricKey::CpuUsage).value(), 0.7);

    const Snapshot next = collector.collect();
    test::require(next.sequence() == 2, "third snapshot sequence must be two");
    requireCpuState(next, Availability::Available);
    requireNear(*metric(next, MetricKey::CpuUsage).value(), 0.6);
}

void testInitialFailureUsesGatewayStatus()
{
    auto collector = collectorFor({
        {false, {100, 200, 300}},
        {true, {200, 400, 500}},
        {true, {220, 450, 550}},
    });

    requireCpuState(collector.collect(), Availability::TemporarilyUnavailable);
    requireCpuState(collector.collect(), Availability::WarmingUp);
    requireCpuState(collector.collect(), Availability::Available);
}

void testAvailableZeroAndFullUsage()
{
    auto idleCollector = collectorFor({
        {true, {100, 200, 300}},
        {true, {150, 250, 300}},
    });
    (void)idleCollector.collect();
    const Snapshot idle = idleCollector.collect();
    requireCpuState(idle, Availability::Available);
    requireNear(*metric(idle, MetricKey::CpuUsage).value(), 0.0);

    auto busyCollector = collectorFor({
        {true, {100, 200, 300}},
        {true, {100, 250, 350}},
    });
    (void)busyCollector.collect();
    const Snapshot busy = busyCollector.collect();
    requireCpuState(busy, Availability::Available);
    requireNear(*metric(busy, MetricKey::CpuUsage).value(), 1.0);
}

void testFailureRecoveryAndSequence()
{
    auto collector = collectorFor({
        {true, {100, 200, 300}},
        {true, {130, 250, 350}},
        {false, {160, 300, 400}},
        {true, {200, 400, 500}},
        {true, {220, 450, 550}},
    });

    const Availability expected[] = {
        Availability::WarmingUp,
        Availability::Available,
        Availability::TemporarilyUnavailable,
        Availability::WarmingUp,
        Availability::Available,
    };
    for (std::uint64_t sequence = 0; sequence < std::size(expected); ++sequence) {
        const Snapshot snapshot = collector.collect();
        test::require(snapshot.sequence() == sequence,
                      "every collection attempt must consume one sequence number");
        requireCpuState(snapshot, expected[sequence]);
    }
}

void requireInvalidIntervalResets(SystemTimes baseline, SystemTimes invalid)
{
    auto collector = collectorFor({
        {true, baseline},
        {true, invalid},
        {true, {500, 600, 700}},
        {true, {510, 620, 730}},
    });

    requireCpuState(collector.collect(), Availability::WarmingUp);
    requireCpuState(collector.collect(), Availability::TemporarilyUnavailable);
    requireCpuState(collector.collect(), Availability::WarmingUp);
    requireCpuState(collector.collect(), Availability::Available);
}

void testInvalidIntervalsResetBaseline()
{
    requireInvalidIntervalResets({100, 200, 300}, {99, 250, 350});
    requireInvalidIntervalResets({100, 200, 300}, {120, 199, 350});
    requireInvalidIntervalResets({100, 200, 300}, {120, 250, 299});
    requireInvalidIntervalResets({100, 200, 300}, {100, 200, 300});
    requireInvalidIntervalResets({100, 200, 300}, {180, 240, 330});
}

void testDeltaAdditionOverflowResetsBaseline()
{
    constexpr std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    auto collector = collectorFor({
        {true, {0, 0, 0}},
        {true, {0, max, 1}},
        {true, {10, 20, 30}},
        {true, {20, 40, 60}},
    });

    requireCpuState(collector.collect(), Availability::WarmingUp);
    requireCpuState(collector.collect(), Availability::TemporarilyUnavailable);
    requireCpuState(collector.collect(), Availability::WarmingUp);
    requireCpuState(collector.collect(), Availability::Available);
}

} // namespace

int main()
{
    testWarmingUpAndCalculation();
    testInitialFailureUsesGatewayStatus();
    testAvailableZeroAndFullUsage();
    testFailureRecoveryAndSequence();
    testInvalidIntervalsResetBaseline();
    testDeltaAdditionOverflowResetsBaseline();
    return EXIT_SUCCESS;
}

#include "win32/WindowsResourceCollector.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {

using namespace resource_monitor;
using namespace resource_monitor::win32;

struct CpuReadResult final {
    bool success;
    SystemTimes times;
};

class ScriptedSystemTimesGateway final : public ISystemTimesGateway {
public:
    explicit ScriptedSystemTimesGateway(std::vector<CpuReadResult> results)
        : results_(std::move(results))
    {
    }

    bool read(SystemTimes& times) noexcept override
    {
        if (next_ >= results_.size()) {
            return false;
        }
        const CpuReadResult& result = results_[next_++];
        times = result.times;
        return result.success;
    }

private:
    std::vector<CpuReadResult> results_;
    std::size_t next_ = 0;
};

struct MemoryReadResult final {
    bool success;
    MemoryStatus status;
};

class ScriptedMemoryStatusGateway final : public IMemoryStatusGateway {
public:
    explicit ScriptedMemoryStatusGateway(std::vector<MemoryReadResult> results)
        : results_(std::move(results))
    {
    }

    bool read(MemoryStatus& status) noexcept override
    {
        if (next_ >= results_.size()) {
            return false;
        }
        const MemoryReadResult& result = results_[next_++];
        status = result.status;
        return result.success;
    }

private:
    std::vector<MemoryReadResult> results_;
    std::size_t next_ = 0;
};

const MetricSample& metric(const Snapshot& snapshot, MetricKey key)
{
    const auto found = std::ranges::find_if(snapshot.metrics(), [key](const MetricSample& sample) {
        return sample.key() == key;
    });
    test::require(found != snapshot.metrics().end(), "snapshot must contain requested metric");
    return *found;
}

WindowsResourceCollector collectorFor(
    std::vector<CpuReadResult> cpuResults,
    std::vector<MemoryReadResult> memoryResults
)
{
    return WindowsResourceCollector(
        std::make_unique<ScriptedSystemTimesGateway>(std::move(cpuResults)),
        std::make_unique<ScriptedMemoryStatusGateway>(std::move(memoryResults))
    );
}

void requireNear(double actual, double expected)
{
    test::require(std::abs(actual - expected) < 1e-12,
                  "memory ratio must match expected value");
}

void requireMemory(
    const Snapshot& snapshot,
    Availability availability,
    std::optional<double> expected = std::nullopt
)
{
    const MetricSample& memory = metric(snapshot, MetricKey::MemoryUsage);
    test::require(memory.availability() == availability,
                  "memory availability must match");
    test::require(memory.unit() == Unit::Ratio,
                  "memory usage must use ratio units");
    test::require(memory.source() == "windows.global_memory_status_ex",
                  "memory source must remain stable");
    test::require(memory.timestamp() == snapshot.timestamp(),
                  "memory timestamp must match its snapshot");
    test::require(memory.value().has_value() == expected.has_value(),
                  "only available memory usage may contain a value");
    if (expected) {
        requireNear(*memory.value(), *expected);
    }
}

void testMemoryRatiosAndSnapshotContract()
{
    auto collector = collectorFor(
        {
            {true, {100, 200, 300}},
            {true, {130, 250, 350}},
            {true, {170, 310, 390}},
        },
        {
            {true, {1000, 1000}},
            {true, {1000, 250}},
            {true, {1000, 0}},
        }
    );

    for (std::uint64_t sequence = 0; sequence < 3; ++sequence) {
        const Snapshot snapshot = collector.collect();
        test::require(snapshot.sequence() == sequence,
                      "resource collector must preserve CPU snapshot sequence");
        requireMemory(snapshot, Availability::Available,
                      sequence == 0 ? 0.0 : (sequence == 1 ? 0.75 : 1.0));
    }
}

void testMemoryFailuresDoNotDisturbCpu()
{
    auto collector = collectorFor(
        {
            {true, {100, 200, 300}},
            {true, {130, 250, 350}},
            {true, {170, 310, 390}},
            {true, {200, 350, 450}},
        },
        {
            {false, {1000, 250}},
            {true, {0, 0}},
            {true, {100, 101}},
            {true, {100, 50}},
        }
    );

    for (int attempt = 0; attempt < 4; ++attempt) {
        const Snapshot snapshot = collector.collect();
        const MetricSample& cpu = metric(snapshot, MetricKey::CpuUsage);
        test::require(cpu.availability() == (attempt == 0
                          ? Availability::WarmingUp
                          : Availability::Available),
                      "memory failures must not reset CPU baseline state");
        requireMemory(
            snapshot,
            attempt == 3 ? Availability::Available : Availability::TemporarilyUnavailable,
            attempt == 3 ? std::optional<double>(0.5) : std::nullopt
        );
    }
}

void testCpuFailureDoesNotSuppressMemory()
{
    auto collector = collectorFor(
        {
            {false, {100, 200, 300}},
            {true, {200, 400, 500}},
            {true, {220, 450, 550}},
        },
        {
            {true, {100, 75}},
            {true, {100, 50}},
            {true, {100, 25}},
        }
    );

    const Availability cpuStates[] = {
        Availability::TemporarilyUnavailable,
        Availability::WarmingUp,
        Availability::Available,
    };
    for (int attempt = 0; attempt < 3; ++attempt) {
        const Snapshot snapshot = collector.collect();
        test::require(metric(snapshot, MetricKey::CpuUsage).availability() == cpuStates[attempt],
                      "CPU state must retain its independent failure recovery");
        requireMemory(snapshot, Availability::Available, 0.25 * (attempt + 1));
    }
}

} // namespace

int main()
{
    testMemoryRatiosAndSnapshotContract();
    testMemoryFailuresDoNotDisturbCpu();
    testCpuFailureDoesNotSuppressMemory();
    return EXIT_SUCCESS;
}

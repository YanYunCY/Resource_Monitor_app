#include "win32/WindowsResourceCollector.h"
#include "win32/WindowsDiskMetricProvider.h"
#include "win32/WindowsGpuMetricProvider.h"
#include "win32/WindowsNetworkMetricProvider.h"
#include "TestSupport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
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

struct DiskProviderResult final {
    Availability capacityAvailability = Availability::Available;
    Availability rateAvailability = Availability::Available;
    double usedBytes = 600.0;
    double totalBytes = 1000.0;
    double readRate = 10.0;
    double writeRate = 20.0;
};

struct NetworkProviderResult final {
    Availability availability = Availability::Available;
    double receiveRate = 30.0;
    double sendRate = 40.0;
};

struct GpuProviderResult final {
    Availability inventoryAvailability = Availability::Available;
    Availability usageAvailability = Availability::Available;
    Availability usedAvailability = Availability::Available;
    Availability totalAvailability = Availability::Available;
    double usage = 0.5;
    double usedBytes = 2048.0;
    double totalBytes = 8192.0;
};

NativeMetricCategory nativeCategory(Availability availability)
{
    switch (availability) {
    case Availability::Available:
        return NativeMetricCategory::Success;
    case Availability::WarmingUp:
        return NativeMetricCategory::WarmingUp;
    case Availability::NotPresent:
        return NativeMetricCategory::NotPresent;
    case Availability::NotSupported:
        return NativeMetricCategory::NotSupported;
    case Availability::PermissionDenied:
        return NativeMetricCategory::PermissionDenied;
    default:
        return NativeMetricCategory::TemporaryFailure;
    }
}

MetricSample scriptedMetric(
    MetricKey key,
    Unit unit,
    std::string source,
    Snapshot::Timestamp timestamp,
    Availability availability,
    double value
)
{
    if (availability == Availability::Available) {
        return MetricSample::available(key, value, unit, std::move(source), timestamp);
    }
    return MetricSample::unavailable(
        key, unit, availability, std::move(source), timestamp);
}

class ScriptedDiskMetricProvider final : public IDiskMetricProvider {
public:
    explicit ScriptedDiskMetricProvider(std::vector<DiskProviderResult> results)
        : results_(std::move(results))
    {
    }

    DiskMetricBatch collect(Snapshot::Timestamp timestamp) override
    {
        test::require(!results_.empty(), "disk provider script must not be empty");
        timestamps.push_back(timestamp);
        const auto& result = results_[std::min(next_, results_.size() - 1u)];
        ++next_;
        return {{
            scriptedMetric(MetricKey::DiskUsedBytes, Unit::Bytes,
                           "windows.get_disk_free_space_ex", timestamp,
                           result.capacityAvailability, result.usedBytes),
            scriptedMetric(MetricKey::DiskTotalBytes, Unit::Bytes,
                           "windows.get_disk_free_space_ex", timestamp,
                           result.capacityAvailability, result.totalBytes),
            scriptedMetric(MetricKey::DiskReadBytesPerSecond, Unit::BytesPerSecond,
                           "windows.pdh.logical_disk", timestamp,
                           result.rateAvailability, result.readRate),
            scriptedMetric(MetricKey::DiskWriteBytesPerSecond, Unit::BytesPerSecond,
                           "windows.pdh.logical_disk", timestamp,
                           result.rateAvailability, result.writeRate),
        },
        {nativeCategory(result.capacityAvailability), 101u},
        {nativeCategory(result.rateAvailability), 102u}};
    }

    std::vector<Snapshot::Timestamp> timestamps;

private:
    std::vector<DiskProviderResult> results_;
    std::size_t next_ = 0;
};

class ScriptedNetworkMetricProvider final : public INetworkMetricProvider {
public:
    explicit ScriptedNetworkMetricProvider(std::vector<NetworkProviderResult> results)
        : results_(std::move(results))
    {
    }

    NetworkMetricBatch collect(Snapshot::Timestamp timestamp) override
    {
        test::require(!results_.empty(), "network provider script must not be empty");
        timestamps.push_back(timestamp);
        const auto& result = results_[std::min(next_, results_.size() - 1u)];
        ++next_;
        return {
            scriptedMetric(MetricKey::NetworkReceiveBytesPerSecond,
                           Unit::BytesPerSecond, "windows.get_if_table2", timestamp,
                           result.availability, result.receiveRate),
            scriptedMetric(MetricKey::NetworkSendBytesPerSecond,
                           Unit::BytesPerSecond, "windows.get_if_table2", timestamp,
                           result.availability, result.sendRate),
            {nativeCategory(result.availability), 201u},
        };
    }

    std::vector<Snapshot::Timestamp> timestamps;

private:
    std::vector<NetworkProviderResult> results_;
    std::size_t next_ = 0;
};

class ScriptedGpuMetricProvider final : public IGpuMetricProvider {
public:
    explicit ScriptedGpuMetricProvider(std::vector<GpuProviderResult> results)
        : results_(std::move(results))
    {
    }

    GpuMetricBatch collect(Snapshot::Timestamp timestamp) override
    {
        test::require(!results_.empty(), "GPU provider script must not be empty");
        timestamps.push_back(timestamp);
        const auto& result = results_[(std::min)(next_, results_.size() - 1u)];
        ++next_;
        return {
            scriptedMetric(MetricKey::GpuUsage, Unit::Ratio,
                           "windows.pdh.gpu_engine", timestamp,
                           result.usageAvailability, result.usage),
            scriptedMetric(MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                           "windows.pdh.gpu_adapter_memory", timestamp,
                           result.usedAvailability, result.usedBytes),
            scriptedMetric(MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                           "windows.dxgi", timestamp,
                           result.totalAvailability, result.totalBytes),
            {nativeCategory(result.inventoryAvailability), 301u},
            {nativeCategory(result.usageAvailability), 302u},
            {nativeCategory(result.usedAvailability), 303u},
        };
    }

    std::vector<Snapshot::Timestamp> timestamps;

private:
    std::vector<GpuProviderResult> results_;
    std::size_t next_ = 0;
};

class ThrowingDiskMetricProvider final : public IDiskMetricProvider {
public:
    DiskMetricBatch collect(Snapshot::Timestamp) override
    {
        throw std::bad_alloc{};
    }
};

class ThrowingNetworkMetricProvider final : public INetworkMetricProvider {
public:
    NetworkMetricBatch collect(Snapshot::Timestamp) override
    {
        throw std::runtime_error("network provider failure");
    }
};

class ThrowingGpuMetricProvider final : public IGpuMetricProvider {
public:
    GpuMetricBatch collect(Snapshot::Timestamp) override
    {
        throw std::runtime_error("GPU provider programming failure");
    }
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
    std::vector<MemoryReadResult> memoryResults,
    std::vector<DiskProviderResult> diskResults = {{}},
    std::vector<NetworkProviderResult> networkResults = {{}},
    std::vector<GpuProviderResult> gpuResults = {{}}
)
{
    return WindowsResourceCollector(
        std::make_unique<ScriptedSystemTimesGateway>(std::move(cpuResults)),
        std::make_unique<ScriptedMemoryStatusGateway>(std::move(memoryResults)),
        std::make_unique<ScriptedDiskMetricProvider>(std::move(diskResults)),
        std::make_unique<ScriptedNetworkMetricProvider>(std::move(networkResults)),
        std::make_unique<ScriptedGpuMetricProvider>(std::move(gpuResults))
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

void requireAvailability(
    const Snapshot& snapshot,
    MetricKey key,
    Availability availability,
    std::optional<double> expected = std::nullopt
)
{
    const auto& sample = metric(snapshot, key);
    test::require(sample.availability() == availability,
                  "source group must retain its scripted availability");
    test::require(sample.value().has_value() == expected.has_value(),
                  "scripted availability must retain value presence");
    if (expected) {
        test::require(*sample.value() == *expected,
                      "scripted available value must survive composition");
    }
}

void testTwelveMetricCompositionContract()
{
    auto disk = std::make_unique<ScriptedDiskMetricProvider>(
        std::vector<DiskProviderResult>{{}});
    auto network = std::make_unique<ScriptedNetworkMetricProvider>(
        std::vector<NetworkProviderResult>{{}});
    auto gpu = std::make_unique<ScriptedGpuMetricProvider>(
        std::vector<GpuProviderResult>{{}});
    auto* diskView = disk.get();
    auto* networkView = network.get();
    auto* gpuView = gpu.get();
    WindowsResourceCollector collector(
        std::make_unique<ScriptedSystemTimesGateway>(
            std::vector<CpuReadResult>{{true, {100, 200, 300}}}),
        std::make_unique<ScriptedMemoryStatusGateway>(
            std::vector<MemoryReadResult>{{true, {1000, 250}}}),
        std::move(disk),
        std::move(network),
        std::move(gpu)
    );

    const auto snapshot = collector.collect();
    test::require(snapshot.sequence() == 0u,
                  "composed snapshot sequence must remain CPU-owned");
    test::require(snapshot.metrics().size() == 12u,
                  "resource collector must publish exactly twelve metrics");
    test::require(diskView->timestamps == std::vector{snapshot.timestamp()}
                      && networkView->timestamps == std::vector{snapshot.timestamp()}
                      && gpuView->timestamps == std::vector{snapshot.timestamp()},
                  "disk, network, and GPU providers must receive the CPU timestamp");

    struct MetricContract final {
        MetricKey key;
        Unit unit;
        std::string_view source;
    };
    const std::array contracts{
        MetricContract{MetricKey::CpuUsage, Unit::Ratio, "windows.get_system_times"},
        MetricContract{MetricKey::CpuPackageTemperature, Unit::Celsius, "windows"},
        MetricContract{MetricKey::MemoryUsage, Unit::Ratio,
                       "windows.global_memory_status_ex"},
        MetricContract{MetricKey::DiskUsedBytes, Unit::Bytes,
                       "windows.get_disk_free_space_ex"},
        MetricContract{MetricKey::DiskTotalBytes, Unit::Bytes,
                       "windows.get_disk_free_space_ex"},
        MetricContract{MetricKey::DiskReadBytesPerSecond, Unit::BytesPerSecond,
                       "windows.pdh.logical_disk"},
        MetricContract{MetricKey::DiskWriteBytesPerSecond, Unit::BytesPerSecond,
                       "windows.pdh.logical_disk"},
        MetricContract{MetricKey::NetworkReceiveBytesPerSecond, Unit::BytesPerSecond,
                       "windows.get_if_table2"},
        MetricContract{MetricKey::NetworkSendBytesPerSecond, Unit::BytesPerSecond,
                       "windows.get_if_table2"},
        MetricContract{MetricKey::GpuUsage, Unit::Ratio,
                       "windows.pdh.gpu_engine"},
        MetricContract{MetricKey::GpuDedicatedMemoryUsedBytes, Unit::Bytes,
                       "windows.pdh.gpu_adapter_memory"},
        MetricContract{MetricKey::GpuDedicatedMemoryTotalBytes, Unit::Bytes,
                       "windows.dxgi"},
    };
    for (std::size_t index = 0; index < contracts.size(); ++index) {
        const auto& sample = snapshot.metrics()[index];
        const auto& contract = contracts[index];
        test::require(sample.key() == contract.key && sample.unit() == contract.unit
                          && sample.source() == contract.source,
                      "metric order, key, unit, and source must remain stable");
        test::require(sample.timestamp() == snapshot.timestamp(),
                      "all twelve metrics must use the CPU snapshot timestamp");
    }
}

void testSixSourceGroupsRemainIndependent()
{
    auto collector = collectorFor(
        {
            {true, {100, 200, 300}}, {true, {130, 250, 350}},
            {true, {170, 310, 390}}, {true, {200, 350, 450}},
            {true, {230, 390, 510}},
        },
        {
            {true, {1000, 250}}, {false, {}},
            {true, {1000, 250}}, {true, {1000, 250}},
            {true, {1000, 250}},
        },
        {
            {Availability::Available, Availability::WarmingUp},
            {Availability::Available, Availability::Available},
            {Availability::PermissionDenied, Availability::Available},
            {Availability::Available, Availability::NotSupported},
            {Availability::Available, Availability::Available},
        },
        {
            {Availability::WarmingUp}, {Availability::Available},
            {Availability::Available}, {Availability::Available},
            {Availability::PermissionDenied},
        },
        {
            {Availability::Available, Availability::WarmingUp,
             Availability::WarmingUp, Availability::Available},
            {Availability::PermissionDenied, Availability::PermissionDenied,
             Availability::PermissionDenied, Availability::PermissionDenied},
            {Availability::Available, Availability::PermissionDenied,
             Availability::Available, Availability::Available},
            {Availability::Available, Availability::Available,
             Availability::TemporarilyUnavailable, Availability::Available},
            {},
        }
    );

    const auto first = collector.collect();
    requireAvailability(first, MetricKey::CpuUsage, Availability::WarmingUp);
    requireMemory(first, Availability::Available, 0.75);
    requireAvailability(first, MetricKey::DiskUsedBytes,
                        Availability::Available, 600.0);
    requireAvailability(first, MetricKey::DiskTotalBytes,
                        Availability::Available, 1000.0);
    requireAvailability(first, MetricKey::DiskReadBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(first, MetricKey::DiskWriteBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(first, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(first, MetricKey::NetworkSendBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(first, MetricKey::GpuUsage, Availability::WarmingUp);
    requireAvailability(first, MetricKey::GpuDedicatedMemoryUsedBytes,
                        Availability::WarmingUp);
    requireAvailability(first, MetricKey::GpuDedicatedMemoryTotalBytes,
                        Availability::Available, 8192.0);

    const auto memoryFailure = collector.collect();
    requireAvailability(memoryFailure, MetricKey::CpuUsage,
                        Availability::Available, 0.7);
    requireMemory(memoryFailure, Availability::TemporarilyUnavailable);
    requireAvailability(memoryFailure, MetricKey::DiskUsedBytes,
                        Availability::Available, 600.0);
    requireAvailability(memoryFailure, MetricKey::DiskReadBytesPerSecond,
                        Availability::Available, 10.0);
    requireAvailability(memoryFailure, MetricKey::DiskWriteBytesPerSecond,
                        Availability::Available, 20.0);
    requireAvailability(memoryFailure, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::Available, 30.0);
    requireAvailability(memoryFailure, MetricKey::NetworkSendBytesPerSecond,
                        Availability::Available, 40.0);
    requireAvailability(memoryFailure, MetricKey::GpuUsage,
                        Availability::PermissionDenied);
    requireAvailability(memoryFailure, MetricKey::GpuDedicatedMemoryUsedBytes,
                        Availability::PermissionDenied);

    const auto capacityFailure = collector.collect();
    requireAvailability(capacityFailure, MetricKey::CpuUsage,
                        Availability::Available, 0.6);
    requireMemory(capacityFailure, Availability::Available, 0.75);
    requireAvailability(capacityFailure, MetricKey::DiskUsedBytes,
                        Availability::PermissionDenied);
    requireAvailability(capacityFailure, MetricKey::DiskTotalBytes,
                        Availability::PermissionDenied);
    requireAvailability(capacityFailure, MetricKey::DiskReadBytesPerSecond,
                        Availability::Available, 10.0);
    requireAvailability(capacityFailure, MetricKey::DiskWriteBytesPerSecond,
                        Availability::Available, 20.0);
    requireAvailability(capacityFailure, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::Available, 30.0);
    requireAvailability(capacityFailure, MetricKey::NetworkSendBytesPerSecond,
                        Availability::Available, 40.0);
    requireAvailability(capacityFailure, MetricKey::GpuUsage,
                        Availability::PermissionDenied);
    requireAvailability(capacityFailure, MetricKey::GpuDedicatedMemoryUsedBytes,
                        Availability::Available, 2048.0);
    requireAvailability(capacityFailure, MetricKey::GpuDedicatedMemoryTotalBytes,
                        Availability::Available, 8192.0);

    const auto diskPairFailure = collector.collect();
    requireAvailability(diskPairFailure, MetricKey::CpuUsage,
                        Availability::Available, 0.7);
    requireMemory(diskPairFailure, Availability::Available, 0.75);
    requireAvailability(diskPairFailure, MetricKey::DiskUsedBytes,
                        Availability::Available, 600.0);
    requireAvailability(diskPairFailure, MetricKey::DiskTotalBytes,
                        Availability::Available, 1000.0);
    requireAvailability(diskPairFailure, MetricKey::DiskReadBytesPerSecond,
                        Availability::NotSupported);
    requireAvailability(diskPairFailure, MetricKey::DiskWriteBytesPerSecond,
                        Availability::NotSupported);
    requireAvailability(diskPairFailure, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::Available, 30.0);
    requireAvailability(diskPairFailure, MetricKey::NetworkSendBytesPerSecond,
                        Availability::Available, 40.0);
    requireAvailability(diskPairFailure, MetricKey::GpuUsage,
                        Availability::Available, 0.5);
    requireAvailability(diskPairFailure, MetricKey::GpuDedicatedMemoryUsedBytes,
                        Availability::TemporarilyUnavailable);
    requireAvailability(diskPairFailure, MetricKey::GpuDedicatedMemoryTotalBytes,
                        Availability::Available, 8192.0);

    const auto networkPairFailure = collector.collect();
    requireAvailability(networkPairFailure, MetricKey::CpuUsage,
                        Availability::Available, 0.7);
    requireMemory(networkPairFailure, Availability::Available, 0.75);
    requireAvailability(networkPairFailure, MetricKey::DiskUsedBytes,
                        Availability::Available, 600.0);
    requireAvailability(networkPairFailure, MetricKey::DiskTotalBytes,
                        Availability::Available, 1000.0);
    requireAvailability(networkPairFailure, MetricKey::DiskReadBytesPerSecond,
                        Availability::Available, 10.0);
    requireAvailability(networkPairFailure, MetricKey::DiskWriteBytesPerSecond,
                        Availability::Available, 20.0);
    requireAvailability(networkPairFailure, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::PermissionDenied);
    requireAvailability(networkPairFailure, MetricKey::NetworkSendBytesPerSecond,
                        Availability::PermissionDenied);
    requireAvailability(networkPairFailure, MetricKey::GpuUsage,
                        Availability::Available, 0.5);
    requireAvailability(networkPairFailure, MetricKey::GpuDedicatedMemoryUsedBytes,
                        Availability::Available, 2048.0);
}

void testNullDependenciesAreRejected()
{
    const auto rejects = [](
        std::unique_ptr<ISystemTimesGateway> cpu,
        std::unique_ptr<IMemoryStatusGateway> memory,
        std::unique_ptr<IDiskMetricProvider> disk,
        std::unique_ptr<INetworkMetricProvider> network,
        std::unique_ptr<IGpuMetricProvider> gpu
    ) {
        try {
            WindowsResourceCollector collector(
                std::move(cpu), std::move(memory), std::move(disk),
                std::move(network), std::move(gpu));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const auto cpu = [] {
        return std::make_unique<ScriptedSystemTimesGateway>(
            std::vector<CpuReadResult>{{true, {100, 200, 300}}});
    };
    const auto memory = [] {
        return std::make_unique<ScriptedMemoryStatusGateway>(
            std::vector<MemoryReadResult>{{true, {100, 50}}});
    };
    const auto disk = [] {
        return std::make_unique<ScriptedDiskMetricProvider>(
            std::vector<DiskProviderResult>{{}});
    };
    const auto network = [] {
        return std::make_unique<ScriptedNetworkMetricProvider>(
            std::vector<NetworkProviderResult>{{}});
    };
    const auto gpu = [] {
        return std::make_unique<ScriptedGpuMetricProvider>(
            std::vector<GpuProviderResult>{{}});
    };

    test::require(rejects(nullptr, memory(), disk(), network(), gpu()),
                  "resource collector must reject a null CPU gateway");
    test::require(rejects(cpu(), nullptr, disk(), network(), gpu()),
                  "resource collector must reject a null memory gateway");
    test::require(rejects(cpu(), memory(), nullptr, network(), gpu()),
                  "resource collector must reject a null disk provider");
    test::require(rejects(cpu(), memory(), disk(), nullptr, gpu()),
                  "resource collector must reject a null network provider");
    test::require(rejects(cpu(), memory(), disk(), network(), nullptr),
                  "resource collector must reject a null GPU provider");
}

void testProviderProgrammingFailuresEscapeWithoutPartialSnapshot()
{
    auto network = std::make_unique<ScriptedNetworkMetricProvider>(
        std::vector<NetworkProviderResult>{{}});
    auto* networkView = network.get();
    WindowsResourceCollector diskThrows(
        std::make_unique<ScriptedSystemTimesGateway>(
            std::vector<CpuReadResult>{{true, {100, 200, 300}}}),
        std::make_unique<ScriptedMemoryStatusGateway>(
            std::vector<MemoryReadResult>{{true, {100, 50}}}),
        std::make_unique<ThrowingDiskMetricProvider>(),
        std::move(network),
        std::make_unique<ScriptedGpuMetricProvider>(
            std::vector<GpuProviderResult>{{}})
    );
    bool sawAllocationFailure = false;
    try {
        (void)diskThrows.collect();
    } catch (const std::bad_alloc&) {
        sawAllocationFailure = true;
    }
    test::require(sawAllocationFailure && networkView->timestamps.empty(),
                  "disk allocation failure must escape before a partial Snapshot");

    auto disk = std::make_unique<ScriptedDiskMetricProvider>(
        std::vector<DiskProviderResult>{{}});
    auto* diskView = disk.get();
    WindowsResourceCollector networkThrows(
        std::make_unique<ScriptedSystemTimesGateway>(
            std::vector<CpuReadResult>{{true, {100, 200, 300}}}),
        std::make_unique<ScriptedMemoryStatusGateway>(
            std::vector<MemoryReadResult>{{true, {100, 50}}}),
        std::move(disk),
        std::make_unique<ThrowingNetworkMetricProvider>(),
        std::make_unique<ScriptedGpuMetricProvider>(
            std::vector<GpuProviderResult>{{}})
    );
    bool sawNetworkFailure = false;
    try {
        (void)networkThrows.collect();
    } catch (const std::runtime_error& error) {
        sawNetworkFailure = std::string_view(error.what()) == "network provider failure";
    }
    test::require(sawNetworkFailure && diskView->timestamps.size() == 1u,
                  "network programming failure must escape without returning a Snapshot");

    auto gpuDisk = std::make_unique<ScriptedDiskMetricProvider>(
        std::vector<DiskProviderResult>{{}});
    auto gpuNetwork = std::make_unique<ScriptedNetworkMetricProvider>(
        std::vector<NetworkProviderResult>{{}});
    WindowsResourceCollector gpuThrows(
        std::make_unique<ScriptedSystemTimesGateway>(
            std::vector<CpuReadResult>{{true, {100, 200, 300}}}),
        std::make_unique<ScriptedMemoryStatusGateway>(
            std::vector<MemoryReadResult>{{true, {100, 50}}}),
        std::move(gpuDisk), std::move(gpuNetwork),
        std::make_unique<ThrowingGpuMetricProvider>());
    bool sawGpuFailure = false;
    try {
        (void)gpuThrows.collect();
    } catch (const std::runtime_error& error) {
        sawGpuFailure = std::string_view(error.what())
            == "GPU provider programming failure";
    }
    test::require(sawGpuFailure,
                  "GPU programming failure may escape without returning a partial Snapshot");
}

void testFreshCollectorResetsSequenceAndProviderScripts()
{
    const auto makeCollector = [] {
        return collectorFor(
            {{true, {100, 200, 300}}, {true, {130, 250, 350}}},
            {{true, {100, 50}}, {true, {100, 50}}},
            {
                {Availability::Available, Availability::WarmingUp},
                {Availability::Available, Availability::Available},
            },
            {{Availability::WarmingUp}, {Availability::Available}},
            {
                {Availability::Available, Availability::WarmingUp,
                 Availability::WarmingUp, Availability::Available},
                {},
            }
        );
    };

    auto firstCollector = makeCollector();
    const auto firstWarm = firstCollector.collect();
    const auto firstAvailable = firstCollector.collect();
    test::require(firstWarm.sequence() == 0u && firstAvailable.sequence() == 1u,
                  "first collector must own a zero-based sequence");
    requireAvailability(firstWarm, MetricKey::DiskReadBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(firstAvailable, MetricKey::DiskReadBytesPerSecond,
                        Availability::Available, 10.0);
    requireAvailability(firstAvailable, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::Available, 30.0);
    requireAvailability(firstAvailable, MetricKey::GpuUsage,
                        Availability::Available, 0.5);

    auto freshCollector = makeCollector();
    const auto freshWarm = freshCollector.collect();
    test::require(freshWarm.sequence() == 0u,
                  "fresh collector must reset the CPU-owned snapshot sequence");
    requireAvailability(freshWarm, MetricKey::CpuUsage, Availability::WarmingUp);
    requireAvailability(freshWarm, MetricKey::DiskReadBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(freshWarm, MetricKey::NetworkReceiveBytesPerSecond,
                        Availability::WarmingUp);
    requireAvailability(freshWarm, MetricKey::GpuUsage,
                        Availability::WarmingUp);
    requireAvailability(freshWarm, MetricKey::GpuDedicatedMemoryUsedBytes,
                        Availability::WarmingUp);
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
        requireAvailability(snapshot, MetricKey::DiskUsedBytes,
                            Availability::Available, 600.0);
        requireAvailability(snapshot, MetricKey::DiskReadBytesPerSecond,
                            Availability::Available, 10.0);
        requireAvailability(snapshot, MetricKey::NetworkReceiveBytesPerSecond,
                            Availability::Available, 30.0);
    }
}

} // namespace

int main()
{
    testTwelveMetricCompositionContract();
    testSixSourceGroupsRemainIndependent();
    testFreshCollectorResetsSequenceAndProviderScripts();
    testNullDependenciesAreRejected();
    testProviderProgrammingFailuresEscapeWithoutPartialSnapshot();
    testMemoryRatiosAndSnapshotContract();
    testMemoryFailuresDoNotDisturbCpu();
    testCpuFailureDoesNotSuppressMemory();
    return EXIT_SUCCESS;
}

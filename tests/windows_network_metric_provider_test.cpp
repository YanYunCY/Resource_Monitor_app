#include "win32/WindowsNetworkMetricProvider.h"
#include "domain/ByteTelemetryLimits.h"
#include "TestSupport.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using resource_monitor::Availability;
using resource_monitor::MetricKey;
using resource_monitor::MetricSample;
using resource_monitor::Snapshot;
using resource_monitor::Unit;
using resource_monitor::kMaximumByteRate;
using resource_monitor::win32::INetworkTableApi;
using resource_monitor::win32::INetworkTableGateway;
using resource_monitor::win32::ISteadyClock;
using resource_monitor::win32::NativeMetricCategory;
using resource_monitor::win32::NetworkInterfaceRow;
using resource_monitor::win32::NetworkInterfaceType;
using resource_monitor::win32::NetworkMediaState;
using resource_monitor::win32::NetworkMetricBatch;
using resource_monitor::win32::NetworkOperationalState;
using resource_monitor::win32::NetworkSteadyTimePoint;
using resource_monitor::win32::NetworkTableHandle;
using resource_monitor::win32::NetworkTableResult;
using resource_monitor::win32::WindowsNetworkMetricProvider;
using resource_monitor::win32::makeNetworkTableGateway;

constexpr std::uint32_t kSuccess = 0;
constexpr std::uint32_t kErrorAccessDenied = 5;
constexpr std::uint32_t kErrorInvalidData = 13;
constexpr std::uint32_t kErrorNotSupported = 50;
constexpr std::uint32_t kOtherError = 1234;
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

NetworkInterfaceRow row(
    std::uint64_t luid,
    std::uint64_t inOctets,
    std::uint64_t outOctets
)
{
    return {
        luid,
        inOctets,
        outOctets,
        true,
        false,
        NetworkInterfaceType::Other,
        NetworkOperationalState::Up,
        NetworkMediaState::Connected,
    };
}

NetworkTableResult success(std::vector<NetworkInterfaceRow> rows)
{
    return {{NativeMetricCategory::Success, kSuccess}, std::move(rows)};
}

NetworkTableResult failure(NativeMetricCategory category, std::uint32_t nativeCode)
{
    return {{category, nativeCode}, {}};
}

class ScriptedNetworkTableGateway final : public INetworkTableGateway {
public:
    void queue(NetworkTableResult result)
    {
        results_.push_back(std::move(result));
    }

    NetworkTableResult read() override
    {
        test::require(!results_.empty(), "network table script must not be exhausted");
        NetworkTableResult result = std::move(results_.front());
        results_.pop_front();
        return result;
    }

private:
    std::deque<NetworkTableResult> results_;
};

class ManualSteadyClock final : public ISteadyClock {
public:
    void set(NetworkSteadyTimePoint time) noexcept
    {
        time_ = time;
    }

    NetworkSteadyTimePoint now() noexcept override
    {
        return time_;
    }

private:
    NetworkSteadyTimePoint time_{};
};

class ProviderFixture final {
public:
    ProviderFixture()
    {
        auto gateway = std::make_unique<ScriptedNetworkTableGateway>();
        gateway_ = gateway.get();
        auto clock = std::make_unique<ManualSteadyClock>();
        clock_ = clock.get();
        provider_ = std::make_unique<WindowsNetworkMetricProvider>(
            std::move(gateway),
            std::move(clock)
        );
    }

    NetworkMetricBatch collect(
        NetworkTableResult result,
        NetworkSteadyTimePoint steadyTime,
        Snapshot::Timestamp timestamp = Snapshot::Timestamp{}
    )
    {
        gateway_->queue(std::move(result));
        clock_->set(steadyTime);
        return provider_->collect(timestamp);
    }

private:
    ScriptedNetworkTableGateway* gateway_ = nullptr;
    ManualSteadyClock* clock_ = nullptr;
    std::unique_ptr<WindowsNetworkMetricProvider> provider_;
};

void requireNear(double actual, double expected, const char* message)
{
    const double tolerance = std::max(1e-9, std::abs(expected) * 1e-12);
    test::require(std::abs(actual - expected) <= tolerance, message);
}

void requireMetric(
    const MetricSample& sample,
    MetricKey key,
    Availability availability,
    Snapshot::Timestamp timestamp,
    std::optional<double> expectedValue
)
{
    test::require(sample.key() == key, "network metric key must remain stable");
    test::require(sample.unit() == Unit::BytesPerSecond,
                  "network rates must use bytes-per-second units");
    test::require(sample.source() == "windows.get_if_table2",
                  "network metric source must remain stable");
    test::require(sample.timestamp() == timestamp,
                  "network metric timestamp must be the caller's snapshot timestamp");
    test::require(sample.availability() == availability,
                  "network metric availability must match");
    test::require(sample.value().has_value() == expectedValue.has_value(),
                  "only available network rates may contain a value");
    if (expectedValue) {
        requireNear(*sample.value(), *expectedValue, "network rate must match expected value");
    }
}

void requireBatch(
    const NetworkMetricBatch& batch,
    Availability availability,
    Snapshot::Timestamp timestamp,
    NativeMetricCategory diagnosticCategory,
    std::uint32_t nativeCode,
    std::optional<double> receive = std::nullopt,
    std::optional<double> send = std::nullopt
)
{
    requireMetric(
        batch.receive,
        MetricKey::NetworkReceiveBytesPerSecond,
        availability,
        timestamp,
        receive
    );
    requireMetric(
        batch.send,
        MetricKey::NetworkSendBytesPerSecond,
        availability,
        timestamp,
        send
    );
    test::require(batch.receive.availability() == batch.send.availability(),
                  "receive and send must transition atomically");
    test::require(batch.diagnostic.category == diagnosticCategory,
                  "network diagnostic category must match");
    test::require(batch.diagnostic.nativeCode == nativeCode,
                  "network diagnostic must retain the native code");
}

void testPhysicalFilteringAndUnknownMedia()
{
    ProviderFixture fixture;
    auto filter = row(3, 100, 100);
    filter.filterInterface = true;
    auto software = row(4, 100, 100);
    software.hardwareInterface = false;
    auto loopback = row(5, 100, 100);
    loopback.type = NetworkInterfaceType::SoftwareLoopback;
    auto tunnel = row(6, 100, 100);
    tunnel.type = NetworkInterfaceType::Tunnel;
    auto down = row(7, 100, 100);
    down.operationalState = NetworkOperationalState::Other;
    auto disconnected = row(8, 100, 100);
    disconnected.mediaState = NetworkMediaState::Disconnected;
    auto unknown = row(2, 2000, 1000);
    unknown.mediaState = NetworkMediaState::Unknown;

    const auto t0 = NetworkSteadyTimePoint{};
    const auto stamp0 = Snapshot::Timestamp{} + 1s;
    requireBatch(
        fixture.collect(
            success({row(1, 1000, 500), unknown, filter, software,
                     loopback, tunnel, down, disconnected}),
            t0,
            stamp0
        ),
        Availability::WarmingUp,
        stamp0,
        NativeMetricCategory::WarmingUp,
        kSuccess
    );

    auto unknownNext = row(2, 2600, 1900);
    unknownNext.mediaState = NetworkMediaState::Unknown;
    auto filterNext = filter;
    filterNext.inOctets += 50'000;
    filterNext.outOctets += 60'000;
    auto tunnelNext = tunnel;
    tunnelNext.inOctets += 70'000;
    tunnelNext.outOctets += 80'000;
    const auto stamp1 = Snapshot::Timestamp{} + 2s;
    requireBatch(
        fixture.collect(
            success({disconnected, tunnelNext, unknownNext, row(1, 1400, 700),
                     down, loopback, software, filterNext}),
            t0 + 2s,
            stamp1
        ),
        Availability::Available,
        stamp1,
        NativeMetricCategory::Success,
        kSuccess,
        500.0,
        550.0
    );
}

void testStructuralAbsenceAndInactiveHardwareClearBaseline()
{
    const auto t0 = NetworkSteadyTimePoint{};
    ProviderFixture absent;
    auto virtualRow = row(1, 0, 0);
    virtualRow.hardwareInterface = false;
    auto loopback = row(2, 0, 0);
    loopback.type = NetworkInterfaceType::SoftwareLoopback;
    requireBatch(
        absent.collect(success({virtualRow, loopback}), t0),
        Availability::NotPresent,
        Snapshot::Timestamp{},
        NativeMetricCategory::NotPresent,
        kSuccess
    );
    requireBatch(
        absent.collect(success({row(10, 100, 200)}), t0 + 1s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );

    ProviderFixture inactive;
    (void)inactive.collect(success({row(10, 100, 200)}), t0);
    requireBatch(
        inactive.collect(success({row(10, 110, 220)}), t0 + 1s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        10.0,
        20.0
    );
    auto down = row(10, 500, 600);
    down.operationalState = NetworkOperationalState::Other;
    auto disconnected = row(11, 700, 800);
    disconnected.mediaState = NetworkMediaState::Disconnected;
    requireBatch(
        inactive.collect(success({down, disconnected}), t0 + 2s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        0.0,
        0.0
    );
    requireBatch(
        inactive.collect(success({row(10, 900, 1000)}), t0 + 3s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );

    ProviderFixture establishedThenAbsent;
    (void)establishedThenAbsent.collect(success({row(1, 10, 20)}), t0);
    (void)establishedThenAbsent.collect(success({row(1, 20, 40)}), t0 + 1s);
    requireBatch(
        establishedThenAbsent.collect(success({}), t0 + 2s),
        Availability::NotPresent,
        Snapshot::Timestamp{},
        NativeMetricCategory::NotPresent,
        kSuccess
    );
    requireBatch(
        establishedThenAbsent.collect(success({row(1, 100, 200)}), t0 + 3s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
}

void testOrderIndependentIdentityElapsedAndRealZero()
{
    ProviderFixture fixture;
    const auto t0 = NetworkSteadyTimePoint{};
    requireBatch(
        fixture.collect(success({row(1, 100, 200), row(2, 500, 700)}), t0),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        fixture.collect(success({row(2, 575, 740), row(1, 125, 210)}), t0 + 250ms),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        400.0,
        200.0
    );
    requireBatch(
        fixture.collect(success({row(1, 125, 210), row(2, 575, 740)}), t0 + 2250ms),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        0.0,
        0.0
    );
}

void testIdentityRollbackAndElapsedResets()
{
    const auto t0 = NetworkSteadyTimePoint{};
    ProviderFixture identity;
    (void)identity.collect(success({row(1, 100, 100)}), t0);
    requireBatch(
        identity.collect(success({row(2, 200, 300)}), t0 + 1s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        identity.collect(success({row(2, 220, 340)}), t0 + 2s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        20.0,
        40.0
    );

    ProviderFixture rollback;
    (void)rollback.collect(success({row(1, 100, 100)}), t0);
    requireBatch(
        rollback.collect(success({row(1, 99, 200)}), t0 + 1s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        rollback.collect(success({row(1, 109, 220)}), t0 + 2s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        10.0,
        20.0
    );

    ProviderFixture sendRollback;
    (void)sendRollback.collect(success({row(1, 100, 100)}), t0);
    requireBatch(
        sendRollback.collect(success({row(1, 200, 99)}), t0 + 1s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        sendRollback.collect(success({row(1, 220, 109)}), t0 + 2s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        20.0,
        10.0
    );

    for (const auto invalidTime : {t0, t0 - 1s}) {
        ProviderFixture elapsed;
        (void)elapsed.collect(success({row(1, 100, 100)}), t0);
        requireBatch(
            elapsed.collect(success({row(1, 110, 120)}), invalidTime),
            Availability::WarmingUp,
            Snapshot::Timestamp{},
            NativeMetricCategory::WarmingUp,
            kSuccess
        );
        requireBatch(
            elapsed.collect(success({row(1, 120, 140)}), invalidTime + 1s),
            Availability::Available,
            Snapshot::Timestamp{},
            NativeMetricCategory::Success,
            kSuccess,
            10.0,
            20.0
        );
    }
}

void testCheckedDeltaOverflowWarmsAndReplacesBaseline()
{
    const auto t0 = NetworkSteadyTimePoint{};
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();

    ProviderFixture absoluteCounters;
    (void)absoluteCounters.collect(
        success({row(1, max - 100, max - 200), row(2, max - 100, max - 200)}),
        t0
    );
    requireBatch(
        absoluteCounters.collect(
            success({row(1, max - 90, max - 180), row(2, max - 90, max - 180)}),
            t0 + 1s
        ),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        20.0,
        40.0
    );

    ProviderFixture fixture;
    (void)fixture.collect(success({row(1, 0, 0), row(2, 0, 0)}), t0);
    requireBatch(
        fixture.collect(success({row(1, max, 10), row(2, 1, 20)}), t0 + 1s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        fixture.collect(success({row(2, 1, 20), row(1, max, 10)}), t0 + 2s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        0.0,
        0.0
    );

    ProviderFixture sendOverflow;
    (void)sendOverflow.collect(success({row(1, 0, 0), row(2, 0, 0)}), t0);
    requireBatch(
        sendOverflow.collect(success({row(1, 10, max), row(2, 20, 1)}), t0 + 1s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        sendOverflow.collect(success({row(1, 10, max), row(2, 20, 1)}), t0 + 2s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        0.0,
        0.0
    );
}

void testDuplicateLuidIsInvalidAndClearsBaseline()
{
    ProviderFixture fixture;
    const auto t0 = NetworkSteadyTimePoint{};
    (void)fixture.collect(success({row(1, 100, 100)}), t0);
    requireBatch(
        fixture.collect(success({row(1, 110, 120), row(1, 130, 140)}), t0 + 1s),
        Availability::TemporarilyUnavailable,
        Snapshot::Timestamp{},
        NativeMetricCategory::TemporaryFailure,
        kErrorInvalidData
    );
    requireBatch(
        fixture.collect(success({row(1, 10, 20)}), t0 + 2s),
        Availability::WarmingUp,
        Snapshot::Timestamp{},
        NativeMetricCategory::WarmingUp,
        kSuccess
    );
    requireBatch(
        fixture.collect(success({row(1, 20, 40)}), t0 + 3s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        10.0,
        20.0
    );
}

void testNativeFailuresMapAtomicallyAndRecoveryWarms()
{
    struct Case final {
        NativeMetricCategory category;
        std::uint32_t code;
        Availability availability;
    };
    const Case cases[] = {
        {NativeMetricCategory::PermissionDenied, kErrorAccessDenied,
         Availability::PermissionDenied},
        {NativeMetricCategory::NotSupported, kErrorNotSupported,
         Availability::NotSupported},
        {NativeMetricCategory::TemporaryFailure, kOtherError,
         Availability::TemporarilyUnavailable},
    };

    const auto t0 = NetworkSteadyTimePoint{};
    for (const Case& current : cases) {
        ProviderFixture fixture;
        (void)fixture.collect(success({row(1, 100, 200)}), t0);
        requireBatch(
            fixture.collect(failure(current.category, current.code), t0 + 1s),
            current.availability,
            Snapshot::Timestamp{},
            current.category,
            current.code
        );
        requireBatch(
            fixture.collect(success({row(1, 500, 600)}), t0 + 2s),
            Availability::WarmingUp,
            Snapshot::Timestamp{},
            NativeMetricCategory::WarmingUp,
            kSuccess
        );
    }
}

void testRateCeilingAndEitherDirectionOverLimit()
{
    const auto t0 = NetworkSteadyTimePoint{};
    const auto exactDelta = static_cast<std::uint64_t>(kMaximumByteRate * 10.0);
    ProviderFixture exact;
    (void)exact.collect(success({row(1, 0, 0)}), t0);
    requireBatch(
        exact.collect(success({row(1, exactDelta, 0)}), t0 + 10s),
        Availability::Available,
        Snapshot::Timestamp{},
        NativeMetricCategory::Success,
        kSuccess,
        9999.9 * kGiB,
        0.0
    );

    const auto invalidDelta = exactDelta + 1u;
    for (const bool overflowReceive : {true, false}) {
        ProviderFixture invalid;
        (void)invalid.collect(success({row(1, 0, 0)}), t0);
        requireBatch(
            invalid.collect(
                success({row(1,
                             overflowReceive ? invalidDelta : 0,
                             overflowReceive ? 0 : invalidDelta)}),
                t0 + 10s
            ),
            Availability::TemporarilyUnavailable,
            Snapshot::Timestamp{},
            NativeMetricCategory::TemporaryFailure,
            kErrorInvalidData
        );
        requireBatch(
            invalid.collect(success({row(1, 10, 20)}), t0 + 11s),
            Availability::WarmingUp,
            Snapshot::Timestamp{},
            NativeMetricCategory::WarmingUp,
            kSuccess
        );
    }
}

void testNullDependenciesAreRejected()
{
    bool rejectedApi = false;
    try {
        (void)makeNetworkTableGateway(nullptr);
    } catch (const std::invalid_argument&) {
        rejectedApi = true;
    }
    test::require(rejectedApi, "network table gateway must reject a null API");

    auto gateway = std::make_unique<ScriptedNetworkTableGateway>();
    bool rejectedClock = false;
    try {
        WindowsNetworkMetricProvider provider(std::move(gateway), nullptr);
    } catch (const std::invalid_argument&) {
        rejectedClock = true;
    }
    test::require(rejectedClock, "network provider must reject a null clock");

    bool rejectedGateway = false;
    try {
        WindowsNetworkMetricProvider provider(
            nullptr,
            std::make_unique<ManualSteadyClock>()
        );
    } catch (const std::invalid_argument&) {
        rejectedGateway = true;
    }
    test::require(rejectedGateway, "network provider must reject a null gateway");
}

class ScriptedNetworkTableApi final : public INetworkTableApi {
public:
    std::uint32_t resultCode = kSuccess;
    NetworkTableHandle handle = 42;
    std::vector<NetworkInterfaceRow> rows;
    bool throwOnCopy = false;
    int getCalls = 0;
    int copyCalls = 0;
    int freeCalls = 0;

    std::uint32_t getTable(NetworkTableHandle& output) noexcept override
    {
        ++getCalls;
        if (resultCode == kSuccess) {
            output = handle;
        }
        return resultCode;
    }

    std::vector<NetworkInterfaceRow> copyRows(NetworkTableHandle input) override
    {
        ++copyCalls;
        test::require(input == handle, "gateway must copy from the acquired table handle");
        if (throwOnCopy) {
            throw std::bad_alloc{};
        }
        return rows;
    }

    void freeTable(NetworkTableHandle input) noexcept override
    {
        test::require(input == handle, "gateway must free the acquired table handle");
        ++freeCalls;
    }
};

void testGetIfTable2GatewayMapsErrorsAndOwnsTableWithRaii()
{
    struct FailureCase final {
        std::uint32_t code;
        NativeMetricCategory category;
    };
    const FailureCase failures[] = {
        {kErrorAccessDenied, NativeMetricCategory::PermissionDenied},
        {kErrorNotSupported, NativeMetricCategory::NotSupported},
        {kOtherError, NativeMetricCategory::TemporaryFailure},
    };
    for (const FailureCase& current : failures) {
        auto api = std::make_unique<ScriptedNetworkTableApi>();
        auto* observed = api.get();
        api->resultCode = current.code;
        auto gateway = makeNetworkTableGateway(std::move(api));
        const NetworkTableResult result = gateway->read();
        test::require(result.status.category == current.category,
                      "GetIfTable2 error must map to its normalized category");
        test::require(result.status.nativeCode == current.code,
                      "GetIfTable2 error code must be retained");
        test::require(result.rows.empty(), "failed table reads must not expose rows");
        test::require(observed->getCalls == 1 && observed->copyCalls == 0
                          && observed->freeCalls == 0,
                      "a failed acquisition must neither copy nor free a table");
    }

    auto api = std::make_unique<ScriptedNetworkTableApi>();
    auto* observed = api.get();
    api->rows = {row(7, 10, 20)};
    auto gateway = makeNetworkTableGateway(std::move(api));
    const NetworkTableResult result = gateway->read();
    test::require(result.status.category == NativeMetricCategory::Success
                      && result.status.nativeCode == kSuccess,
                  "successful GetIfTable2 acquisition must remain successful");
    test::require(result.rows.size() == 1 && result.rows.front().luid == 7,
                  "native rows must be copied into the SDK-free representation");
    test::require(observed->getCalls == 1 && observed->copyCalls == 1
                      && observed->freeCalls == 1,
                  "a successful native table must be freed exactly once");

    auto throwingApi = std::make_unique<ScriptedNetworkTableApi>();
    auto* throwingObserved = throwingApi.get();
    throwingApi->throwOnCopy = true;
    auto throwingGateway = makeNetworkTableGateway(std::move(throwingApi));
    bool sawAllocationFailure = false;
    try {
        (void)throwingGateway->read();
    } catch (const std::bad_alloc&) {
        sawAllocationFailure = true;
    }
    test::require(sawAllocationFailure,
                  "allocation failures may escape the telemetry gateway");
    test::require(throwingObserved->getCalls == 1 && throwingObserved->copyCalls == 1
                      && throwingObserved->freeCalls == 1,
                  "RAII must free the native table when row copying throws");
}

} // namespace

int main()
{
    testPhysicalFilteringAndUnknownMedia();
    testStructuralAbsenceAndInactiveHardwareClearBaseline();
    testOrderIndependentIdentityElapsedAndRealZero();
    testIdentityRollbackAndElapsedResets();
    testCheckedDeltaOverflowWarmsAndReplacesBaseline();
    testDuplicateLuidIsInvalidAndClearsBaseline();
    testNativeFailuresMapAtomicallyAndRecoveryWarms();
    testRateCeilingAndEitherDirectionOverLimit();
    testGetIfTable2GatewayMapsErrorsAndOwnsTableWithRaii();
    testNullDependenciesAreRejected();
    return 0;
}

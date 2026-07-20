#include "win32/WindowsNetworkMetricProvider.h"

#include "domain/ByteTelemetryLimits.h"

#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

namespace resource_monitor::win32 {
namespace {

constexpr char kNetworkSource[] = "windows.get_if_table2";

NativeMetricStatus statusForNativeCode(std::uint32_t nativeCode) noexcept
{
    if (nativeCode == NO_ERROR) {
        return {NativeMetricCategory::Success, nativeCode};
    }
    if (nativeCode == ERROR_ACCESS_DENIED) {
        return {NativeMetricCategory::PermissionDenied, nativeCode};
    }
    if (nativeCode == ERROR_NOT_SUPPORTED) {
        return {NativeMetricCategory::NotSupported, nativeCode};
    }
    return {NativeMetricCategory::TemporaryFailure, nativeCode};
}

Availability availabilityFor(NativeMetricCategory category) noexcept
{
    switch (category) {
    case NativeMetricCategory::Success:
        return Availability::Available;
    case NativeMetricCategory::WarmingUp:
        return Availability::WarmingUp;
    case NativeMetricCategory::NotPresent:
        return Availability::NotPresent;
    case NativeMetricCategory::NotSupported:
        return Availability::NotSupported;
    case NativeMetricCategory::PermissionDenied:
        return Availability::PermissionDenied;
    case NativeMetricCategory::TemporaryFailure:
        return Availability::TemporarilyUnavailable;
    }
    return Availability::TemporarilyUnavailable;
}

NetworkMetricBatch unavailableBatch(
    Availability availability,
    NativeMetricStatus diagnostic,
    Snapshot::Timestamp timestamp
)
{
    return {
        MetricSample::unavailable(
            MetricKey::NetworkReceiveBytesPerSecond,
            Unit::BytesPerSecond,
            availability,
            kNetworkSource,
            timestamp
        ),
        MetricSample::unavailable(
            MetricKey::NetworkSendBytesPerSecond,
            Unit::BytesPerSecond,
            availability,
            kNetworkSource,
            timestamp
        ),
        diagnostic,
    };
}

NetworkMetricBatch availableBatch(
    double receiveRate,
    double sendRate,
    NativeMetricStatus diagnostic,
    Snapshot::Timestamp timestamp
)
{
    return {
        MetricSample::available(
            MetricKey::NetworkReceiveBytesPerSecond,
            receiveRate,
            Unit::BytesPerSecond,
            kNetworkSource,
            timestamp
        ),
        MetricSample::available(
            MetricKey::NetworkSendBytesPerSecond,
            sendRate,
            Unit::BytesPerSecond,
            kNetworkSource,
            timestamp
        ),
        diagnostic,
    };
}

bool isStructuralPhysical(const NetworkInterfaceRow& row) noexcept
{
    return row.hardwareInterface
        && !row.filterInterface
        && row.type != NetworkInterfaceType::SoftwareLoopback
        && row.type != NetworkInterfaceType::Tunnel;
}

bool isActive(const NetworkInterfaceRow& row) noexcept
{
    return row.operationalState == NetworkOperationalState::Up
        && row.mediaState != NetworkMediaState::Disconnected;
}

bool addChecked(std::uint64_t value, std::uint64_t& total) noexcept
{
    if (value > (std::numeric_limits<std::uint64_t>::max)() - total) {
        return false;
    }
    total += value;
    return true;
}

class NetworkTableGateway final : public INetworkTableGateway {
public:
    explicit NetworkTableGateway(std::unique_ptr<INetworkTableApi> api)
        : api_(std::move(api))
    {
        if (!api_) {
            throw std::invalid_argument("network table gateway requires an API");
        }
    }

    NetworkTableResult read() override
    {
        NetworkTableHandle handle = 0;
        const std::uint32_t nativeCode = api_->getTable(handle);
        const NativeMetricStatus status = statusForNativeCode(nativeCode);
        if (status.category != NativeMetricCategory::Success) {
            return {status, {}};
        }
        if (handle == 0) {
            return {
                {NativeMetricCategory::TemporaryFailure, ERROR_INVALID_DATA},
                {},
            };
        }

        struct TableGuard final {
            INetworkTableApi* api;
            NetworkTableHandle handle;

            ~TableGuard()
            {
                api->freeTable(handle);
            }
        } guard{api_.get(), handle};

        return {status, api_->copyRows(handle)};
    }

private:
    std::unique_ptr<INetworkTableApi> api_;
};

class GetIfTable2Api final : public INetworkTableApi {
public:
    std::uint32_t getTable(NetworkTableHandle& output) noexcept override
    {
        PMIB_IF_TABLE2 table = nullptr;
        const std::uint32_t nativeCode = GetIfTable2(&table);
        if (nativeCode == NO_ERROR) {
            output = reinterpret_cast<NetworkTableHandle>(table);
        }
        return nativeCode;
    }

    std::vector<NetworkInterfaceRow> copyRows(NetworkTableHandle handle) override
    {
        const auto* table = reinterpret_cast<const MIB_IF_TABLE2*>(handle);
        std::vector<NetworkInterfaceRow> rows;
        rows.reserve(table->NumEntries);
        for (ULONG index = 0; index < table->NumEntries; ++index) {
            const MIB_IF_ROW2& nativeRow = table->Table[index];
            rows.push_back({
                nativeRow.InterfaceLuid.Value,
                nativeRow.InOctets,
                nativeRow.OutOctets,
                nativeRow.InterfaceAndOperStatusFlags.HardwareInterface != 0,
                nativeRow.InterfaceAndOperStatusFlags.FilterInterface != 0,
                interfaceType(nativeRow.Type),
                nativeRow.OperStatus == IfOperStatusUp
                    ? NetworkOperationalState::Up
                    : NetworkOperationalState::Other,
                mediaState(nativeRow.MediaConnectState),
            });
        }
        return rows;
    }

    void freeTable(NetworkTableHandle handle) noexcept override
    {
        FreeMibTable(reinterpret_cast<void*>(handle));
    }

private:
    static NetworkInterfaceType interfaceType(ULONG type) noexcept
    {
        if (type == IF_TYPE_SOFTWARE_LOOPBACK) {
            return NetworkInterfaceType::SoftwareLoopback;
        }
        if (type == IF_TYPE_TUNNEL) {
            return NetworkInterfaceType::Tunnel;
        }
        return NetworkInterfaceType::Other;
    }

    static NetworkMediaState mediaState(NET_IF_MEDIA_CONNECT_STATE state) noexcept
    {
        switch (state) {
        case MediaConnectStateConnected:
            return NetworkMediaState::Connected;
        case MediaConnectStateDisconnected:
            return NetworkMediaState::Disconnected;
        case MediaConnectStateUnknown:
        default:
            return NetworkMediaState::Unknown;
        }
    }
};

class SteadyClock final : public ISteadyClock {
public:
    NetworkSteadyTimePoint now() noexcept override
    {
        return std::chrono::steady_clock::now();
    }
};

} // namespace

std::unique_ptr<INetworkTableGateway> makeNetworkTableGateway(
    std::unique_ptr<INetworkTableApi> api
)
{
    return std::make_unique<NetworkTableGateway>(std::move(api));
}

WindowsNetworkMetricProvider::WindowsNetworkMetricProvider()
    : WindowsNetworkMetricProvider(
          makeNetworkTableGateway(std::make_unique<GetIfTable2Api>()),
          std::make_unique<SteadyClock>()
      )
{
}

WindowsNetworkMetricProvider::WindowsNetworkMetricProvider(
    std::unique_ptr<INetworkTableGateway> tableGateway,
    std::unique_ptr<ISteadyClock> clock
)
    : tableGateway_(std::move(tableGateway)),
      clock_(std::move(clock))
{
    if (!tableGateway_ || !clock_) {
        throw std::invalid_argument("network metric provider requires all gateways");
    }
}

NetworkMetricBatch WindowsNetworkMetricProvider::collect(Snapshot::Timestamp timestamp)
{
    NetworkTableResult table = tableGateway_->read();
    if (table.status.category != NativeMetricCategory::Success) {
        clearBaseline();
        return unavailableBatch(
            availabilityFor(table.status.category),
            table.status,
            timestamp
        );
    }

    std::vector<NetworkInterfaceRow> structural;
    structural.reserve(table.rows.size());
    for (const NetworkInterfaceRow& current : table.rows) {
        if (isStructuralPhysical(current)) {
            structural.push_back(current);
        }
    }
    if (structural.empty()) {
        clearBaseline();
        return unavailableBatch(
            Availability::NotPresent,
            {NativeMetricCategory::NotPresent, table.status.nativeCode},
            timestamp
        );
    }

    std::ranges::sort(structural, {}, &NetworkInterfaceRow::luid);
    const auto duplicate = std::adjacent_find(
        structural.begin(),
        structural.end(),
        [](const NetworkInterfaceRow& left, const NetworkInterfaceRow& right) {
            return left.luid == right.luid;
        }
    );
    if (duplicate != structural.end()) {
        clearBaseline();
        return unavailableBatch(
            Availability::TemporarilyUnavailable,
            {NativeMetricCategory::TemporaryFailure, ERROR_INVALID_DATA},
            timestamp
        );
    }

    std::vector<NetworkInterfaceRow> active;
    active.reserve(structural.size());
    for (const NetworkInterfaceRow& current : structural) {
        if (isActive(current)) {
            active.push_back(current);
        }
    }
    if (active.empty()) {
        clearBaseline();
        return availableBatch(0.0, 0.0, table.status, timestamp);
    }

    const NetworkSteadyTimePoint now = clock_->now();
    if (!hasBaseline_) {
        replaceBaseline(std::move(active), now);
        return unavailableBatch(
            Availability::WarmingUp,
            {NativeMetricCategory::WarmingUp, table.status.nativeCode},
            timestamp
        );
    }

    bool resetBaseline = active.size() != baselineRows_.size();
    std::uint64_t receiveDelta = 0;
    std::uint64_t sendDelta = 0;
    if (!resetBaseline) {
        for (std::size_t index = 0; index < active.size(); ++index) {
            const NetworkInterfaceRow& current = active[index];
            const NetworkInterfaceRow& baseline = baselineRows_[index];
            if (current.luid != baseline.luid
                || current.inOctets < baseline.inOctets
                || current.outOctets < baseline.outOctets) {
                resetBaseline = true;
                break;
            }
            if (!addChecked(current.inOctets - baseline.inOctets, receiveDelta)
                || !addChecked(current.outOctets - baseline.outOctets, sendDelta)) {
                resetBaseline = true;
                break;
            }
        }
    }

    const double elapsed = std::chrono::duration<double>(now - baselineTime_).count();
    if (!std::isfinite(elapsed) || elapsed <= 0.0) {
        resetBaseline = true;
    }
    if (resetBaseline) {
        replaceBaseline(std::move(active), now);
        return unavailableBatch(
            Availability::WarmingUp,
            {NativeMetricCategory::WarmingUp, table.status.nativeCode},
            timestamp
        );
    }

    const double receiveRate = static_cast<double>(receiveDelta) / elapsed;
    const double sendRate = static_cast<double>(sendDelta) / elapsed;
    if (!std::isfinite(receiveRate)
        || !std::isfinite(sendRate)
        || receiveRate < 0.0
        || sendRate < 0.0
        || receiveRate > kMaximumByteRate
        || sendRate > kMaximumByteRate) {
        clearBaseline();
        return unavailableBatch(
            Availability::TemporarilyUnavailable,
            {NativeMetricCategory::TemporaryFailure, ERROR_INVALID_DATA},
            timestamp
        );
    }

    replaceBaseline(std::move(active), now);
    return availableBatch(receiveRate, sendRate, table.status, timestamp);
}

void WindowsNetworkMetricProvider::clearBaseline() noexcept
{
    baselineRows_.clear();
    baselineTime_ = NetworkSteadyTimePoint{};
    hasBaseline_ = false;
}

void WindowsNetworkMetricProvider::replaceBaseline(
    std::vector<NetworkInterfaceRow> rows,
    NetworkSteadyTimePoint time
)
{
    baselineRows_ = std::move(rows);
    baselineTime_ = time;
    hasBaseline_ = true;
}

} // namespace resource_monitor::win32

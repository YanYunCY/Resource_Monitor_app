#pragma once

#include "domain/MetricSample.h"
#include "domain/Snapshot.h"
#include "win32/NativeMetricStatus.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace resource_monitor::win32 {

enum class NetworkInterfaceType {
    Other,
    SoftwareLoopback,
    Tunnel
};

enum class NetworkOperationalState {
    Up,
    Other
};

enum class NetworkMediaState {
    Connected,
    Disconnected,
    Unknown
};

struct NetworkInterfaceRow final {
    std::uint64_t luid = 0;
    std::uint64_t inOctets = 0;
    std::uint64_t outOctets = 0;
    bool hardwareInterface = false;
    bool filterInterface = false;
    NetworkInterfaceType type = NetworkInterfaceType::Other;
    NetworkOperationalState operationalState = NetworkOperationalState::Other;
    NetworkMediaState mediaState = NetworkMediaState::Unknown;
};

struct NetworkTableResult final {
    NativeMetricStatus status;
    std::vector<NetworkInterfaceRow> rows;
};

class INetworkTableGateway {
public:
    virtual ~INetworkTableGateway() = default;
    virtual NetworkTableResult read() = 0;
};

using NetworkTableHandle = std::uintptr_t;

class INetworkTableApi {
public:
    virtual ~INetworkTableApi() = default;
    virtual std::uint32_t getTable(NetworkTableHandle& output) noexcept = 0;
    virtual std::vector<NetworkInterfaceRow> copyRows(NetworkTableHandle table) = 0;
    virtual void freeTable(NetworkTableHandle table) noexcept = 0;
};

[[nodiscard]] std::unique_ptr<INetworkTableGateway> makeNetworkTableGateway(
    std::unique_ptr<INetworkTableApi> api
);

using NetworkSteadyTimePoint = std::chrono::steady_clock::time_point;

class ISteadyClock {
public:
    virtual ~ISteadyClock() = default;
    virtual NetworkSteadyTimePoint now() noexcept = 0;
};

struct NetworkMetricBatch final {
    MetricSample receive;
    MetricSample send;
    NativeMetricStatus diagnostic;
};

class INetworkMetricProvider {
public:
    virtual ~INetworkMetricProvider() = default;
    virtual NetworkMetricBatch collect(Snapshot::Timestamp timestamp) = 0;
};

class WindowsNetworkMetricProvider final : public INetworkMetricProvider {
public:
    WindowsNetworkMetricProvider();
    WindowsNetworkMetricProvider(
        std::unique_ptr<INetworkTableGateway> tableGateway,
        std::unique_ptr<ISteadyClock> clock
    );

    NetworkMetricBatch collect(Snapshot::Timestamp timestamp) override;

private:
    void clearBaseline() noexcept;
    void replaceBaseline(
        std::vector<NetworkInterfaceRow> rows,
        NetworkSteadyTimePoint time
    );

    std::unique_ptr<INetworkTableGateway> tableGateway_;
    std::unique_ptr<ISteadyClock> clock_;
    std::vector<NetworkInterfaceRow> baselineRows_;
    NetworkSteadyTimePoint baselineTime_{};
    bool hasBaseline_ = false;
};

} // namespace resource_monitor::win32

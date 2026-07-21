#pragma once

#include "win32/WindowsCpuCollector.h"
#include "win32/WindowsDiskMetricProvider.h"
#include "win32/WindowsGpuMetricProvider.h"
#include "win32/WindowsNetworkMetricProvider.h"

#include <cstdint>
#include <memory>

namespace resource_monitor::win32 {

struct MemoryStatus final {
    std::uint64_t totalPhysical = 0;
    std::uint64_t availablePhysical = 0;
};

class IMemoryStatusGateway {
public:
    virtual ~IMemoryStatusGateway() = default;
    [[nodiscard]] virtual bool read(MemoryStatus& status) noexcept = 0;
};

class GlobalMemoryStatusGateway final : public IMemoryStatusGateway {
public:
    [[nodiscard]] bool read(MemoryStatus& status) noexcept override;
};

class WindowsResourceCollector final : public ICollector {
public:
    WindowsResourceCollector(
        std::unique_ptr<ISystemTimesGateway> systemTimesGateway,
        std::unique_ptr<IMemoryStatusGateway> memoryStatusGateway,
        std::unique_ptr<IDiskMetricProvider> diskMetricProvider,
        std::unique_ptr<INetworkMetricProvider> networkMetricProvider,
        std::unique_ptr<IGpuMetricProvider> gpuMetricProvider
    );

    [[nodiscard]] Snapshot collect() override;

private:
    WindowsCpuCollector cpuCollector_;
    std::unique_ptr<IMemoryStatusGateway> memoryStatusGateway_;
    std::unique_ptr<IDiskMetricProvider> diskMetricProvider_;
    std::unique_ptr<INetworkMetricProvider> networkMetricProvider_;
    std::unique_ptr<IGpuMetricProvider> gpuMetricProvider_;
};

} // namespace resource_monitor::win32

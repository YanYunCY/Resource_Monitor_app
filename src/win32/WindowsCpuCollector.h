#pragma once

#include "core/ICollector.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace resource_monitor::win32 {

struct SystemTimes final {
    std::uint64_t idle = 0;
    std::uint64_t kernel = 0;
    std::uint64_t user = 0;
};

class ISystemTimesGateway {
public:
    virtual ~ISystemTimesGateway() = default;
    [[nodiscard]] virtual bool read(SystemTimes& times) noexcept = 0;
};

class GetSystemTimesGateway final : public ISystemTimesGateway {
public:
    [[nodiscard]] bool read(SystemTimes& times) noexcept override;
};

class WindowsCpuCollector final : public ICollector {
public:
    explicit WindowsCpuCollector(std::unique_ptr<ISystemTimesGateway> gateway);

    [[nodiscard]] Snapshot collect() override;

private:
    std::unique_ptr<ISystemTimesGateway> gateway_;
    std::optional<SystemTimes> baseline_;
    std::uint64_t sequence_ = 0;
};

} // namespace resource_monitor::win32

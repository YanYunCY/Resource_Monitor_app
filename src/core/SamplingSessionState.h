#pragma once

#include <cstdint>
#include <optional>

namespace resource_monitor {

enum class SamplingSessionPhase {
    NotStarted,
    Running,
    Stopped,
    Restarting,
};

[[nodiscard]] constexpr std::uint64_t nextSamplingGeneration(
    std::uint64_t current
) noexcept
{
    const auto next = current + 1;
    return next == 0 ? 1 : next;
}

class SamplingSessionState final {
public:
    [[nodiscard]] std::uint64_t beginInitial();
    [[nodiscard]] std::optional<std::uint64_t> beginRestart() noexcept;
    [[nodiscard]] bool markStopped(std::uint64_t generation) noexcept;
    [[nodiscard]] bool acceptSnapshot(std::uint64_t generation) noexcept;

    [[nodiscard]] std::uint64_t activeGeneration() const noexcept;
    [[nodiscard]] SamplingSessionPhase phase() const noexcept;
    [[nodiscard]] bool presentsStopped() const noexcept;

private:
    std::uint64_t activeGeneration_ = 0;
    SamplingSessionPhase phase_ = SamplingSessionPhase::NotStarted;
};

} // namespace resource_monitor

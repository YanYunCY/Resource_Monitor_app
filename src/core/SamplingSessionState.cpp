#include "core/SamplingSessionState.h"

namespace resource_monitor {

std::uint64_t SamplingSessionState::beginInitial()
{
    if (phase_ == SamplingSessionPhase::NotStarted) {
        activeGeneration_ = nextSamplingGeneration(activeGeneration_);
        phase_ = SamplingSessionPhase::Running;
    }
    return activeGeneration_;
}

std::optional<std::uint64_t> SamplingSessionState::beginRestart() noexcept
{
    if (phase_ != SamplingSessionPhase::Stopped) {
        return std::nullopt;
    }

    activeGeneration_ = nextSamplingGeneration(activeGeneration_);
    phase_ = SamplingSessionPhase::Restarting;
    return activeGeneration_;
}

bool SamplingSessionState::markStopped(std::uint64_t generation) noexcept
{
    if (phase_ == SamplingSessionPhase::NotStarted
        || generation == 0
        || generation != activeGeneration_) {
        return false;
    }

    phase_ = SamplingSessionPhase::Stopped;
    return true;
}

bool SamplingSessionState::acceptSnapshot(std::uint64_t generation) noexcept
{
    if (generation == 0 || generation != activeGeneration_) {
        return false;
    }

    if (phase_ == SamplingSessionPhase::Restarting) {
        phase_ = SamplingSessionPhase::Running;
        return true;
    }
    return phase_ == SamplingSessionPhase::Running;
}

std::uint64_t SamplingSessionState::activeGeneration() const noexcept
{
    return activeGeneration_;
}

SamplingSessionPhase SamplingSessionState::phase() const noexcept
{
    return phase_;
}

bool SamplingSessionState::presentsStopped() const noexcept
{
    return phase_ == SamplingSessionPhase::Stopped
        || phase_ == SamplingSessionPhase::Restarting;
}

} // namespace resource_monitor

#include "core/SnapshotMailbox.h"

#include <utility>

namespace resource_monitor {

std::optional<SnapshotMailbox::NotificationTicket> SnapshotMailbox::publish(
    Snapshot snapshot,
    std::uint64_t sourceGeneration
)
{
    std::lock_guard lock(mutex_);
    const bool sourceChanged = latest_
        && latest_->sourceGeneration != sourceGeneration;
    latest_.emplace(Envelope{sourceGeneration, std::move(snapshot)});

    if (notificationPending_ && !sourceChanged) {
        return std::nullopt;
    }

    notificationPending_ = true;
    pendingGeneration_ = ++nextGeneration_;
    return NotificationTicket{pendingGeneration_};
}

std::optional<Snapshot> SnapshotMailbox::takeLatest(std::uint64_t sourceGeneration)
{
    std::lock_guard lock(mutex_);
    if (!latest_ || latest_->sourceGeneration != sourceGeneration) {
        return std::nullopt;
    }

    notificationPending_ = false;
    auto snapshot = std::move(latest_->snapshot);
    latest_.reset();
    return snapshot;
}

void SnapshotMailbox::discard(std::uint64_t sourceGeneration) noexcept
{
    std::lock_guard lock(mutex_);
    if (!latest_ || latest_->sourceGeneration != sourceGeneration) {
        return;
    }

    latest_.reset();
    notificationPending_ = false;
}

void SnapshotMailbox::notificationFailed(NotificationTicket ticket) noexcept
{
    std::lock_guard lock(mutex_);
    if (notificationPending_ && ticket.generation == pendingGeneration_) {
        notificationPending_ = false;
    }
}

} // namespace resource_monitor

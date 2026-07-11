#include "core/SnapshotMailbox.h"

#include <utility>

namespace resource_monitor {

std::optional<SnapshotMailbox::NotificationTicket> SnapshotMailbox::publish(Snapshot snapshot)
{
    std::lock_guard lock(mutex_);
    latest_ = std::move(snapshot);

    if (notificationPending_) {
        return std::nullopt;
    }

    notificationPending_ = true;
    pendingGeneration_ = ++nextGeneration_;
    return NotificationTicket{pendingGeneration_};
}

std::optional<Snapshot> SnapshotMailbox::takeLatest()
{
    std::lock_guard lock(mutex_);
    notificationPending_ = false;

    if (!latest_) {
        return std::nullopt;
    }

    auto latest = std::move(latest_);
    latest_.reset();
    return latest;
}

void SnapshotMailbox::notificationFailed(NotificationTicket ticket) noexcept
{
    std::lock_guard lock(mutex_);
    if (notificationPending_ && ticket.generation == pendingGeneration_) {
        notificationPending_ = false;
    }
}

} // namespace resource_monitor

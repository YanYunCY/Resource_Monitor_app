#pragma once

#include "domain/Snapshot.h"

#include <cstdint>
#include <mutex>
#include <optional>

namespace resource_monitor {

class SnapshotMailbox final {
public:
    struct NotificationTicket final {
        std::uint64_t generation;
        friend bool operator==(
            const NotificationTicket&,
            const NotificationTicket&
        ) = default;
    };

    [[nodiscard]] std::optional<NotificationTicket> publish(Snapshot snapshot);
    [[nodiscard]] std::optional<Snapshot> takeLatest();
    void notificationFailed(NotificationTicket ticket) noexcept;

private:
    std::mutex mutex_;
    std::optional<Snapshot> latest_;
    bool notificationPending_ = false;
    std::uint64_t pendingGeneration_ = 0;
    std::uint64_t nextGeneration_ = 0;
};

} // namespace resource_monitor

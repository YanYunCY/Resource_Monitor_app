#include "core/SnapshotMailbox.h"
#include "TestSupport.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace {

resource_monitor::Snapshot makeSnapshot(std::uint64_t sequence)
{
    return resource_monitor::Snapshot(
        sequence,
        resource_monitor::Snapshot::Timestamp{},
        std::vector<resource_monitor::MetricSample>{}
    );
}

} // namespace

int main()
{
    using resource_monitor::SnapshotMailbox;

    {
        SnapshotMailbox mailbox;

        const auto first = mailbox.publish(makeSnapshot(1));
        test::require(first.has_value(), "first publish must request notification");
        test::require(!mailbox.publish(makeSnapshot(2)).has_value(),
                      "pending publications must be coalesced");

        auto latest = mailbox.takeLatest();
        test::require(latest && latest->sequence() == 2,
                      "mailbox must retain only the newest snapshot");
        test::require(!mailbox.takeLatest().has_value(),
                      "taking the latest snapshot must empty the mailbox");

        const auto rearmed = mailbox.publish(makeSnapshot(3));
        test::require(rearmed.has_value(),
                      "consuming a snapshot must re-arm notification");
        test::require(*rearmed != *first,
                      "re-armed notification must use a new generation");
    }

    {
        SnapshotMailbox mailbox;

        const auto failedTicket = mailbox.publish(makeSnapshot(20));
        test::require(failedTicket.has_value(),
                      "publish before notification failure must return a ticket");
        test::require(!mailbox.publish(makeSnapshot(21)).has_value(),
                      "newest snapshot must coalesce while notification is pending");

        mailbox.notificationFailed(*failedTicket);

        auto latest = mailbox.takeLatest();
        test::require(latest && latest->sequence() == 21,
                      "notification failure must preserve the existing latest snapshot");
    }

    {
        SnapshotMailbox mailbox;

        const auto failedTicket = mailbox.publish(makeSnapshot(30));
        test::require(failedTicket.has_value(),
                      "publish before re-arm test must return a ticket");
        mailbox.notificationFailed(*failedTicket);

        const auto retryTicket = mailbox.publish(makeSnapshot(31));
        test::require(retryTicket.has_value(),
                      "current notification failure must re-arm the next publish");
        test::require(*retryTicket != *failedTicket,
                      "re-armed publication must use a new generation");
    }

    {
        SnapshotMailbox mailbox;

        const auto ticketA = mailbox.publish(makeSnapshot(10));
        test::require(ticketA.has_value(), "initial generation must return a ticket");
        test::require(mailbox.takeLatest().has_value(),
                      "initial generation must be consumable");

        const auto ticketB = mailbox.publish(makeSnapshot(11));
        test::require(ticketB.has_value(), "new generation must return a ticket");
        test::require(*ticketB != *ticketA,
                      "new pending generation must differ from the old generation");

        mailbox.notificationFailed(*ticketA);
        test::require(!mailbox.publish(makeSnapshot(12)).has_value(),
                      "stale ticket must not clear the current notification");

        mailbox.notificationFailed(*ticketB);
        const auto ticketC = mailbox.publish(makeSnapshot(13));
        test::require(ticketC.has_value(),
                      "current failed ticket must re-arm notification");
        auto latest = mailbox.takeLatest();
        test::require(latest && latest->sequence() == 13,
                      "re-armed publication must retain only the newest snapshot");
    }

    return EXIT_SUCCESS;
}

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

    {
        SnapshotMailbox mailbox;
        constexpr std::uint64_t oldGeneration = 7;
        constexpr std::uint64_t newGeneration = 8;

        const auto oldTicket = mailbox.publish(makeSnapshot(40), oldGeneration);
        test::require(oldTicket.has_value(),
                      "the old source generation must request a notification");
        const auto newTicket = mailbox.publish(makeSnapshot(41), newGeneration);
        test::require(newTicket.has_value() && *newTicket != *oldTicket,
                      "a new source generation must replace an old pending notification");
        test::require(!mailbox.takeLatest(oldGeneration).has_value(),
                      "a delayed old-generation notification must not take new data");
        mailbox.discard(oldGeneration);
        mailbox.notificationFailed(*oldTicket);
        test::require(!mailbox.publish(makeSnapshot(42), newGeneration).has_value(),
                      "all delayed old events must preserve the new pending notification");

        auto newSnapshot = mailbox.takeLatest(newGeneration);
        test::require(newSnapshot && newSnapshot->sequence() == 42,
                      "the new generation must consume its preserved latest payload");
    }

    {
        SnapshotMailbox mailbox;
        constexpr std::uint64_t activeGeneration = 11;

        test::require(mailbox.publish(makeSnapshot(50), activeGeneration).has_value(),
                      "discard setup must publish an active-generation payload");
        mailbox.discard(activeGeneration - 1);
        test::require(!mailbox.publish(makeSnapshot(51), activeGeneration).has_value(),
                      "discarding another generation must preserve active pending state");
        mailbox.discard(activeGeneration);
        test::require(mailbox.publish(makeSnapshot(52), activeGeneration).has_value(),
                      "discarding the active generation must drain and re-arm it");
        auto latest = mailbox.takeLatest(activeGeneration);
        test::require(latest && latest->sequence() == 52,
                      "the re-armed active generation must remain consumable");
    }

    return EXIT_SUCCESS;
}

#include "core/SamplingSessionState.h"
#include "TestSupport.h"

#include <cstdint>
#include <limits>

int main()
{
    using resource_monitor::SamplingSessionPhase;
    using resource_monitor::SamplingSessionState;
    using resource_monitor::nextSamplingGeneration;

    test::require(nextSamplingGeneration(0) == 1,
                  "the first sampling generation must be non-zero");
    test::require(nextSamplingGeneration(41) == 42,
                  "ordinary sampling generations must increment");
    test::require(
        nextSamplingGeneration(std::numeric_limits<std::uint64_t>::max()) == 1,
        "sampling generation wrap must skip zero"
    );

    SamplingSessionState session;
    test::require(session.phase() == SamplingSessionPhase::NotStarted,
                  "a sampling session must begin in NotStarted");
    test::require(session.activeGeneration() == 0,
                  "NotStarted must not claim an active generation");
    test::require(!session.presentsStopped(),
                  "NotStarted must not present a sampling failure");
    test::require(!session.acceptSnapshot(1),
                  "NotStarted must reject snapshots");
    test::require(!session.markStopped(1),
                  "NotStarted must reject failure notifications");
    test::require(!session.beginRestart().has_value(),
                  "retry must be rejected before a stopped state exists");

    const auto initialGeneration = session.beginInitial();
    test::require(initialGeneration != 0,
                  "initial sampling must allocate a non-zero generation");
    test::require(session.activeGeneration() == initialGeneration,
                  "initial sampling must publish its active generation");
    test::require(session.phase() == SamplingSessionPhase::Running,
                  "initial sampling must enter Running");
    test::require(session.acceptSnapshot(initialGeneration),
                  "Running must accept its active generation snapshots");
    test::require(!session.beginRestart().has_value(),
                  "retry must be rejected while sampling is running");

    test::require(session.markStopped(initialGeneration),
                  "the active generation failure must stop sampling");
    test::require(session.phase() == SamplingSessionPhase::Stopped,
                  "an active failure must enter Stopped");
    test::require(session.presentsStopped(),
                  "Stopped must latch the stopped presentation");
    test::require(!session.acceptSnapshot(initialGeneration),
                  "late same-generation snapshots must not clear Stopped");
    test::require(session.markStopped(initialGeneration),
                  "duplicate active-generation failures must be idempotent");
    test::require(session.phase() == SamplingSessionPhase::Stopped,
                  "duplicate failures must preserve the stopped latch");

    const auto restartedGeneration = session.beginRestart();
    test::require(restartedGeneration.has_value(),
                  "Stopped must allow one manual restart");
    test::require(*restartedGeneration != 0
                      && *restartedGeneration != initialGeneration,
                  "restart must allocate a new non-zero generation");
    test::require(session.phase() == SamplingSessionPhase::Restarting,
                  "manual restart must enter Restarting");
    test::require(session.presentsStopped(),
                  "Restarting must preserve stopped presentation until a fresh snapshot");
    test::require(!session.beginRestart().has_value(),
                  "duplicate restart must be rejected");
    test::require(!session.acceptSnapshot(initialGeneration),
                  "an old-generation snapshot must be rejected during restart");
    test::require(!session.markStopped(initialGeneration),
                  "an old-generation failure must not stop the new generation");
    test::require(session.phase() == SamplingSessionPhase::Restarting,
                  "old-generation events must not change Restarting");

    test::require(session.acceptSnapshot(*restartedGeneration),
                  "the first fresh restart snapshot must be accepted");
    test::require(session.phase() == SamplingSessionPhase::Running,
                  "the first fresh restart snapshot must enter Running");
    test::require(!session.presentsStopped(),
                  "fresh recovery must clear the stopped presentation");
    test::require(!session.acceptSnapshot(initialGeneration),
                  "Running must continue to reject old-generation snapshots");
    test::require(!session.markStopped(initialGeneration),
                  "Running must continue to reject old-generation failures");
    test::require(session.phase() == SamplingSessionPhase::Running
                      && !session.presentsStopped(),
                  "old-generation events must not disturb recovered Running state");
    test::require(session.beginInitial() == *restartedGeneration,
                  "repeated initial start must not allocate another generation");
    test::require(session.phase() == SamplingSessionPhase::Running,
                  "repeated initial start must not change Running state");

    test::require(session.markStopped(*restartedGeneration),
                  "the recovered active generation may later fail");
    const auto failedRestartGeneration = session.beginRestart();
    test::require(failedRestartGeneration.has_value(),
                  "a later stopped generation must remain retryable");
    test::require(session.markStopped(*failedRestartGeneration),
                  "restart startup failure must be accepted for the new generation");
    test::require(session.phase() == SamplingSessionPhase::Stopped,
                  "restart startup failure must return to Stopped");
    test::require(session.presentsStopped(),
                  "restart startup failure must keep stopped presentation visible");

    return EXIT_SUCCESS;
}

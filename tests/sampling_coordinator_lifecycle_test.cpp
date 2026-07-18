#include "core/SamplingCoordinator.h"
#include "core/SyntheticCollector.h"
#include "TestSupport.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace resource_monitor {

struct SamplingCoordinatorTestAccess final {
    static bool waitUntilJoinInProgress(
        SamplingCoordinator& coordinator,
        std::chrono::milliseconds timeout
    )
    {
        std::unique_lock lock(coordinator.workerMutex_);
        return coordinator.workerChanged_.wait_for(
            lock,
            timeout,
            [&coordinator] { return coordinator.joinInProgress_; }
        );
    }
};

} // namespace resource_monitor

int main()
{
    using namespace std::chrono_literals;
    using namespace resource_monitor;

    {
        SamplingCoordinator neverStarted(
            std::make_unique<SyntheticCollector>(),
            SamplingIntervals{10ms, 80ms},
            [](Snapshot) {}
        );
    }

    std::mutex mutex;
    std::condition_variable callbackChanged;
    bool callbackEntered = false;
    bool releaseCallback = false;
    std::atomic<std::size_t> callbackCount = 0;
    std::atomic<int> stopReturned = 0;
    std::atomic<bool> callbackStopRequestReturned = false;
    std::atomic<bool> callbackStartReturned = false;
    SamplingCoordinator* coordinatorAddress = nullptr;

    SamplingCoordinator coordinator(
        std::make_unique<SyntheticCollector>(),
        SamplingIntervals{10ms, 80ms},
        [&](Snapshot) {
            callbackCount.fetch_add(1, std::memory_order_relaxed);

            std::unique_lock lock(mutex);
            callbackEntered = true;
            callbackChanged.notify_all();
            callbackChanged.wait(lock, [&] { return releaseCallback; });
            lock.unlock();
            coordinatorAddress->requestStop();
            callbackStopRequestReturned.store(true, std::memory_order_release);
            coordinatorAddress->start(true);
            callbackStartReturned.store(true, std::memory_order_release);
        }
    );
    coordinatorAddress = &coordinator;

    coordinator.start(false);

    {
        std::unique_lock lock(mutex);
        const bool entered = callbackChanged.wait_for(
            lock,
            1s,
            [&] { return callbackEntered; }
        );
        test::require(entered, "sampling callback must enter before stop is tested");
    }

    const auto stopCoordinator = [&] {
        coordinator.stop();
        stopReturned.fetch_add(1, std::memory_order_release);
    };
    std::thread firstStopper(stopCoordinator);
    std::thread secondStopper(stopCoordinator);

    test::require(
        SamplingCoordinatorTestAccess::waitUntilJoinInProgress(coordinator, 1s),
        "a stopper must begin joining before the callback is released"
    );
    test::require(stopReturned.load(std::memory_order_acquire) == 0,
                  "concurrent stops must both wait for an in-flight callback");

    {
        std::scoped_lock lock(mutex);
        releaseCallback = true;
    }
    callbackChanged.notify_all();
    firstStopper.join();
    secondStopper.join();

    test::require(stopReturned.load(std::memory_order_acquire) == 2,
                  "both concurrent stops must return after the callback completes");
    test::require(callbackStopRequestReturned.load(std::memory_order_acquire),
                  "worker callback must re-enter requestStop without deadlocking join");
    test::require(callbackStartReturned.load(std::memory_order_acquire),
                  "worker callback must re-enter start without deadlocking join");
    test::require(!coordinator.running(),
                  "stop must leave the coordinator stopped");

    const auto countAfterStop = callbackCount.load(std::memory_order_relaxed);
    coordinator.setForeground(true);
    std::this_thread::sleep_for(120ms);
    test::require(callbackCount.load(std::memory_order_relaxed) == countAfterStop,
                  "no callback may begin after stop returns");

    coordinator.stop();
    test::require(callbackCount.load(std::memory_order_relaxed) == countAfterStop,
                  "repeated stop must be safe and must not publish callbacks");

    return EXIT_SUCCESS;
}

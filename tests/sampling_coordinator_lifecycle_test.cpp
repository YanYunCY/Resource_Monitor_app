#include "core/SamplingCoordinator.h"
#include "core/SyntheticCollector.h"
#include "TestSupport.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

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
    std::atomic<bool> stopperStarted = false;
    std::atomic<bool> stopReturned = false;

    SamplingCoordinator coordinator(
        std::make_unique<SyntheticCollector>(),
        SamplingIntervals{10ms, 80ms},
        [&](Snapshot) {
            callbackCount.fetch_add(1, std::memory_order_relaxed);

            std::unique_lock lock(mutex);
            callbackEntered = true;
            callbackChanged.notify_all();
            callbackChanged.wait(lock, [&] { return releaseCallback; });
        }
    );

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

    std::thread stopper([&] {
        stopperStarted.store(true, std::memory_order_release);
        coordinator.stop();
        stopReturned.store(true, std::memory_order_release);
    });

    const auto stopperDeadline = std::chrono::steady_clock::now() + 1s;
    while (!stopperStarted.load(std::memory_order_acquire)
           && std::chrono::steady_clock::now() < stopperDeadline) {
        std::this_thread::yield();
    }
    test::require(stopperStarted.load(std::memory_order_acquire),
                  "stopper thread must start before the blocking assertion");

    std::this_thread::sleep_for(20ms);
    test::require(!stopReturned.load(std::memory_order_acquire),
                  "stop must wait for an in-flight callback");

    {
        std::scoped_lock lock(mutex);
        releaseCallback = true;
    }
    callbackChanged.notify_all();
    stopper.join();

    test::require(stopReturned.load(std::memory_order_acquire),
                  "stop must return after the callback completes");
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

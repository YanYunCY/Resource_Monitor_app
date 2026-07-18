#include "core/ICollector.h"
#include "core/SamplingCoordinator.h"
#include "core/SyntheticCollector.h"
#include "TestSupport.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {

using namespace std::chrono_literals;
using resource_monitor::SamplingCoordinator;
using resource_monitor::SamplingIntervals;
using resource_monitor::Snapshot;

class ThrowingCollector final : public resource_monitor::ICollector {
public:
    [[nodiscard]] Snapshot collect() override
    {
        throw std::runtime_error("collector failure");
    }
};

class BlockingThrowCollector final : public resource_monitor::ICollector {
public:
    [[nodiscard]] Snapshot collect() override
    {
        std::unique_lock lock(mutex_);
        entered_ = true;
        changed_.notify_all();
        changed_.wait(lock, [this] { return release_; });
        throw std::runtime_error("collector failure after stop request");
    }

    void waitUntilEntered()
    {
        std::unique_lock lock(mutex_);
        test::require(changed_.wait_for(lock, 1s, [this] { return entered_; }),
                      "blocking collector must enter before stop is requested");
    }

    void release()
    {
        {
            std::scoped_lock lock(mutex_);
            release_ = true;
        }
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool entered_ = false;
    bool release_ = false;
};

void waitUntilStopped(SamplingCoordinator& coordinator)
{
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (coordinator.running() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    test::require(!coordinator.running(),
                  "faulted coordinator must stop within the test deadline");
}

void testCollectorExceptionNotifiesExactlyOnce()
{
    const std::thread::id callerThread = std::this_thread::get_id();
    std::thread::id failureThread;
    std::atomic<int> failureCount = 0;
    std::atomic<bool> failureSawRunning = false;
    std::atomic<bool> setForegroundReturned = false;
    SamplingCoordinator* coordinatorAddress = nullptr;

    SamplingCoordinator coordinator(
        std::make_unique<ThrowingCollector>(),
        SamplingIntervals{10ms, 20ms},
        [](Snapshot) {},
        [&] {
            failureThread = std::this_thread::get_id();
            failureCount.fetch_add(1, std::memory_order_relaxed);
            failureSawRunning.store(coordinatorAddress->running(), std::memory_order_relaxed);
            coordinatorAddress->setForeground(true);
            setForegroundReturned.store(true, std::memory_order_relaxed);
        }
    );
    coordinatorAddress = &coordinator;

    coordinator.start(false);
    waitUntilStopped(coordinator);
    coordinator.stop();

    test::require(failureCount.load(std::memory_order_relaxed) == 1,
                  "collector exception must notify exactly once");
    test::require(failureThread != callerThread,
                  "failure callback must run on the worker thread");
    test::require(failureSawRunning.load(std::memory_order_relaxed),
                  "failure callback must run before stopped state is published");
    test::require(setForegroundReturned.load(std::memory_order_relaxed),
                  "failure callback must call setForeground without deadlocking");
}

void testSnapshotCallbackExceptionNotifiesExactlyOnce()
{
    std::atomic<int> failureCount = 0;
    SamplingCoordinator coordinator(
        std::make_unique<resource_monitor::SyntheticCollector>(),
        SamplingIntervals{10ms, 20ms},
        [](Snapshot) { throw std::runtime_error("snapshot callback failure"); },
        [&] { failureCount.fetch_add(1, std::memory_order_relaxed); }
    );

    coordinator.start(false);
    waitUntilStopped(coordinator);
    coordinator.stop();
    test::require(failureCount.load(std::memory_order_relaxed) == 1,
                  "Snapshot callback exception must notify exactly once");
}

void testThrowingFailureCallbackIsContained()
{
    std::atomic<int> failureCount = 0;
    SamplingCoordinator coordinator(
        std::make_unique<ThrowingCollector>(),
        SamplingIntervals{10ms, 20ms},
        [](Snapshot) {},
        [&] {
            failureCount.fetch_add(1, std::memory_order_relaxed);
            throw std::runtime_error("failure callback failure");
        }
    );

    coordinator.start(false);
    waitUntilStopped(coordinator);
    coordinator.stop();
    test::require(failureCount.load(std::memory_order_relaxed) == 1,
                  "throwing failure callback must still be invoked exactly once");
}

void testAbsentFailureCallbackIsSafe()
{
    SamplingCoordinator coordinator(
        std::make_unique<ThrowingCollector>(),
        SamplingIntervals{10ms, 20ms},
        [](Snapshot) {}
    );
    coordinator.start(false);
    waitUntilStopped(coordinator);
    coordinator.stop();
}

void testCleanStopDoesNotNotify()
{
    std::mutex mutex;
    std::condition_variable changed;
    bool sampled = false;
    std::atomic<int> failureCount = 0;
    SamplingCoordinator coordinator(
        std::make_unique<resource_monitor::SyntheticCollector>(),
        SamplingIntervals{10ms, 20ms},
        [&](Snapshot) {
            {
                std::scoped_lock lock(mutex);
                sampled = true;
            }
            changed.notify_all();
        },
        [&] { failureCount.fetch_add(1, std::memory_order_relaxed); }
    );

    coordinator.start(false);
    {
        std::unique_lock lock(mutex);
        test::require(changed.wait_for(lock, 1s, [&] { return sampled; }),
                      "clean-stop setup must publish a sample");
    }
    coordinator.stop();
    test::require(failureCount.load(std::memory_order_relaxed) == 0,
                  "clean stop must not report sampling failure");
}

void testStopRequestWinsInFlightException()
{
    auto collector = std::make_unique<BlockingThrowCollector>();
    BlockingThrowCollector* collectorAddress = collector.get();
    std::atomic<int> failureCount = 0;
    SamplingCoordinator coordinator(
        std::move(collector),
        SamplingIntervals{10ms, 20ms},
        [](Snapshot) {},
        [&] { failureCount.fetch_add(1, std::memory_order_relaxed); }
    );

    coordinator.start(false);
    collectorAddress->waitUntilEntered();
    coordinator.requestStop();
    collectorAddress->release();
    coordinator.stop();

    test::require(!coordinator.running(),
                  "stop request followed by in-flight throw must still join");
    test::require(failureCount.load(std::memory_order_relaxed) == 0,
                  "requested stop must suppress an in-flight exception notification");
}

} // namespace

int main()
{
    testCollectorExceptionNotifiesExactlyOnce();
    testSnapshotCallbackExceptionNotifiesExactlyOnce();
    testThrowingFailureCallbackIsContained();
    testAbsentFailureCallbackIsSafe();
    testCleanStopDoesNotNotify();
    testStopRequestWinsInFlightException();
    return EXIT_SUCCESS;
}

#include "core/SamplingCoordinator.h"
#include "core/SyntheticCollector.h"
#include "TestSupport.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

int main()
{
    using namespace std::chrono_literals;
    using namespace resource_monitor;

    std::mutex mutex;
    std::condition_variable samplesChanged;
    std::size_t sampleCount = 0;

    SamplingCoordinator coordinator(
        std::make_unique<SyntheticCollector>(),
        SamplingIntervals{10ms, 80ms},
        [&](Snapshot) {
            {
                std::scoped_lock lock(mutex);
                ++sampleCount;
            }
            samplesChanged.notify_all();
        }
    );

    coordinator.start(false);

    {
        std::unique_lock lock(mutex);
        const bool receivedBackgroundSample = samplesChanged.wait_for(
            lock,
            250ms,
            [&] { return sampleCount >= 1; }
        );
        test::require(receivedBackgroundSample,
                      "background sampling must publish without blocking the caller");
    }

    const auto beforeForeground = [&] {
        std::scoped_lock lock(mutex);
        return sampleCount;
    }();

    coordinator.setForeground(true);

    {
        std::unique_lock lock(mutex);
        const bool accelerated = samplesChanged.wait_for(
            lock,
            150ms,
            [&] { return sampleCount >= beforeForeground + 3; }
        );
        test::require(accelerated,
                      "foreground visibility must switch to the faster interval promptly");
    }

    coordinator.stop();
    test::require(!coordinator.running(),
                  "stop must join the sampling worker");

    return EXIT_SUCCESS;
}

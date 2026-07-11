#include "core/ICollector.h"
#include "core/SamplingCoordinator.h"
#include "TestSupport.h"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

class ThrowingCollector final : public resource_monitor::ICollector {
public:
    [[nodiscard]] resource_monitor::Snapshot collect() override
    {
        throw std::runtime_error("collector failure");
    }
};

} // namespace

int main()
{
    using namespace std::chrono_literals;
    using namespace resource_monitor;

    SamplingCoordinator coordinator(
        std::make_unique<ThrowingCollector>(),
        SamplingIntervals{10ms, 20ms},
        [](Snapshot) {}
    );

    coordinator.start(false);

    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (coordinator.running() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }

    test::require(!coordinator.running(),
                  "collector exceptions must stop the worker without terminating the process");
    coordinator.stop();

    return 0;
}

#pragma once

#include "core/ICollector.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace resource_monitor {

struct SamplingIntervals {
    std::chrono::milliseconds foreground;
    std::chrono::milliseconds background;
};

class SamplingCoordinator final {
public:
    using SnapshotCallback = std::function<void(Snapshot)>;

    SamplingCoordinator(
        std::unique_ptr<ICollector> collector,
        SamplingIntervals intervals,
        SnapshotCallback callback
    );
    ~SamplingCoordinator();

    SamplingCoordinator(const SamplingCoordinator&) = delete;
    SamplingCoordinator& operator=(const SamplingCoordinator&) = delete;

    void start(bool foreground);
    void setForeground(bool foreground);
    void stop();

    [[nodiscard]] bool running() const;

private:
    void run(std::stop_token stopToken);

    std::unique_ptr<ICollector> collector_;
    SamplingIntervals intervals_;
    SnapshotCallback callback_;

    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::jthread worker_;
    bool foreground_ = false;
    bool wakeRequested_ = false;
    bool running_ = false;
};

} // namespace resource_monitor

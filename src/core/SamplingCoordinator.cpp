#include "core/SamplingCoordinator.h"

#include <utility>

namespace resource_monitor {

SamplingCoordinator::SamplingCoordinator(
    std::unique_ptr<ICollector> collector,
    SamplingIntervals intervals,
    SnapshotCallback callback
)
    : collector_(std::move(collector)),
      intervals_(intervals),
      callback_(std::move(callback))
{
}

SamplingCoordinator::~SamplingCoordinator()
{
    stop();
}

void SamplingCoordinator::start(bool foreground)
{
    std::scoped_lock lock(mutex_);
    if (running_) {
        return;
    }

    foreground_ = foreground;
    wakeRequested_ = false;
    running_ = true;
    try {
        worker_ = std::jthread([this](std::stop_token stopToken) {
            run(stopToken);
        });
    } catch (...) {
        running_ = false;
        throw;
    }
}

void SamplingCoordinator::setForeground(bool foreground)
{
    {
        std::scoped_lock lock(mutex_);
        if (foreground_ == foreground) {
            return;
        }
        foreground_ = foreground;
        wakeRequested_ = true;
    }
    condition_.notify_all();
}

void SamplingCoordinator::stop()
{
    if (!worker_.joinable()) {
        return;
    }

    worker_.request_stop();
    condition_.notify_all();
    worker_.join();
}

bool SamplingCoordinator::running() const
{
    std::scoped_lock lock(mutex_);
    return running_;
}

void SamplingCoordinator::run(std::stop_token stopToken)
{
    try {
        while (!stopToken.stop_requested()) {
            callback_(collector_->collect());

            std::unique_lock lock(mutex_);
            const auto interval = foreground_ ? intervals_.foreground : intervals_.background;
            wakeRequested_ = false;
            condition_.wait_for(lock, interval, [this, stopToken] {
                return wakeRequested_ || stopToken.stop_requested();
            });
        }
    } catch (...) {
    }

    std::scoped_lock lock(mutex_);
    running_ = false;
}

} // namespace resource_monitor

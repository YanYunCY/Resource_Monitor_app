#include "core/SamplingCoordinator.h"

#include <utility>

namespace resource_monitor {

thread_local SamplingCoordinator* SamplingCoordinator::activeWorker_ = nullptr;

SamplingCoordinator::SamplingCoordinator(
    std::unique_ptr<ICollector> collector,
    SamplingIntervals intervals,
    SnapshotCallback callback,
    FailureCallback failureCallback
)
    : collector_(std::move(collector)),
      intervals_(intervals),
      callback_(std::move(callback)),
      failureCallback_(std::move(failureCallback))
{
}

SamplingCoordinator::~SamplingCoordinator()
{
    stop();
}

void SamplingCoordinator::start(bool foreground)
{
    std::unique_lock workerLock(workerMutex_);
    if (activeWorker_ == this) {
        return;
    }
    workerChanged_.wait(workerLock, [this] { return !joinInProgress_; });
    std::scoped_lock lock(mutex_);
    if (running_) {
        return;
    }

    foreground_ = foreground;
    wakeRequested_ = false;
    running_ = true;
    try {
        worker_ = std::jthread([this](std::stop_token stopToken) {
            activeWorker_ = this;
            run(stopToken);
            activeWorker_ = nullptr;
        });
        workerStopSource_ = worker_.get_stop_source();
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

void SamplingCoordinator::requestStop() noexcept
{
    std::stop_source stopSource;
    {
        std::scoped_lock workerLock(workerMutex_);
        if (joinInProgress_) {
            stopSource = workerStopSource_;
        } else if (!worker_.joinable()) {
            return;
        } else {
            stopSource = workerStopSource_;
        }
    }

    stopSource.request_stop();
    condition_.notify_all();
}

void SamplingCoordinator::stop()
{
    std::stop_source stopSource;
    {
        std::unique_lock workerLock(workerMutex_);
        if (activeWorker_ == this) {
            stopSource = workerStopSource_;
            workerLock.unlock();
            stopSource.request_stop();
            condition_.notify_all();
            return;
        }
        if (joinInProgress_) {
            stopSource = workerStopSource_;
            workerLock.unlock();
            stopSource.request_stop();
            condition_.notify_all();
            workerLock.lock();
            workerChanged_.wait(workerLock, [this] { return !joinInProgress_; });
            return;
        }
        if (!worker_.joinable()) {
            return;
        }
        stopSource = workerStopSource_;
        joinInProgress_ = true;
    }

    workerChanged_.notify_all();
    stopSource.request_stop();
    condition_.notify_all();
    worker_.join();

    {
        std::scoped_lock workerLock(workerMutex_);
        workerStopSource_ = {};
        joinInProgress_ = false;
    }
    workerChanged_.notify_all();
}

bool SamplingCoordinator::running() const
{
    std::scoped_lock lock(mutex_);
    return running_;
}

void SamplingCoordinator::run(std::stop_token stopToken)
{
    bool failed = false;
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
        failed = !stopToken.stop_requested();
    }

    if (failed && failureCallback_) {
        try {
            failureCallback_();
        } catch (...) {
        }
    }

    {
        std::scoped_lock lock(mutex_);
        running_ = false;
    }
}

} // namespace resource_monitor

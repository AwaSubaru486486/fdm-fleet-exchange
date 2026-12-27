#pragma once

#include "console_contracts.h"

#include <QObject>
#include <QScopeGuard>
#include <condition_variable>
#include <mutex>

namespace fdm::server {

// The controller owns these slots until the service thread has joined. A
// nested event loop (for example updateRule inside a callback) can run a new
// delivery before the previous one has returned. Count both stack frames.
template<class T>
class Observer {
public:
    using Callback = std::function<void(const T &)>;

    std::uint64_t invalidate(bool wait)
    {
        std::shared_ptr<Callback> retired;
        std::unique_lock lock(mutex_);
        const auto generation = ++generation_;
        retired = std::move(callback_);
        if (wait) {
            idle_.wait(lock, [this] { return inFlight_ == 0; });
        }
        return generation;
    }

    void attach(std::uint64_t generation, Callback callback, const T *initial = nullptr)
    {
        auto next = std::make_shared<Callback>(std::move(callback));
        {
            std::lock_guard lock(mutex_);
            if (generation != generation_) {
                return;
            }
            callback_ = std::move(next);
        }
        if (initial) {
            deliver(generation, *initial);
        }
    }

    void post(QObject *owner, const T &value)
    {
        std::lock_guard lock(mutex_);
        if (callback_) {
            QMetaObject::invokeMethod(owner, [this, value, generation = generation_] {
                deliver(generation, value);
            }, Qt::QueuedConnection);
        }
    }

private:
    void deliver(std::uint64_t generation, const T &value)
    {
        std::shared_ptr<Callback> current;
        {
            std::lock_guard lock(mutex_);
            if (generation != generation_ || !callback_) {
                return;
            }
            current = callback_;
            ++inFlight_;
        }
        const auto finished = qScopeGuard([&] {
            current.reset();
            std::lock_guard lock(mutex_);
            if (--inFlight_ == 0) {
                idle_.notify_all();
            }
        });
        (*current)(value);
    }

    std::mutex mutex_;
    std::condition_variable idle_;
    std::shared_ptr<Callback> callback_;
    std::uint64_t generation_ = 0;
    std::size_t inFlight_ = 0;
};

struct Observers {
    Observer<common::DeviceVisualState> visuals;
    Observer<common::CommandDispatchRecord> commands;
    Observer<common::ConsoleHealthState> health;

    void clear()
    {
        visuals.invalidate(false);
        commands.invalidate(false);
        health.invalidate(false);
    }
};

} // namespace fdm::server

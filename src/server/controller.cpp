#include "service.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSemaphore>
#include <mutex>

namespace fdm::server {

class Controller final : public IConsoleController {
public:
    Controller(IDataRepository &repository, Options options)
        : service_(new Service(repository, std::move(options), observers_))
    {
        service_->moveToThread(&thread_);
        QObject::connect(&thread_, &QThread::finished, service_, &QObject::deleteLater);
        thread_.start();
        run([this] { service_->restore(); });
    }

    ~Controller() override { close(); }

    bool startSimulator(const FleetInitConfig &config) override
    {
        bool ok = false;
        run([&] { ok = service_->start(config); });
        return ok;
    }

    bool recoverSimulator() override
    {
        bool ok = false;
        run([&] { ok = service_->recover(); });
        return ok;
    }

    void stopSimulator() override { run([this] { service_->stop(); }); }

    CommandDispatchRecord dispatch(std::uint64_t id, const CmdRequestPayload &intent) override
    {
        CommandDispatchRecord result;
        result.request_id = id;
        result.status_detail = "服务已关闭";
        submit([&](Done done) {
            service_->dispatch(id, intent, [&, done](CommandDispatchRecord record) {
                result = std::move(record);
                done();
            });
        });
        return result;
    }

    PersistReceipt updateRule(const AlarmRule &rule) override
    {
        PersistReceipt result {ArchiveStatus::Failed, 0, "服务已关闭"};
        submit([&](Done done) {
            service_->updateRule(rule, [&, done](PersistReceipt receipt) {
                result = std::move(receipt);
                done();
            });
        });
        return result;
    }

    PersistReceipt acknowledge(const BatchId &batch, std::uint64_t event) override
    {
        PersistReceipt result {ArchiveStatus::Failed, 0, "服务已关闭"};
        submit([&](Done done) {
            service_->acknowledge(batch, event, [&, done](PersistReceipt receipt) {
                result = std::move(receipt);
                done();
            });
        });
        return result;
    }

    void observe(std::function<void(const DeviceVisualState &)> cb) override
    {
        const auto generation = observers_.visuals.invalidate(QThread::currentThread() != &thread_);
        if (cb) {
            run([&] { observers_.visuals.attach(generation, std::move(cb)); });
        }
    }

    void observeCommand(std::function<void(const CommandDispatchRecord &)> cb) override
    {
        const auto generation = observers_.commands.invalidate(QThread::currentThread() != &thread_);
        if (cb) {
            run([&] { observers_.commands.attach(generation, std::move(cb)); });
        }
    }

    void observeHealth(std::function<void(const ConsoleHealthState &)> cb) override
    {
        const auto generation = observers_.health.invalidate(QThread::currentThread() != &thread_);
        if (cb) {
            run([&] {
                const auto snapshot = service_->health;
                observers_.health.attach(generation, std::move(cb), &snapshot);
            });
        }
    }

    void close() override
    {
        const bool local = QThread::currentThread() == &thread_;
        {
            std::lock_guard lock(gate_);
            if (!closed_) {
                closed_ = true;
                // Queue behind already admitted API calls, even when close()
                // originates in an observer. Otherwise a caller can be left
                // waiting on a semaphore after the event loop has exited.
                QMetaObject::invokeMethod(service_, &Service::shutdown, Qt::QueuedConnection);
            }
        }
        observers_.clear();
        if (!local) {
            thread_.wait();
        }
    }

private:
    using Done = std::function<void()>;

    void run(std::function<void()> action)
    {
        submit([action](Done done) {
            action();
            done();
        });
    }

    // Only the caller waits for the receipt. The network thread keeps running
    // timers and reading sockets while the single writer services its queue.
    void submit(std::function<void(Done)> action)
    {
        QSemaphore finished;
        std::unique_lock lock(gate_);
        if (closed_) {
            lock.unlock();
            if (QThread::currentThread() != &thread_) {
                thread_.wait();
            }
            return;
        }
        if (QThread::currentThread() == &thread_) {
            lock.unlock();
            // Observers can synchronously detach themselves, or call the API.
            QEventLoop loop;
            bool complete = false;
            action([&] { complete = true; loop.quit(); });
            if (!complete) {
                loop.exec();
            }
            return;
        }
        QMetaObject::invokeMethod(service_, [action, &finished] {
            action([&finished] { finished.release(); });
        }, Qt::QueuedConnection);
        lock.unlock();
        finished.acquire();
    }

    QThread thread_;
    Observers observers_;
    Service *service_;
    std::mutex gate_;
    bool closed_ = false;
};

std::unique_ptr<IConsoleController> makeController(IDataRepository &repository, Options options)
{
    return std::make_unique<Controller>(repository, std::move(options));
}

} // namespace fdm::server

namespace fdm::common {

std::unique_ptr<IConsoleController> createConsoleController(IDataRepository &repository)
{
    return server::makeController(repository, server::parseOptions(QCoreApplication::arguments()));
}

} // namespace fdm::common

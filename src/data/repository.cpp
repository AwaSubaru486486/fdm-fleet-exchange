#include "storage.h"

#include <QUuid>

#include <condition_variable>
#include <future>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <thread>
#include <utility>

namespace fdm::common {
namespace {

class Repository final : public IDataRepository {
public:
    explicit Repository(const std::string &path)
        : worker_(&Repository::serve, this, path)
    {
    }

    ~Repository() override { close(); }

    PersistReceipt commit(const DeviceVisualState &value) override { return write(value); }
    PersistReceipt commit(const AlarmRecord &value) override { return write(value); }
    PersistReceipt commit(const TaskTerminalRecord &value) override { return write(value); }
    PersistReceipt commit(const CommandDispatchRecord &value) override
    {
        return write(value, value.request_id);
    }
    PersistReceipt saveRule(const AlarmRule &value) override { return write(value); }

    std::vector<DeviceVisualState> history(const HistoryQueryFilter &filter) const override
    {
        return read<std::vector<DeviceVisualState>>([&](QSqlDatabase &db) {
            return storage::loadHistory(db, filter);
        });
    }

    std::vector<AlarmRecord> alarms(const HistoryQueryFilter &filter) const override
    {
        return read<std::vector<AlarmRecord>>([&](QSqlDatabase &db) {
            return storage::loadAlarms(db, filter);
        });
    }

    std::vector<AlarmRule> rules() const override
    {
        return read<std::vector<AlarmRule>>(storage::loadRules);
    }

    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter &filter) const override
    {
        return read<std::vector<CommandDispatchRecord>>([&](QSqlDatabase &db) {
            return storage::loadCommands(db, filter);
        });
    }

    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter &filter) const override
    {
        return read<std::vector<TaskTerminalRecord>>([&](QSqlDatabase &db) {
            return storage::loadTasks(db, filter);
        });
    }

    StatsSummary statistics(const HistoryQueryFilter &filter) const override
    {
        return read<StatsSummary>([&](QSqlDatabase &db) {
            return storage::summarize(db, filter);
        });
    }

    bool exportHistory(const HistoryQueryFilter &filter, const std::string &path) const override
    {
        bool saved = false;
        const std::string error = submit([&](QSqlDatabase &db) {
            saved = storage::exportCsv(db, filter, path);
        });
        return error.empty() && saved;
    }

    void close() override
    {
        // Only one caller joins. The worker can still acquire the queue lock to drain.
        std::lock_guard<std::mutex> closing(closeMutex_);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_one();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

private:
    using Job = std::packaged_task<std::string(QSqlDatabase &, const std::string &)>;
    mutable std::mutex mutex_;
    mutable std::condition_variable ready_;
    mutable std::queue<Job> queue_;
    bool stopping_ = false;
    std::mutex closeMutex_;
    std::thread worker_;

    void serve(const std::string &path);
    std::string submit(const std::function<void(QSqlDatabase &)> &action) const;

    template<class Record>
    PersistReceipt write(const Record &record, std::uint64_t requestId = 0)
    {
        std::string detail;
        const std::string error = submit([&](QSqlDatabase &db) {
            detail = storage::store(db, record);
        });
        if (!error.empty()) {
            return {ArchiveStatus::Failed, requestId, error};
        }
        return {ArchiveStatus::Committed, requestId, detail};
    }

    template<class Result>
    Result read(const std::function<Result(QSqlDatabase &)> &fetch) const
    {
        Result result {};
        const std::string error = submit([&](QSqlDatabase &db) { result = fetch(db); });
        if (!error.empty()) {
            // Throw on the caller after the worker has finished. An empty result
            // is reserved for a successful query that found no matching rows.
            throw std::runtime_error("fdm_data read failed: " + error);
        }
        return result;
    }
};

std::string Repository::submit(const std::function<void(QSqlDatabase &)> &action) const
{
    // Each caller waits for its own job. Its input/output references stay alive
    // through get(), which also transports SQL exceptions back to this caller.
    Job job([&action](QSqlDatabase &db, const std::string &openError) {
        if (openError.empty()) {
            action(db);
        }
        return openError;
    });
    std::future<std::string> done = job.get_future();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return "Data repository is closed";
        }
        queue_.push(std::move(job));
    }
    ready_.notify_one();
    try {
        return done.get();
    } catch (const std::exception &error) {
        return error.what();
    }
}

void Repository::serve(const std::string &path)
{
    const QString name = "fdm_data_" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool available = QSqlDatabase::isDriverAvailable("QSQLITE");
    {
        QSqlDatabase db;
        std::string openError;
        if (available) {
            db = QSqlDatabase::addDatabase("QSQLITE", name);
            try {
                storage::initialize(db, path);
            } catch (const std::exception &error) {
                openError = error.what();
                db.close();
            }
        } else {
            openError = "QSQLITE driver is unavailable";
        }

        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (queue_.empty()) {
                    break;
                }
                job = std::move(queue_.front());
                queue_.pop();
            }
            job(db, openError);
        }
        db.close();
    }
    // Qt requires the last query and database handle to die before removal.
    if (available) {
        QSqlDatabase::removeDatabase(name);
    }
}

} // namespace

std::unique_ptr<IDataRepository> createDataRepository(const std::string &databasePath)
{
    return std::make_unique<Repository>(databasePath);
}

} // namespace fdm::common

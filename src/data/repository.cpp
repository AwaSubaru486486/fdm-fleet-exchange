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
        : separateReader_(path != ":memory:"),
          writer_(&Repository::serve, this, Access::Write, path)
    {
        if (separateReader_) {
            try {
                reader_ = std::thread(&Repository::serve, this, Access::Read, std::string {});
            } catch (...) {
                // The writer may already be waiting for the reader's open result.
                readerOpened_.set_value("Cannot start SQLite reader thread");
                close();
                throw;
            }
        }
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
        const std::string error = submit(Access::Read, [&](QSqlDatabase &db) {
            saved = storage::exportCsv(db, filter, path);
        });
        return error.empty() && saved;
    }

    void close() override
    {
        std::call_once(closeOnce_, [this] {
            // One admission lock stops both queues. Workers drain every
            // accepted job, including jobs submitted before initialization.
            {
                std::lock_guard<std::mutex> lock(mutex_);
                stopping_ = true;
            }
            writes_.ready.notify_all();
            reads_.ready.notify_all();
            if (reader_.joinable()) {
                reader_.join();
            }
            writer_.join();
        });
    }

private:
    enum class Access { Read, Write };
    using Job = std::packaged_task<std::string(QSqlDatabase &, const std::string &)>;
    struct Queue {
        std::condition_variable ready;
        std::queue<Job> jobs;
    };
    struct OpenResult {
        QString absolutePath;
        std::string error;
    };

    const bool separateReader_;
    mutable std::mutex mutex_;
    mutable Queue writes_;
    mutable Queue reads_;
    bool stopping_ = false;
    std::once_flag closeOnce_;
    std::promise<OpenResult> writerOpened_;
    std::promise<std::string> readerOpened_;
    std::thread writer_;
    std::thread reader_;

    void serve(Access access, const std::string &path);
    void drain(Queue &queue, QSqlDatabase &db, const std::string &openError);
    std::string submit(Access access, const std::function<void(QSqlDatabase &)> &action) const;

    template<class Record>
    PersistReceipt write(const Record &record, std::uint64_t requestId = 0)
    {
        std::string detail;
        const std::string error = submit(Access::Write, [&](QSqlDatabase &db) {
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
        const std::string error = submit(Access::Read, [&](QSqlDatabase &db) { result = fetch(db); });
        if (!error.empty()) {
            // Throw on the caller after the worker has finished. An empty result
            // is reserved for a successful query that found no matching rows.
            throw std::runtime_error("fdm_data read failed: " + error);
        }
        return result;
    }
};

std::string Repository::submit(Access access, const std::function<void(QSqlDatabase &)> &action) const
{
    // A second :memory: connection would address a different database.
    Queue &queue = access == Access::Read && separateReader_ ? reads_ : writes_;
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
        queue.jobs.push(std::move(job));
    }
    queue.ready.notify_one();
    try {
        return done.get();
    } catch (const std::exception &error) {
        return error.what();
    }
}

void Repository::drain(Queue &queue, QSqlDatabase &db, const std::string &openError)
{
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            queue.ready.wait(lock, [&] { return stopping_ || !queue.jobs.empty(); });
            if (queue.jobs.empty()) {
                return;
            }
            job = std::move(queue.jobs.front());
            queue.jobs.pop();
        }
        job(db, openError);
    }
}

void Repository::serve(Access access, const std::string &path)
{
    const bool reading = access == Access::Read;
    OpenResult result;
    if (reading) {
        result = writerOpened_.get_future().get();
    }
    const QString name = "fdm_data_" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool registered = false;
    {
        QSqlDatabase db;
        if (result.error.empty()) {
            try {
                if (!QSqlDatabase::isDriverAvailable("QSQLITE")) {
                    throw std::runtime_error("QSQLITE driver is unavailable");
                }
                db = QSqlDatabase::addDatabase("QSQLITE", name);
                registered = true;
                if (reading) {
                    storage::initializeReadOnly(db, result.absolutePath);
                } else {
                    storage::initialize(db, path);
                    result.absolutePath = db.databaseName();
                }
            } catch (const std::exception &error) {
                result.error = error.what();
            } catch (...) {
                result.error = "Unexpected SQLite initialization failure";
            }
        }

        // Publish both success and failure. Neither queue may run SQL until
        // the writer's schema and the reader's read-only settings are ready.
        if (reading) {
            readerOpened_.set_value(result.error);
        } else if (separateReader_) {
            writerOpened_.set_value(result);
            result.error = readerOpened_.get_future().get();
        }
        if (!result.error.empty()) {
            db.close();
        }
        drain(reading ? reads_ : writes_, db, result.error);
        db.close();
    }
    // Qt requires the last query and database handle to die before removal.
    if (registered) {
        QSqlDatabase::removeDatabase(name);
    }
}

} // namespace

std::unique_ptr<IDataRepository> createDataRepository(const std::string &databasePath)
{
    return std::make_unique<Repository>(databasePath);
}

} // namespace fdm::common

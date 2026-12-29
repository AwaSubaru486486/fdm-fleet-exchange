#include "storage.h"

#include <QScopeGuard>
#include <QThread>
#include <QUuid>

#include <condition_variable>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <utility>

namespace fdm::common {
namespace {

class Repository final : public IDataRepository {
public:
    explicit Repository(const std::string &path)
        : separateReader_(path != ":memory:")
    {
        std::string readerStartError = "Cannot start SQLite reader thread";
        writer_ = startWorker(Access::Write, path);
        if (separateReader_) {
            try {
                reader_ = startWorker(Access::Read, {});
            } catch (...) {
                // The writer may already be waiting for the reader's open result.
                readerOpened_.set_value(std::move(readerStartError));
                closeNoThrow();
                throw;
            }
        }
    }

    ~Repository() override { closeNoThrow(); }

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
        closeNoThrow();
        if (waitFailed_) {
            throw std::runtime_error("Cannot wait for SQLite worker thread");
        }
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
    bool waitFailed_ = false;
    std::promise<OpenResult> writerOpened_;
    std::promise<std::string> readerOpened_;
    std::promise<void> readerClosed_;
    std::unique_ptr<QThread> writer_;
    std::unique_ptr<QThread> reader_;

    std::unique_ptr<QThread> startWorker(Access access, std::string path)
    {
        // MinGW std::thread can release thread-local storage before Qt runs its cleanup.
        std::unique_ptr<QThread> worker(QThread::create([this, access, movedPath = std::move(path)] {
            serve(access, movedPath);
        }));
        if (!worker) {
            throw std::runtime_error("Cannot create SQLite worker thread");
        }
        worker->start();
        if (!worker->isRunning() && !worker->isFinished()) {
            throw std::runtime_error("Cannot start SQLite worker thread");
        }
        return worker;
    }

    void requestStop(Queue *failed = nullptr) noexcept;
    void closeNoThrow() noexcept;
    void serve(Access access, const std::string &path) noexcept;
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

void Repository::requestStop(Queue *failed) noexcept
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        // Normally both workers drain all accepted jobs. If a worker itself
        // failed, release its callers through their broken packaged_task promises.
        if (failed) {
            while (!failed->jobs.empty()) {
                failed->jobs.pop();
            }
        }
    }
    writes_.ready.notify_all();
    reads_.ready.notify_all();
}

void Repository::closeNoThrow() noexcept
{
    std::call_once(closeOnce_, [this]() noexcept {
        requestStop();
        // Join both workers even on failure. All close() callers observe the
        // same result once call_once returns.
        if (reader_ && !reader_->wait()) {
            waitFailed_ = true;
        }
        if (!writer_->wait()) {
            waitFailed_ = true;
        }
    });
}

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

void Repository::serve(Access access, const std::string &path) noexcept
{
    const bool reading = access == Access::Read;
    const auto signalClosed = qScopeGuard([this, reading]() noexcept {
        if (reading) {
            readerClosed_.set_value();
        }
    });
    Queue &queue = reading ? reads_ : writes_;
    bool published = false;
    try {
        OpenResult result;
        if (reading) {
            result = writerOpened_.get_future().get();
        }
        const QString name = "fdm_data_" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        bool registered = false;
        // Destroy the database handle before unregistering, then signal closure.
        const auto unregister = qScopeGuard([&]() noexcept {
            if (registered) {
                QSqlDatabase::removeDatabase(name);
            }
        });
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

        if (!reading && separateReader_) {
            writerOpened_.set_value(std::move(result));
            published = true;
            result.error = readerOpened_.get_future().get();
        }
        // A partially opened reader must be gone before its error allows
        // the writer to close the last writable connection and clean up WAL.
        if (!result.error.empty() && registered) {
            db.close();
            db = QSqlDatabase {};
            QSqlDatabase::removeDatabase(name);
            registered = false;
        }
        if (reading) {
            std::string peerError = result.error;
            readerOpened_.set_value(std::move(peerError));
            published = true;
        }

        try {
            drain(queue, db, result.error);
        } catch (...) {
            // Wake the other worker before waiting for its connection to close.
            requestStop(&queue);
        }
        // Waiting in close() alone cannot order the two database closes. The
        // writer must be the last connection for SQLite to clean up the WAL.
        if (!reading && separateReader_ && result.error.empty()) {
            readerClosed_.get_future().wait();
        }
        db.close();
    } catch (...) {
        // Even an exception creating the connection name or copying an error
        // into a promise must release the peer waiting for the open result.
        if (separateReader_ && !published) {
            if (reading) {
                readerOpened_.set_exception(std::current_exception());
            } else {
                writerOpened_.set_exception(std::current_exception());
            }
        }
        requestStop(&queue);
    }
}

} // namespace

std::unique_ptr<IDataRepository> createDataRepository(const std::string &databasePath)
{
    return std::make_unique<Repository>(databasePath);
}

} // namespace fdm::common

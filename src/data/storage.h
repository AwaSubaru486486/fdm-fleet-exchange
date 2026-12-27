#pragma once

#include "console_contracts.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QVariant>

#include <span>

// Private to the database thread. Only common value types cross the queue.
namespace fdm::common::storage {

void initialize(QSqlDatabase &db, const std::string &path);
QSqlQuery execute(QSqlDatabase &db, const QString &sql, const QVariantList &values = {});
bool nextRow(QSqlQuery &query);
QString hex(std::span<const std::uint8_t> bytes);
QString decimal(std::uint64_t value);

// All conversions from SQLite values go through a checked, non-owning row.
// Validate before narrowing so e.g. 257 cannot become a valid one-byte enum.
class SqlRow {
public:
    explicit SqlRow(const QSqlQuery &query) : query_(query) {}

    std::uint64_t u64(const QString &column) const;
    std::int64_t i64(const QString &column) const;
    std::uint32_t u32(const QString &column) const;
    std::int32_t i32(const QString &column) const;
    std::uint16_t u16(const QString &column) const;
    bool boolean(const QString &column) const;
    BatchId batchId() const;
    CommandDigest digest() const;
    QByteArray hexBytes(const QString &column, qsizetype expectedBytes = -1) const;
    std::string bytes(const QString &column) const;

    // The persisted enum domains in API v1.2 are contiguous.
    template<class Enum>
    Enum enumeration(const QString &column, Enum first, Enum last) const
    {
        return static_cast<Enum>(bounded(column, static_cast<int>(first), static_cast<int>(last)));
    }

private:
    const QSqlQuery &query_;
    QVariant required(const QString &column) const;
    std::int64_t bounded(const QString &column, std::int64_t low, std::int64_t high) const;
};

// The SELECT, time column and order come from fixed internal SQL. Bind all user values.
QSqlQuery selectRows(QSqlDatabase &db, const HistoryQueryFilter &filter,
                     const QString &select, const QString &timeColumn,
                     const QString &order, const QString &extra = {},
                     QVariantList values = {});

// An empty detail means ordinary success. SQL failures propagate to the request boundary.
std::string store(QSqlDatabase &db, const DeviceVisualState &state);
std::string store(QSqlDatabase &db, const AlarmRule &rule);
std::string store(QSqlDatabase &db, const AlarmRecord &alarm);
std::string store(QSqlDatabase &db, const CommandDispatchRecord &command);
std::string store(QSqlDatabase &db, const TaskTerminalRecord &task);

std::vector<AlarmRule> loadRules(QSqlDatabase &db);
std::vector<AlarmRecord> loadAlarms(QSqlDatabase &db, const HistoryQueryFilter &filter);
std::vector<CommandDispatchRecord> loadCommands(QSqlDatabase &db,
                                                const HistoryQueryFilter &filter);
std::vector<TaskTerminalRecord> loadTasks(QSqlDatabase &db, const HistoryQueryFilter &filter);
QSqlQuery historyRows(QSqlDatabase &db, const HistoryQueryFilter &filter);
DeviceVisualState readSample(const QSqlQuery &query);
std::vector<DeviceVisualState> loadHistory(QSqlDatabase &db, const HistoryQueryFilter &filter);
StatsSummary summarize(QSqlDatabase &db, const HistoryQueryFilter &filter);
bool exportCsv(QSqlDatabase &db, const HistoryQueryFilter &filter, const std::string &path);

inline constexpr char sampleOrder[] =
    "run_batch_id, device_id, length(sample_seq), sample_seq";

} // namespace fdm::common::storage

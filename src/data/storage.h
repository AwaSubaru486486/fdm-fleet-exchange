#pragma once

#include "console_contracts.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <span>

// Each SQL handle stays on its owning thread. Only values cross the queues.
namespace fdm::common::storage {

void initializeReadOnly(QSqlDatabase &db, const QString &absolutePath);
void initialize(QSqlDatabase &db, const std::string &path);
QSqlQuery execute(QSqlDatabase &db, const QString &sql, const QVariantList &values = {});
bool nextRow(QSqlQuery &query);
void verifyColumns(const QSqlQuery &query, const QStringList &columns);
QString hex(std::span<const std::uint8_t> bytes);
QString decimal(std::uint64_t value);

// All conversions from SQLite values go through a checked, non-owning row.
// Validate before narrowing so e.g. 257 cannot become a valid one-byte enum.
class SqlRow {
public:
    SqlRow(const QSqlQuery &query, const QStringList &columns) : query_(query), columns_(columns) {}

    // The projection was verified once before iteration. Its labels are used
    // only for diagnostics, never for per-row SQL field lookup.
    std::uint64_t u64(int index) const { return u64(index, columns_.at(index)); }
    std::int64_t i64(int index) const { return i64(index, columns_.at(index)); }
    std::uint32_t u32(int index) const;
    std::int32_t i32(int index) const;
    std::uint16_t u16(int index) const;
    bool boolean(int index) const;
    BatchId batchId(int index) const;
    CommandDigest digest(int index) const;
    QByteArray hexBytes(int index) const { return hexBytes(index, columns_.at(index), -1); }
    std::string bytes(int index) const;

    // The persisted enum domains in API v1.2 are contiguous.
    template<class Enum>
    Enum enumeration(int index, Enum first, Enum last) const
    {
        return static_cast<Enum>(bounded(index, static_cast<int>(first), static_cast<int>(last)));
    }

private:
    const QSqlQuery &query_;
    const QStringList &columns_;
    QVariant required(int index, const QString &column) const;
    std::uint64_t u64(int index, const QString &column) const;
    std::int64_t i64(int index, const QString &column) const;
    QByteArray hexBytes(int index, const QString &column, qsizetype expectedBytes) const;
    std::int64_t bounded(int index, std::int64_t low, std::int64_t high) const;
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

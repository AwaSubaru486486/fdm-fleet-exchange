#include "storage.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>

#include <stdexcept>

namespace fdm::common::storage {

static std::runtime_error sqlError(const QString &operation, const QSqlError &error)
{
    return std::runtime_error((operation + ": " + error.text()).toStdString());
}

QSqlQuery execute(QSqlDatabase &db, const QString &sql, const QVariantList &values)
{
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.prepare(sql)) {
        throw sqlError("SQLite prepare failed", query.lastError());
    }
    for (const QVariant &value : values) {
        query.addBindValue(value);
    }
    if (!query.exec()) {
        throw sqlError("SQLite execution failed", query.lastError());
    }
    return query;
}

bool nextRow(QSqlQuery &query)
{
    if (query.next()) {
        return true;
    }
    if (query.lastError().isValid()) {
        throw sqlError("SQLite fetch failed", query.lastError());
    }
    return false;
}

QString hex(std::span<const std::uint8_t> bytes)
{
    if (bytes.empty()) {
        return QStringLiteral("");
    }
    const QByteArray raw(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    return QString::fromLatin1(raw.toHex());
}

QString decimal(std::uint64_t value)
{
    return QString::number(static_cast<qulonglong>(value));
}

QSqlQuery selectRows(QSqlDatabase &db, const HistoryQueryFilter &filter,
                     const QString &select, const QString &timeColumn,
                     const QString &order, const QString &extra, QVariantList values)
{
    QString sql = select + " WHERE 1" + extra;
    if (filter.filter_batch && filter.run_batch_id != BatchId {}) {
        sql += " AND run_batch_id = ?";
        values.append(hex(filter.run_batch_id));
    }
    if (filter.device_id != 0) {
        sql += " AND device_id = ?";
        values.append(filter.device_id);
    }
    // Canonical decimal TEXT: compare digit count first and equal-length digits second.
    const QString key = "(length(" + timeColumn + "), " + timeColumn + ")";
    if (filter.from_utc_ms != 0) {
        const QString from = decimal(filter.from_utc_ms);
        sql += " AND " + key + " >= (length(?), ?)";
        values << from << from;
    }
    if (filter.to_utc_ms != UINT64_MAX) {
        const QString to = decimal(filter.to_utc_ms);
        sql += " AND " + key + " <= (length(?), ?)";
        values << to << to;
    }
    return execute(db, sql + " ORDER BY " + order, values);
}

static void createTelemetryTables(QSqlDatabase &db)
{
    execute(db, R"(
        CREATE TABLE IF NOT EXISTS telemetry_samples (
            run_batch_id TEXT NOT NULL, device_id INTEGER NOT NULL, sample_seq TEXT NOT NULL,
            sample_real_utc_ms TEXT NOT NULL, recv_real_utc_ms TEXT NOT NULL,
            process_time_ms TEXT NOT NULL, global_control_version INTEGER NOT NULL,
            device_version INTEGER NOT NULL, field_states INTEGER NOT NULL,
            job_id TEXT NOT NULL, device_state INTEGER NOT NULL, fault_mask INTEGER NOT NULL,
            hotend_temperature_centi_c INTEGER NOT NULL, bed_temperature_centi_c INTEGER NOT NULL,
            heater_power_centi_pct INTEGER NOT NULL, fan_speed_centi_pct INTEGER NOT NULL,
            feed_rate_centi_mm_s INTEGER NOT NULL, material_flow_mg_per_min INTEGER NOT NULL,
            current_layer INTEGER NOT NULL, total_layers INTEGER NOT NULL,
            progress_centi_pct INTEGER NOT NULL, remaining_time_s INTEGER NOT NULL,
            filament_remaining_mg INTEGER NOT NULL, filament_consumed_delta_mg INTEGER NOT NULL,
            source INTEGER NOT NULL, data_stale INTEGER NOT NULL, offline INTEGER NOT NULL,
            active_fault_mask INTEGER NOT NULL, unacknowledged_count INTEGER NOT NULL,
            highest_unacknowledged INTEGER NOT NULL, effective_rule_version INTEGER NOT NULL,
            effective_utc_ms TEXT GENERATED ALWAYS AS
                (CASE WHEN sample_real_utc_ms = '0' THEN recv_real_utc_ms
                      ELSE sample_real_utc_ms END) VIRTUAL,
            PRIMARY KEY (run_batch_id, device_id, sample_seq)
        ) WITHOUT ROWID
    )");
    execute(db, "CREATE INDEX IF NOT EXISTS samples_by_time ON telemetry_samples "
                "(run_batch_id, device_id, length(effective_utc_ms), effective_utc_ms)");
    execute(db, "CREATE INDEX IF NOT EXISTS samples_by_sequence ON telemetry_samples "
                "(run_batch_id, device_id, length(sample_seq), sample_seq)");
    execute(db, R"(
        CREATE TABLE IF NOT EXISTS telemetry_conflicts (
            conflict_id INTEGER PRIMARY KEY,
            run_batch_id TEXT NOT NULL, device_id INTEGER NOT NULL, sample_seq TEXT NOT NULL,
            original_source INTEGER NOT NULL, incoming_source INTEGER NOT NULL,
            original_json TEXT NOT NULL, incoming_json TEXT NOT NULL,
            FOREIGN KEY (run_batch_id, device_id, sample_seq)
                REFERENCES telemetry_samples (run_batch_id, device_id, sample_seq)
        )
    )");
    execute(db, "CREATE INDEX IF NOT EXISTS conflicts_by_sample ON telemetry_conflicts "
                "(run_batch_id, device_id, sample_seq)");
}

static void createAlarmTables(QSqlDatabase &db)
{
    execute(db, R"(
        CREATE TABLE IF NOT EXISTS rules (
            rule_id TEXT NOT NULL, device_id INTEGER NOT NULL, rule_version INTEGER NOT NULL,
            field INTEGER NOT NULL, kind INTEGER NOT NULL, trigger_below INTEGER NOT NULL,
            threshold_value INTEGER NOT NULL, duration_ms INTEGER NOT NULL,
            rate_threshold_per_s INTEGER NOT NULL, suppression_window_ms INTEGER NOT NULL,
            clock INTEGER NOT NULL, severity INTEGER NOT NULL,
            PRIMARY KEY (rule_id, device_id)
        ) WITHOUT ROWID
    )");
    execute(db, R"(
        CREATE TABLE IF NOT EXISTS alarms (
            run_batch_id TEXT NOT NULL, event_id TEXT NOT NULL, device_id INTEGER NOT NULL,
            rule_id TEXT NOT NULL, rule_version INTEGER NOT NULL, severity INTEGER NOT NULL,
            effective_threshold INTEGER NOT NULL, raised_utc_ms TEXT NOT NULL,
            ended_utc_ms TEXT NOT NULL, phase INTEGER NOT NULL, acknowledged INTEGER NOT NULL,
            reminder_count INTEGER NOT NULL, clock INTEGER NOT NULL,
            has_remind_anchor INTEGER NOT NULL, last_reminded_process_ms TEXT NOT NULL,
            last_reminded_real_utc_ms TEXT NOT NULL, remind_anchor_unknown_after_restart INTEGER NOT NULL,
            PRIMARY KEY (run_batch_id, event_id)
        ) WITHOUT ROWID
    )");
    execute(db, "CREATE INDEX IF NOT EXISTS alarms_by_time ON alarms "
                "(run_batch_id, length(raised_utc_ms), raised_utc_ms)");
}

static void createCommandAndTaskTables(QSqlDatabase &db)
{
    execute(db, R"(
        CREATE TABLE IF NOT EXISTS commands (
            run_batch_id TEXT NOT NULL, cmd_id TEXT NOT NULL, request_id TEXT NOT NULL,
            target_scope INTEGER NOT NULL, device_id INTEGER NOT NULL, cmd_type INTEGER NOT NULL,
            params TEXT NOT NULL, param_digest TEXT NOT NULL, issued_utc_ms TEXT NOT NULL,
            issued_ctrl_gen INTEGER NOT NULL, lifecycle INTEGER NOT NULL, exec_status INTEGER NOT NULL,
            has_evidence INTEGER NOT NULL, evidence_cmd_id TEXT NOT NULL,
            evidence_exec_status INTEGER NOT NULL, evidence_time_utc_ms TEXT NOT NULL,
            applied_device_version INTEGER NOT NULL, applied_global_control_version INTEGER NOT NULL,
            device_state INTEGER NOT NULL, fault_mask INTEGER NOT NULL, state_summary TEXT NOT NULL,
            archive_status INTEGER NOT NULL, status_detail TEXT NOT NULL,
            PRIMARY KEY (run_batch_id, cmd_id)
        ) WITHOUT ROWID
    )");
    execute(db, "CREATE INDEX IF NOT EXISTS commands_by_lifecycle ON commands "
                "(lifecycle, run_batch_id, length(cmd_id), cmd_id)");
    execute(db, "CREATE INDEX IF NOT EXISTS commands_by_time ON commands "
                "(run_batch_id, length(issued_utc_ms), issued_utc_ms)");
    execute(db, R"(
        CREATE TABLE IF NOT EXISTS task_terminals (
            run_batch_id TEXT NOT NULL, device_id INTEGER NOT NULL, job_id TEXT NOT NULL,
            sample_seq TEXT NOT NULL, cmd_id TEXT NOT NULL, ended_utc_ms TEXT NOT NULL,
            state INTEGER NOT NULL, PRIMARY KEY (run_batch_id, device_id, job_id)
        ) WITHOUT ROWID
    )");
    execute(db, "CREATE INDEX IF NOT EXISTS tasks_by_time ON task_terminals "
                "(run_batch_id, device_id, length(ended_utc_ms), ended_utc_ms)");
}

static void requireSetting(QSqlDatabase &db, const QString &pragma, int expected)
{
    QSqlQuery result = execute(db, pragma);
    bool ok = false;
    if (!nextRow(result) || result.value(0).toInt(&ok) != expected || !ok) {
        throw std::runtime_error(("SQLite setting was not applied: " + pragma).toStdString());
    }
}

void initialize(QSqlDatabase &db, const std::string &path)
{
    const QString file = QString::fromUtf8(path);
    if (file.isEmpty() || file.contains(QChar::Null) || file.toStdString() != path) {
        throw std::runtime_error("Invalid UTF-8 database path");
    }
    const bool inMemory = file == ":memory:";
    if (!inMemory && !QDir().mkpath(QFileInfo(file).absolutePath())) {
        throw std::runtime_error("Cannot create SQLite parent directory");
    }
    db.setDatabaseName(inMemory ? file : QDir::cleanPath(QFileInfo(file).absoluteFilePath()));
    if (!db.open()) {
        throw sqlError("Cannot open SQLite database", db.lastError());
    }
    execute(db, "PRAGMA busy_timeout=5000");
    {
        QSqlQuery journal = execute(db, "PRAGMA journal_mode=WAL");
        if (!nextRow(journal) || (!inMemory && journal.value(0).toString() != "wal")) {
            throw std::runtime_error("SQLite WAL mode unavailable");
        }
    }
    execute(db, "PRAGMA synchronous=NORMAL");
    execute(db, "PRAGMA foreign_keys=ON");
    // These settings belong to this connection. A second inspection connection
    // cannot verify their values on the worker.
    requireSetting(db, "PRAGMA synchronous", 1);
    requireSetting(db, "PRAGMA busy_timeout", 5000);
    requireSetting(db, "PRAGMA foreign_keys", 1);

    // A failed schema change must not leave half the tables installed.
    execute(db, "BEGIN IMMEDIATE");
    try {
        createTelemetryTables(db);
        createAlarmTables(db);
        createCommandAndTaskTables(db);
        execute(db, "COMMIT");
    } catch (...) {
        db.rollback();
        throw;
    }
}

void initializeReadOnly(QSqlDatabase &db, const QString &absolutePath)
{
    // The writer has already committed the schema and selected WAL. Do not
    // create a missing file or change journal mode on this connection.
    db.setConnectOptions("QSQLITE_OPEN_READONLY");
    db.setDatabaseName(absolutePath);
    if (!db.open()) {
        throw sqlError("Cannot open SQLite read-only connection", db.lastError());
    }
    execute(db, "PRAGMA busy_timeout=5000");
    execute(db, "PRAGMA query_only=ON");
    requireSetting(db, "PRAGMA busy_timeout", 5000);
    requireSetting(db, "PRAGMA query_only", 1);
    QSqlQuery journal = execute(db, "PRAGMA journal_mode");
    if (!nextRow(journal) || journal.value(0).toString() != "wal") {
        throw std::runtime_error("SQLite read-only connection requires WAL");
    }
}

} // namespace fdm::common::storage

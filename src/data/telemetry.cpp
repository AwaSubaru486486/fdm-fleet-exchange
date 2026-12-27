#include "storage.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringList>

#include <stdexcept>

namespace fdm::common::storage {
namespace {

// One projection for INSERT, conflict evidence, history and CSV. Measurements
// occupy a contiguous block in the order of the common TelemetryFieldIndex.
const QStringList columns {
    "run_batch_id", "device_id", "sample_seq", "sample_real_utc_ms", "recv_real_utc_ms",
    "process_time_ms", "global_control_version", "device_version", "field_states",
    "hotend_temperature_centi_c", "bed_temperature_centi_c", "heater_power_centi_pct",
    "fan_speed_centi_pct", "feed_rate_centi_mm_s", "material_flow_mg_per_min", "current_layer",
    "total_layers", "progress_centi_pct", "remaining_time_s", "filament_remaining_mg",
    "filament_consumed_delta_mg", "job_id", "device_state", "fault_mask",
    "source", "data_stale", "offline", "active_fault_mask", "unacknowledged_count",
    "highest_unacknowledged", "effective_rule_version"
};
const QString selectSamples = "SELECT " + columns.join(',') + " FROM telemetry_samples";

QVariantList sampleValues(const DeviceVisualState &state)
{
    const TelemetrySample &s = state.sample;
    return {
        hex(state.run_batch_id), s.device_id, decimal(s.sample_seq), decimal(s.sample_real_utc_ms),
        decimal(s.recv_real_utc_ms), decimal(s.process_time_ms), s.global_control_version,
        s.device_version, s.field_states.bits,
        s.hotend_temperature_centi_c, s.bed_temperature_centi_c, s.heater_power_centi_pct,
        s.fan_speed_centi_pct, s.feed_rate_centi_mm_s, s.material_flow_mg_per_min, s.current_layer,
        s.total_layers, s.progress_centi_pct, s.remaining_time_s, s.filament_remaining_mg,
        s.filament_consumed_delta_mg, decimal(s.job_id), static_cast<int>(s.device_state), s.fault_mask,
        static_cast<int>(state.source), static_cast<int>(state.data_stale), static_cast<int>(state.offline),
        state.active_fault_mask, state.unacknowledged_count, static_cast<int>(state.highest_unacknowledged),
        state.effective_rule_version
    };
}

} // namespace

DeviceVisualState readSample(const QSqlQuery &query)
{
    const SqlRow row(query);
    DeviceVisualState state;
    state.run_batch_id = row.batchId();
    TelemetrySample &s = state.sample;
    s.device_id = row.u32("device_id");
    s.sample_seq = row.u64("sample_seq");
    s.sample_real_utc_ms = row.u64("sample_real_utc_ms");
    s.recv_real_utc_ms = row.u64("recv_real_utc_ms");
    s.process_time_ms = row.u64("process_time_ms");
    s.global_control_version = row.u32("global_control_version");
    s.device_version = row.u32("device_version");
    s.field_states.bits = row.u32("field_states");
    s.hotend_temperature_centi_c = row.i32("hotend_temperature_centi_c");
    s.bed_temperature_centi_c = row.i32("bed_temperature_centi_c");
    s.heater_power_centi_pct = row.u16("heater_power_centi_pct");
    s.fan_speed_centi_pct = row.u16("fan_speed_centi_pct");
    s.feed_rate_centi_mm_s = row.u32("feed_rate_centi_mm_s");
    s.material_flow_mg_per_min = row.u32("material_flow_mg_per_min");
    s.current_layer = row.u32("current_layer");
    s.total_layers = row.u32("total_layers");
    s.progress_centi_pct = row.u16("progress_centi_pct");
    s.remaining_time_s = row.u32("remaining_time_s");
    s.filament_remaining_mg = row.u32("filament_remaining_mg");
    s.filament_consumed_delta_mg = row.u32("filament_consumed_delta_mg");
    s.job_id = row.u64("job_id");
    s.device_state = row.enumeration("device_state", DeviceState::Offline, DeviceState::Stopping);
    s.fault_mask = row.u32("fault_mask");
    state.source = row.enumeration("source", SampleSource::Live, SampleSource::Snapshot);
    state.data_stale = row.boolean("data_stale");
    state.offline = row.boolean("offline");
    state.active_fault_mask = row.u32("active_fault_mask");
    state.unacknowledged_count = row.u32("unacknowledged_count");
    state.highest_unacknowledged = row.enumeration("highest_unacknowledged",
                                                   AlarmSeverity::Info, AlarmSeverity::Critical);
    state.effective_rule_version = row.u32("effective_rule_version");
    return state;
}

static QString evidenceJson(const DeviceVisualState &state)
{
    const QVariantList values = sampleValues(state);
    QJsonObject object;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        // All u64 values are already decimal strings. Do not pass them through double.
        object.insert(columns[i], QJsonValue::fromVariant(values[i]));
    }
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QSqlQuery historyRows(QSqlDatabase &db, const HistoryQueryFilter &filter)
{
    return selectRows(db, filter, selectSamples, "effective_utc_ms", sampleOrder);
}

std::string store(QSqlDatabase &db, const DeviceVisualState &state)
{
    // Retain the first source facts and receipt time even when a later copy
    // supplies stronger communication evidence for the same sample.
    static const QString insert =
        "INSERT INTO telemetry_samples (" + columns.join(',') + ") VALUES ("
        + QStringList(columns.size(), "?").join(',')
        + ") ON CONFLICT (run_batch_id, device_id, sample_seq) DO NOTHING";
    if (execute(db, insert, sampleValues(state)).numRowsAffected() == 1) {
        return {};
    }

    const TelemetrySample &s = state.sample;
    const QVariantList key {hex(state.run_batch_id), s.device_id, decimal(s.sample_seq)};
    DeviceVisualState original;
    {
        QSqlQuery query = execute(db, selectSamples +
            " WHERE run_batch_id = ? AND device_id = ? AND sample_seq = ?", key);
        if (!nextRow(query)) {
            throw std::runtime_error("Cannot locate existing telemetry sample");
        }
        original = readSample(query);
    }
    if (samplesHaveSameSourceFacts(original.sample, s)) {
        const bool confirmedOnline = !state.offline && !state.data_stale
            && (state.source == SampleSource::Live || state.source == SampleSource::Backfill);
        if (confirmedOnline && original.source != SampleSource::Live
            && !original.offline && original.data_stale) {
            // Keep the first source and all measurements. Only resolve a stale
            // non-live row, never reinterpret a confirmed outage as online.
            execute(db, "UPDATE telemetry_samples SET data_stale = 0 "
                        "WHERE run_batch_id = ? AND device_id = ? AND sample_seq = ? "
                        "AND source <> ? AND offline = 0 AND data_stale = 1",
                    {key[0], key[1], key[2], static_cast<int>(SampleSource::Live)});
        }
        return {};
    }
    execute(db, R"(
        INSERT INTO telemetry_conflicts (run_batch_id, device_id, sample_seq,
            original_source, incoming_source, original_json, incoming_json)
        VALUES (?, ?, ?, ?, ?, ?, ?)
    )", {key[0], key[1], key[2], static_cast<int>(original.source),
         static_cast<int>(state.source), evidenceJson(original), evidenceJson(state)});
    return "conflict";
}

std::vector<DeviceVisualState> loadHistory(QSqlDatabase &db, const HistoryQueryFilter &filter)
{
    QSqlQuery query = historyRows(db, filter);
    std::vector<DeviceVisualState> rows;
    while (nextRow(query)) {
        rows.push_back(readSample(query));
    }
    return rows;
}

static bool writeLine(QSaveFile &file, QStringList cells)
{
    for (QString &cell : cells) {
        if (cell.contains(',') || cell.contains('"') || cell.contains('\r') || cell.contains('\n')) {
            cell.replace("\"", "\"\"");
            cell = '"' + cell + '"';
        }
    }
    const QByteArray line = cells.join(',').toUtf8() + "\r\n";
    return file.write(line) == line.size();
}

static bool databaseFile(const QSqlDatabase &db, const QString &path)
{
    if (db.databaseName() == ":memory:") {
        return false;
    }
    const QFileInfo target(path);
    for (const QString &suffix : QStringList {"", "-wal", "-shm", "-journal"}) {
        const QFileInfo protectedFile(db.databaseName() + suffix);
        // Two unrelated, nonexistent files can both have an empty canonical path.
        if ((target.exists() && protectedFile.exists() && target == protectedFile)
            || target.absoluteFilePath().compare(protectedFile.absoluteFilePath(),
                                                 Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool exportCsv(QSqlDatabase &db, const HistoryQueryFilter &filter, const std::string &path)
{
    const QString target = QString::fromUtf8(path);
    if (target.isEmpty() || target.contains(QChar::Null) || target.toStdString() != path
        || databaseFile(db, target)) {
        return false;
    }
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write("\xEF\xBB\xBF", 3) != 3
        || !writeLine(file, columns)) {
        return false;
    }

    // Stream the exact history projection. Keep the raw field states so a blank
    // measurement can still be distinguished as missing, invalid or not applicable.
    const qsizetype first = columns.indexOf("hotend_temperature_centi_c");
    const qsizetype end = first + static_cast<int>(TelemetryFieldIndex::Count);
    QSqlQuery query = historyRows(db, filter);
    while (nextRow(query)) {
        const DeviceVisualState state = readSample(query);
        const QVariantList values = sampleValues(state);
        const FieldStateSet states = state.sample.field_states;
        QStringList cells;
        for (qsizetype i = 0; i < columns.size(); ++i) {
            if (i >= first && i < end
                && states.get(static_cast<TelemetryFieldIndex>(i - first)) != FieldStatus::Valid) {
                cells.append(QString());
            } else {
                cells.append(values[i].toString());
            }
        }
        if (!writeLine(file, cells)) {
            return false;
        }
    }
    return file.commit();
}

} // namespace fdm::common::storage

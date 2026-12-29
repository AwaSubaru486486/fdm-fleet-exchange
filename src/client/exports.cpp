#include "query_worker.h"

#include "client_models.h"
#include "console_bridge.h"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <filesystem>
#include <stdexcept>

namespace fdm::client {
using namespace common;

// A preview export is explicitly marked, contains only projected fields and
// cannot overwrite an existing file or call the production repository.
bool ConsoleBridge::exportPreview(const QUrl &destination, const QString &kind,
                                  const QVariantList &rows)
{
    if (!preview_ || closing_ || !destination.isLocalFile() || rows.isEmpty()) {
        return false;
    }
    const QString path = destination.toLocalFile();
    if (!path.endsWith(".csv", Qt::CaseInsensitive)) {
        return reject("请使用 CSV 文件名");
    }
    QStringList fields;
    if (kind == "alarms") {
        fields = {"batchId", "eventId", "deviceId", "ruleId", "ruleVersion", "severity",
                  "threshold", "raisedUtcMs", "endedUtcMs", "phase", "acknowledged"};
    } else if (kind == "history") {
        fields = {"batch", "device_id", "sample_seq", "sample_real_utc_ms", "field_states",
                  "hotend_temperature_centi_c", "bed_temperature_centi_c", "heater_power_centi_pct",
                  "fan_speed_centi_pct", "feed_rate_centi_mm_s", "material_flow_mg_per_min",
                  "progress_centi_pct", "filament_remaining_mg", "device_state", "active_fault_mask"};
    } else {
        return false;
    }
    QByteArray data = "source," + fields.join(',').toUtf8() + "\n";
    for (const auto &entry : rows) {
        const auto row = entry.toMap();
        data += "simulated_preview";
        for (const auto &field : fields) {
            const auto value = row.value(field).toString();
            for (const QChar c : value) {
                if (!c.isLetterOrNumber() && c != '.') {
                    return reject("预览数据格式无效");
                }
            }
            data += ',' + value.toUtf8();
        }
        data += '\n';
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        return reject("无法新建文件，请选择其他文件名");
    }
    if (out.write(data) != data.size() || !out.flush()) {
        return reject("CSV 写入失败");
    }
    message_ = "已导出模拟样本";
    emit changed();
    return true;
}

static QString normalized(const QFileInfo &file)
{
    QString path = file.canonicalFilePath();
    if (path.isEmpty()) {
        // A journal can appear after the check. Resolve its parent even
        // when the file is absent so directory aliases are covered too.
        auto parent = file.dir().canonicalPath();
        if (parent.isEmpty()) {
            parent = file.absolutePath();
        }
        path = QDir(parent).filePath(file.fileName());
    }
    return QDir::cleanPath(path).toCaseFolded();
}

void checkExportPath(const ClientOptions &options, const QString &path)
{
    const QFileInfo output(path);
    const auto name = output.fileName();
    if (name.isEmpty() || name.endsWith('.') || name.endsWith(' ') || name.contains(':')
        || path.contains(QChar(0)) || output.isDir() || output.isSymLink()) {
        throw std::runtime_error("导出路径无效或指向链接");
    }
    const auto db = options.databasePath();
    const QStringList protectedPaths {db, db + "-wal", db + "-shm", db + "-journal",
                                      options.runtimeConfig(), options.processMarker(),
                                      options.processMarker() + ".lock"};
    const auto target = normalized(output);
    for (const auto &protectedPath : protectedPaths) {
        const QFileInfo file(protectedPath);
        std::error_code ec;
        if (normalized(file) == target
            || (file.exists() && output.exists()
                && std::filesystem::equivalent(file.filesystemFilePath(),
                                               output.filesystemFilePath(), ec))) {
            throw std::runtime_error("禁止覆盖当前实例的数据库或运行文件");
        }
    }
}

void exportHistoryCsv(const ClientOptions &options, const QVariantList &rows, const QString &path)
{
    // Match 04 telemetry.cpp exactly: BOM, 31 columns, decimal IDs, empty
    // invalid measurements and CRLF. All cells are native numbers or hex.
    static const QStringList columns {
        "run_batch_id", "device_id", "sample_seq", "sample_real_utc_ms", "recv_real_utc_ms",
        "process_time_ms", "global_control_version", "device_version", "field_states",
        "hotend_temperature_centi_c", "bed_temperature_centi_c", "heater_power_centi_pct",
        "fan_speed_centi_pct", "feed_rate_centi_mm_s", "material_flow_mg_per_min", "current_layer",
        "total_layers", "progress_centi_pct", "remaining_time_s", "filament_remaining_mg",
        "filament_consumed_delta_mg", "job_id", "device_state", "fault_mask",
        "source", "data_stale", "offline", "active_fault_mask", "unacknowledged_count",
        "highest_unacknowledged", "effective_rule_version"
    };
    static const QStringList keys {
        "batchId", "deviceId", "sampleSeq", "sampleUtcMs", "recvUtcMs", "processMs",
        "globalControlVersion", "deviceVersion", "fieldStates", "hotend", "bed", "heaterPower",
        "fanSpeed", "feedRate", "materialFlow", "currentLayer", "totalLayers", "progress",
        "remainingTime", "remainingFilamentMg", "consumedDeltaMg", "jobId", "deviceState",
        "faultMask", "source", "dataStale", "offline", "activeFaultMask", "unacknowledgedCount",
        "highestUnacknowledged", "effectiveRuleVersion"
    };
    checkExportPath(options, path);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) throw std::runtime_error(out.errorString().toStdString());
    const auto write = [&out](const QByteArray &line) {
        if (out.write(line) != line.size()) throw std::runtime_error(out.errorString().toStdString());
    };
    write("\xEF\xBB\xBF" + columns.join(',').toUtf8() + "\r\n");
    for (const auto &entry : rows) {
        const auto row = entry.toMap();
        QStringList cells;
        for (const auto &key : keys) {
            const auto value = row.value(key);
            if (value.typeId() == QMetaType::QVariantMap) {
                const auto field = value.toMap();
                cells.append(field.value("valid").toBool() ? field.value("value").toString() : QString());
            } else if (value.typeId() == QMetaType::Bool) {
                cells.append(QString::number(value.toInt()));
            } else {
                cells.append(value.toString());
            }
        }
        write(cells.join(',').toUtf8() + "\r\n");
    }
    checkExportPath(options, path);
    if (!out.commit()) throw std::runtime_error(out.errorString().toStdString());
}

void exportAlarmsCsv(const ClientOptions &options, const IDataReadRepository &repo,
                     const HistoryQueryFilter &filter, const QString &path)
{
    checkExportPath(options, path);
    // Requery the exact submitted filter. All fields are decimal, enum or
    // hex, so no free-form text needs CSV quoting.
    const auto alarms = repo.alarms(filter);
    checkExportPath(options, path);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        throw std::runtime_error(out.errorString().toStdString());
    }
    const auto write = [&out](const QByteArray &line) {
        if (out.write(line) != line.size()) {
            throw std::runtime_error(out.errorString().toStdString());
        }
    };
    write("batch_id,event_id,device_id,rule_id,rule_version,severity,effective_threshold,"
          "raised_utc_ms,ended_utc_ms,phase,acknowledged,reminder_count,clock,"
          "has_remind_anchor,last_reminded_process_ms,last_reminded_real_utc_ms,"
          "remind_anchor_unknown_after_restart\n");
    for (const auto &a : alarms) {
        const QStringList fields {
            batchHex(a.run_batch_id), QString::number(a.event_id), QString::number(a.device_id),
            QString::number(a.rule_id), QString::number(a.rule_version), QString::number(int(a.severity)),
            QString::number(a.effective_threshold), QString::number(a.raised_utc_ms),
            QString::number(a.ended_utc_ms), QString::number(int(a.phase)),
            QString::number(a.acknowledged), QString::number(a.reminder_count),
            QString::number(int(a.clock)), QString::number(a.has_remind_anchor),
            QString::number(a.last_reminded_process_ms), QString::number(a.last_reminded_real_utc_ms),
            QString::number(a.remind_anchor_unknown_after_restart)
        };
        write((fields.join(',') + '\n').toUtf8());
    }
    if (!out.commit()) {
        throw std::runtime_error(("告警 CSV 提交失败 " + out.errorString()).toStdString());
    }
}

} // namespace fdm::client

#include "console_bridge.h"
#include "strict_ids.h"

#include <QDateTime>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace fdm::client {
using namespace common;

static HistoryQueryFilter parseFilter(const QVariantMap &input)
{
    HistoryQueryFilter f;
    for (auto it = input.begin(); it != input.end(); ++it) {
        const auto text = it.value().toString();
        bool ok = false;
        if (it.key() == "deviceId") {
            const auto id = parseStrictU64(text);
            ok = id && *id <= UINT32_MAX;
            if (ok) {
                f.device_id = unsigned(*id);
            }
        } else if (it.key() == "severity") {
            const auto level = parseStrictU64(text);
            ok = level && *level <= unsigned(AlarmSeverity::Critical);
            if (ok) {
                f.filter_severity = true;
                f.severity = AlarmSeverity(*level);
            }
        } else if (it.key() == "fromUtcMs" || it.key() == "toUtcMs") {
            const auto time = parseStrictU64(text);
            ok = time.has_value();
            if (it.key() == "fromUtcMs") {
                f.from_utc_ms = time.value_or(0);
            } else {
                f.to_utc_ms = time.value_or(0);
            }
        } else if (it.key() == "batchId") {
            if (it.value().typeId() == QMetaType::QString) {
                const auto batch = parseStrictBatchHex(text);
                ok = batch.has_value();
                if (batch) {
                    f.run_batch_id = *batch;
                    f.filter_batch = true;
                }
            }
        } else if (it.key() == "onlyPendingCommands") {
            ok = it.value().typeId() == QMetaType::Bool;
            f.only_pending_commands = it.value().toBool();
        }
        if (!ok) {
            throw std::invalid_argument(("无效筛选字段 " + it.key()).toStdString());
        }
    }
    if (f.from_utc_ms > f.to_utc_ms) {
        throw std::invalid_argument("起始时间晚于结束时间");
    }
    return f;
}

bool ConsoleBridge::query(const QString &name, const QVariantMap &filter)
{
    for (const auto kind : {QueryKind::History, QueryKind::Tasks, QueryKind::Commands,
                            QueryKind::Statistics, QueryKind::Rules, QueryKind::Alarms}) {
        if (name == queryName(kind)) {
            return request(kind, filter);
        }
    }
    return reject("未知查询类型");
}

bool ConsoleBridge::queryAlarmHistory(const QString &batchId, const QString &eventId)
{
    const auto batch = parseStrictBatchHex(batchId);
    const auto event = parseStrictNonZeroU64(eventId);
    if (!batch || !event) {
        return reject("告警批次或事件号无效");
    }
    const auto alarm = alarms_.find(batchHex(*batch), QString::number(*event));
    const auto device = alarm.value("deviceId").toUInt();
    const auto raised = alarm.value("raisedUtcMs").toULongLong();
    if (!device || !raised) {
        return reject("告警已不在当前列表或缺少采样定位信息，请刷新告警");
    }

    // Open a bounded, single-device window on the event's own batch. Never
    // merge a previous history page's filters or use the live batch here.
    constexpr quint64 margin = 10 * 60 * 1000;
    const auto now = quint64(QDateTime::currentMSecsSinceEpoch());
    const auto from = raised > margin ? raised - margin : 0;
    const auto to = raised + std::min(margin, std::max(now, raised) - raised);
    return query("history", {{"batchId", batchHex(*batch)}, {"deviceId", device},
                             {"fromUtcMs", QString::number(from)}, {"toUtcMs", QString::number(to)}});
}

bool ConsoleBridge::freezeHistory(const QString &generation)
{
    const auto result = results_.value("history").toMap();
    if (!ready() || preview_ || result.value("state") != "Ready" || generation.isEmpty()
        || result.value("generation") != generation || result.value("rows").toList().isEmpty()) {
        return reject("历史结果已变化，请重新选择导出");
    }
    // Retain the original, implicitly shared projection. In particular, never
    // round-trip uint64 IDs or missing-field flags through a JS Number.
    frozenHistory_ = result;
    return true;
}

bool ConsoleBridge::exportFrozenHistory(const QString &generation, const QUrl &destination)
{
    if (generation.isEmpty() || frozenHistory_.value("generation") != generation) {
        return reject("没有对应的历史快照");
    }
    const auto snapshot = std::exchange(frozenHistory_, {});
    if (!destination.isLocalFile() || !ready() || inbox_.snapshot().storage_degraded
        || pending_.contains(QueryKind::ExportHistory)) {
        return reject("当前无法导出历史快照，请检查路径或稍后再试");
    }
    return enqueue(QueryKind::ExportHistory, parseFilter(snapshot.value("filter").toMap()),
                   destination.toLocalFile(), false, false, snapshot.value("rows").toList());
}

bool ConsoleBridge::exportHistory(const QVariantMap &filter, const QString &path)
{
    return request(QueryKind::ExportHistory, filter, path);
}

bool ConsoleBridge::exportAlarmsCsv(const QVariantMap &filter, const QString &path)
{
    return request(QueryKind::ExportAlarms, filter, path);
}

bool ConsoleBridge::request(QueryKind kind, const QVariantMap &filter, const QString &path)
{
    if (closing_ || !startup_.canRead) {
        return false;
    }
    if (kind == QueryKind::Rules && ruleEditLocked()) {
        // A manual refresh can share the exact post-commit read, never
        // replace it, cancel it, or acknowledge a failed readback.
        if (ruleEdit_ == RuleEdit::Reading && filter.isEmpty()) {
            return true;
        }
        return reject(canRetryRulesReload() ? "请重试规则回读" : "正在提交或回读规则");
    }
    if (isExport(kind)) {
        if (!ready() || inbox_.snapshot().storage_degraded) {
            return reject("当前仅允许读取历史，禁止导出");
        }
        if (pending_.contains(kind)) {
            return reject("导出正在进行");
        }
    }
    try {
        return enqueue(kind, parseFilter(filter), path);
    } catch (const std::exception &e) {
        pending_.erase(kind);
        if (kind == QueryKind::Alarms) {
            alarmPollingPaused_ = true;
            alarms_.replace({});
        }
        QVariantMap err {{"state", "Error"}, {"error", QString::fromUtf8(e.what())},
                         {"generation", QString::number(++generation_)}};
        if (kind == QueryKind::History || kind == QueryKind::Statistics) {
            err["filter"] = filter;
        }
        results_[queryName(kind)] = err;
        emit resultsChanged();
        return false;
    }
}

void ConsoleBridge::reloadRules()
{
    if (submittedRule_) {
        message_ = "规则已提交，正在回读新版本";
    } else if (canRetryRulesReload()) {
        message_ = "已请求重新读取启动规则";
    }
    ruleEdit_ = RuleEdit::Reading;
    enqueue(QueryKind::Rules, {}, {}, true, true);
}

bool ConsoleBridge::retryRulesReload()
{
    if (!canRetryRulesReload()) {
        return false;
    }
    reloadRules();
    emit changed();
    return true;
}

bool ConsoleBridge::enqueue(QueryKind kind, HistoryQueryFilter filter,
                            const QString &path, bool background, bool ruleReadback,
                            QVariantList frozenHistory)
{
    if (closing_ || !startup_.canRead || (kind == QueryKind::Rules && ruleEditLocked() && !ruleReadback)) {
        return false;
    }
    if (kind == QueryKind::History || kind == QueryKind::ExportHistory) {
        filter = boundedHistory(filter);
    }
    if (kind == QueryKind::Alarms) {
        alarmPollingPaused_ = false;
        alarmFilter_ = filter;
        alarmClock_.restart();
        alarmsDirty_ = false;
    }
    const auto serial = ++generation_;
    if (ruleReadback) {
        ruleReadGeneration_ = serial;
    }
    pending_[kind] = serial;
    QVariantMap status {{"state", "Loading"}, {"generation", QString::number(serial)}};
    if (kind == QueryKind::History || kind == QueryKind::Statistics) {
        QVariantMap applied {{"deviceId", filter.device_id},
                            {"fromUtcMs", QString::number(filter.from_utc_ms)},
                            {"toUtcMs", QString::number(filter.to_utc_ms)}};
        if (filter.filter_batch) {
            applied["batchId"] = batchHex(filter.run_batch_id);
        }
        status["filter"] = applied;
    }
    if (kind == QueryKind::Extension && lastExtensionBatch_ == health_.active_batch_id
        && !lastExtensionDetails_.isEmpty()) {
        status["lastDetails"] = lastExtensionDetails_;
        status["lastMeta"] = lastExtensionMeta_;
    }
    results_[queryName(kind)] = status;
    worker_.queries.submit({kind, serial, filter, path, background, std::move(frozenHistory)});
    emit resultsChanged();
    return true;
}

void ConsoleBridge::acceptResult(const QueryResult &result)
{
    const auto &request = result.request;
    const auto kind = request.kind;
    if (closing_) {
        // completed() is queued before the action thread can report closed().
        if (isExport(kind) && !result.error.isEmpty()) {
            emit closeError(queryName(kind) + " " + request.path + " " + result.error);
        }
        return;
    }
    if (!pending_.contains(kind) || pending_.at(kind) != request.generation) {
        return;
    }
    pending_.erase(kind);
    if (kind == QueryKind::Extension) {
        extensionClock_.restart();
        extensionInterval_ = result.elapsedMs > 1500 ? 10000 : 2000;
        if (!extensionVisible_ || !request.filter.filter_batch
            || request.filter.run_batch_id != health_.active_batch_id
            || request.filter.run_batch_id != inbox_.snapshot().active_batch_id) {
            invalidateExtension();
            return;
        }
    }
    QVariantMap status {{"generation", QString::number(request.generation)},
                        {"elapsedMs", QString::number(result.elapsedMs)}};
    if (kind == QueryKind::History || kind == QueryKind::Statistics) {
        status["filter"] = results_.value(queryName(kind)).toMap().value("filter");
    }
    QString error = result.error;
    const bool authoritative = kind == QueryKind::Rules && ruleEdit_ == RuleEdit::Reading
        && request.generation == ruleReadGeneration_;
    if (authoritative && submittedRule_ && error.isEmpty()) {
        const bool found = std::any_of(result.rules.begin(), result.rules.end(), [this](const auto &r) {
            return r.rule_id == submittedRule_->rule_id && r.device_id == submittedRule_->device_id
                && r.rule_version > submittedRule_->rule_version;
        });
        if (!found) {
            error = "未读到刚提交的目标规则新版本";
        }
    }
    if (!error.isEmpty()) {
        status["state"] = "Error";
        status["error"] = kind == QueryKind::Extension ? "扩展不可用 " + error : error;
        if (kind == QueryKind::Extension) {
            lastExtensionBatch_ = {};
            lastExtensionDetails_.clear();
            lastExtensionMeta_.clear();
        }
    } else {
        if (kind == QueryKind::Alarms) {
            alarms_.refresh(result.rows);
        } else if (kind == QueryKind::Rules) {
            rules_.setRules(result.rules);
        }
        status["state"] = "Ready";
        status["empty"] = result.rows.isEmpty() && kind != QueryKind::Extension && !isExport(kind);
        status["rows"] = result.rows;
        status["details"] = result.details;
        status["fromUtcMs"] = QString::number(request.filter.from_utc_ms);
        status["toUtcMs"] = QString::number(request.filter.to_utc_ms);
        if (kind == QueryKind::Extension) {
            lastExtensionBatch_ = request.filter.run_batch_id;
            lastExtensionDetails_ = result.details;
            lastExtensionMeta_ = {{"generation", QString::number(request.generation)},
                                  {"fromUtcMs", QString::number(request.filter.from_utc_ms)},
                                  {"toUtcMs", QString::number(request.filter.to_utc_ms)},
                                  {"elapsedMs", QString::number(result.elapsedMs)}};
            status["lastDetails"] = lastExtensionDetails_;
            status["lastMeta"] = lastExtensionMeta_;
        }
    }
    results_[queryName(kind)] = status;
    if (authoritative) {
        ruleReadGeneration_ = 0;
        ruleEdit_ = error.isEmpty() ? RuleEdit::Idle : RuleEdit::Failed;
        if (!error.isEmpty()) {
            message_ = "规则回读失败，请重试回读 " + error;
        } else if (submittedRule_) {
            submittedRule_.reset();
            message_ = "已回读规则新版本";
        }
        emit changed();
    }
    emit resultsChanged();
}

void ConsoleBridge::setExtensionVisible(bool visible)
{
    if (closing_ || extensionVisible_ == visible) {
        return;
    }
    extensionVisible_ = visible;
    invalidateExtension();
}

void ConsoleBridge::invalidateExtension()
{
    worker_.queries.cancelExtension();
    pending_.erase(QueryKind::Extension);
    lastExtensionBatch_ = {};
    lastExtensionDetails_.clear();
    lastExtensionMeta_.clear();
    const QString reason = !startup_.hasExtension ? "扩展未启用"
        : !extensionVisible_ ? "扩展页面已关闭" : "等待当前批次报告";
    results_["extension"] = QVariantMap{{"state", "Disabled"}, {"message", reason}};
    emit resultsChanged();
}

void ConsoleBridge::poll()
{
    if (closing_ || !startup_.canRead) {
        return;
    }
    // Poll even if the badge count stayed constant, e.g. a physical
    // recovery does not automatically acknowledge the alarm.
    if (!alarmPollingPaused_ && !pending_.contains(QueryKind::Alarms)
        && (!alarmClock_.isValid() || alarmClock_.elapsed() >= (alarmsDirty_ ? 500 : 3000))) {
        enqueue(QueryKind::Alarms, alarmFilter_, {}, true);
    }
    if (startup_.hasExtension && extensionVisible_ && health_.active_batch_id != BatchId{}
        && !pending_.contains(QueryKind::Extension)
        && (!extensionClock_.isValid() || extensionClock_.elapsed() >= extensionInterval_)) {
        HistoryQueryFilter filter;
        filter.filter_batch = true;
        filter.run_batch_id = health_.active_batch_id;
        extensionClock_.restart();
        enqueue(QueryKind::Extension, boundedHistory(filter), {}, true);
    }
}

} // namespace fdm::client

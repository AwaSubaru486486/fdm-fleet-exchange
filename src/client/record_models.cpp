#include "client_models.h"

#include "codec.h"

#include <QSet>

namespace fdm::client {
using namespace common;

RowModel::RowModel(const QVariantMap &schema)
{
    int role = Qt::UserRole;
    for (const auto &name : schema.keys()) {
        roles_.insert(++role, name.toLatin1());
    }
}

int RowModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QVariant RowModel::data(const QModelIndex &index, int role) const
{
    return get(index.row()).value(QString::fromLatin1(roles_.value(role)));
}

QVariantMap RowModel::get(int row) const
{
    return rows_.value(row).toMap();
}

void RowModel::replace(QVariantList rows)
{
    if (rows_ == rows) {
        return;
    }
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
}

QList<int> RowModel::updateRow(int row, const QVariantMap &next)
{
    const auto old = get(row);
    QList<int> changed;
    if (old != next) {
        for (auto it = roles_.cbegin(); it != roles_.cend(); ++it) {
            const auto key = QString::fromLatin1(it.value());
            if (old.value(key) != next.value(key)) {
                changed.append(it.key());
            }
        }
        rows_[row] = next;
    }
    return changed;
}

static bool consistentEvidence(const CommandDispatchRecord &r)
{
    return !r.has_evidence || (r.request.cmd_id != 0 && r.request.cmd_id == r.evidence.cmd_id
        && r.exec_status == r.evidence.exec_status && validateCommandEvidence(r.evidence).ok);
}

QVariantMap commandRow(const CommandDispatchRecord &r)
{
    const auto &request = r.request;
    QVariantMap evidence;
    const bool consistent = consistentEvidence(r);
    if (consistent && r.has_evidence) {
        const auto &e = r.evidence;
        evidence = {{"cmdId", QString::number(e.cmd_id)}, {"execStatus", int(e.exec_status)},
                    {"timeUtcMs", QString::number(e.evidence_time_utc_ms)},
                    {"deviceVersion", e.applied_device_version},
                    {"globalControlVersion", e.applied_global_control_version},
                    {"deviceState", int(e.device_state)}, {"faultMask", e.fault_mask},
                    {"summary", QString::fromStdString(e.state_summary)}};
    }
    QVariantMap args;
    CommandParams params;
    if (decodeCommandParams(request.cmd_type, request.params, &params)) {
        if (auto *job = std::get_if<InsertJobCommandParams>(&params)) {
            args = {{"jobId", QString::number(job->job_id)}, {"totalLayers", job->total_layers},
                    {"layerDurationS", job->layer_duration_s}, {"estimatedMg", job->estimated_filament_mg}};
        } else if (auto *cancel = std::get_if<CancelJobCommandParams>(&params)) {
            args.insert("jobId", QString::number(cancel->job_id));
        } else if (auto *fault = std::get_if<FaultCommandParams>(&params)) {
            args.insert("fault", faultMask(fault->fault));
        } else {
            args.insert("speed", std::get<SetSpeedCommandParams>(params).speed_multiplier_centi);
        }
    }
    return {{"batchId", batchHex(r.run_batch_id)}, {"requestId", QString::number(r.request_id)},
            {"cmdId", QString::number(request.cmd_id)}, {"deviceId", request.device_id},
            {"cmdType", int(request.cmd_type)}, {"scope", int(request.target_scope)}, {"params", args},
            {"issuedUtcMs", QString::number(r.issued_utc_ms)}, {"ctrlGen", r.issued_ctrl_gen},
            {"lifecycle", int(r.lifecycle)}, {"execStatus", int(r.exec_status)},
            {"archiveStatus", int(r.archive_status)}, {"hasEvidence", consistent && r.has_evidence},
            {"evidence", evidence}, {"detail", consistent ? QString::fromStdString(r.status_detail)
                                                         : QStringLiteral("指令执行证据不匹配")}};
}

CommandModel::CommandModel() : RowModel(commandRow({})) {}

void CommandModel::merge(CommandDispatchRecord record)
{
    if (!consistentEvidence(record)) {
        return; // Never advance the lifecycle with another command's evidence.
    }
    using Life = CommandLifecycle;
    const Key cmd {record.run_batch_id, record.request.cmd_id};
    const Key request {record.run_batch_id, record.request_id};
    int row = rowCount();
    if (cmd.second && byCommand_.contains(cmd)) {
        row = byCommand_.at(cmd);
    } else if (request.second && byRequest_.contains(request)) {
        const int candidate = byRequest_.at(request);
        // A restarted console can reuse a request number. Once assigned,
        // distinct command numbers in one batch must remain distinct.
        if (!records_.at(candidate).request.cmd_id || !cmd.second) {
            row = candidate;
        }
    }
    if (row == rowCount()) {
        beginInsertRows({}, row, row);
        records_.push_back(record);
        rows_.append(commandRow(record));
        endInsertRows();
    } else {
        auto &old = records_.at(row);
        // A terminal receipt is for the result, not the earlier intent.
        // Never let a delayed intent replace the result's archive status.
        if (old.lifecycle == record.lifecycle) {
            if (old.archive_status == ArchiveStatus::Pending) {
                old.archive_status = record.archive_status;
            }
            if (!old.has_evidence && record.has_evidence) {
                old.has_evidence = true;
                old.evidence = record.evidence;
                old.exec_status = record.exec_status;
            }
            if (!old.request.cmd_id && record.request.cmd_id) {
                old.request = record.request;
                old.issued_utc_ms = record.issued_utc_ms;
                old.issued_ctrl_gen = record.issued_ctrl_gen;
            }
            if (old.status_detail.empty()) {
                old.status_detail = record.status_detail;
            }
        } else if (old.lifecycle == Life::NotSent
                   || (old.lifecycle == Life::SentPending && record.lifecycle != Life::NotSent)) {
            old = record;
        } else {
            return;
        }
        rows_[row] = commandRow(old);
        emit dataChanged(index(row), index(row));
    }
    if (cmd.second) {
        byCommand_[cmd] = row;
    }
    if (request.second && !cmd.second) {
        byRequest_[request] = row;
    } else if (byRequest_.contains(request) && byRequest_.at(request) == row) {
        byRequest_.erase(request);
    }
}

QVariantMap alarmRow(const AlarmRecord &a)
{
    return {{"batchId", batchHex(a.run_batch_id)}, {"eventId", QString::number(a.event_id)},
            {"deviceId", a.device_id}, {"ruleId", QString::number(a.rule_id)},
            {"ruleVersion", a.rule_version}, {"severity", int(a.severity)},
            {"threshold", QString::number(a.effective_threshold)},
            {"raisedUtcMs", QString::number(a.raised_utc_ms)}, {"endedUtcMs", QString::number(a.ended_utc_ms)},
            {"phase", int(a.phase)}, {"acknowledged", a.acknowledged}, {"reminderCount", a.reminder_count},
            {"clock", int(a.clock)}, {"hasRemindAnchor", a.has_remind_anchor},
            {"lastRemindedProcessMs", QString::number(a.last_reminded_process_ms)},
            {"lastRemindedUtcMs", QString::number(a.last_reminded_real_utc_ms)},
            {"anchorUnknown", a.remind_anchor_unknown_after_restart}};
}

using AlarmKey = std::pair<QString, QString>;

static AlarmKey alarmKey(const QVariant &row)
{
    const auto fields = row.toMap();
    return {fields.value("batchId").toString(), fields.value("eventId").toString()};
}

QVariantMap AlarmModel::find(const QString &batch, const QString &event) const
{
    const AlarmKey key{batch, event};
    for (const auto &row : rows_) {
        if (alarmKey(row) == key) {
            return row.toMap();
        }
    }
    return {};
}

void AlarmModel::refresh(const QVariantList &rows)
{
    // Keep delegates and persistent indexes for surviving events, even
    // when another batch reuses an event ID or the query order changes.
    if (rows_ == rows) {
        return;
    }
    QSet<AlarmKey> incoming;
    for (const auto &row : rows) {
        incoming.insert(alarmKey(row));
    }
    if (incoming.size() != rows.size()) {
        replace(rows);
        return;
    }
    for (int end = rowCount(); end > 0;) {
        int first = end;
        while (first > 0 && !incoming.contains(alarmKey(rows_.at(first - 1)))) {
            --first;
        }
        if (first < end) {
            beginRemoveRows({}, first, end - 1);
            rows_.remove(first, end - first);
            endRemoveRows();
        }
        end = first - 1;
    }
    QSet<AlarmKey> retained;
    for (const auto &row : std::as_const(rows_)) {
        retained.insert(alarmKey(row));
    }
    for (int i = 0; i < rows.size();) {
        const auto key = alarmKey(rows[i]);
        if (retained.contains(key)) {
            int at = i;
            while (at < rowCount() && alarmKey(rows_[at]) != key) {
                ++at;
            }
            if (at != i) {
                beginMoveRows({}, at, at, {}, i);
                rows_.move(at, i);
                endMoveRows();
            }
            const auto roles = updateRow(i, rows[i].toMap());
            if (!roles.isEmpty()) {
                emit dataChanged(index(i), index(i), roles);
            }
            ++i;
            continue;
        }
        int end = i + 1;
        while (end < rows.size() && !retained.contains(alarmKey(rows[end]))) {
            ++end;
        }
        beginInsertRows({}, i, end - 1);
        rows_.insert(i, end - i, QVariant{});
        for (; i < end; ++i) {
            rows_[i] = rows[i];
        }
        endInsertRows();
    }
}

QVariantMap ruleRow(const AlarmRule &r)
{
    return {{"ruleId", QString::number(r.rule_id)}, {"ruleVersion", r.rule_version},
            {"deviceId", r.device_id}, {"field", int(r.field)}, {"kind", int(r.kind)},
            {"triggerBelow", r.trigger_below}, {"threshold", QString::number(r.threshold_value)},
            {"durationMs", r.duration_ms}, {"rate", QString::number(r.rate_threshold_per_s)},
            {"suppressionMs", r.suppression_window_ms}, {"clock", int(r.clock)},
            {"severity", int(r.severity)}};
}

void RuleModel::setRules(const std::vector<AlarmRule> &rules)
{
    rules_.clear();
    for (const auto &rule : rules) {
        rules_[{rule.rule_id, rule.device_id}] = rule;
    }
    QVariantList rows;
    for (const auto &entry : rules_) {
        rows.append(ruleRow(entry.second));
    }
    replace(std::move(rows));
}

const AlarmRule *RuleModel::find(std::uint64_t id, unsigned device) const
{
    auto it = rules_.find({id, device});
    if (it == rules_.end()) {
        it = rules_.find({id, 0});
    }
    return it == rules_.end() ? nullptr : &it->second;
}

QVariantMap RuleModel::effective(const QString &id, unsigned device) const
{
    const auto *rule = find(id.toULongLong(), device);
    return rule ? ruleRow(*rule) : QVariantMap{};
}

} // namespace fdm::client

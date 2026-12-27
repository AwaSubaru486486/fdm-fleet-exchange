#include "storage.h"

#include <stdexcept>
#include <utility>

namespace fdm::common::storage {

std::string store(QSqlDatabase &db, const AlarmRule &rule)
{
    execute(db, R"(
        INSERT INTO rules (rule_id, device_id, rule_version, field, kind, trigger_below,
                           threshold_value, duration_ms, rate_threshold_per_s,
                           suppression_window_ms, clock, severity)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (rule_id, device_id) DO UPDATE SET
            rule_version=excluded.rule_version, field=excluded.field, kind=excluded.kind,
            trigger_below=excluded.trigger_below, threshold_value=excluded.threshold_value,
            duration_ms=excluded.duration_ms, rate_threshold_per_s=excluded.rate_threshold_per_s,
            suppression_window_ms=excluded.suppression_window_ms,
            clock=excluded.clock, severity=excluded.severity
    )", {decimal(rule.rule_id), rule.device_id, rule.rule_version, static_cast<int>(rule.field),
         static_cast<int>(rule.kind), rule.trigger_below, static_cast<qlonglong>(rule.threshold_value),
         rule.duration_ms, static_cast<qlonglong>(rule.rate_threshold_per_s),
         rule.suppression_window_ms, static_cast<int>(rule.clock), static_cast<int>(rule.severity)});
    return {};
}

std::vector<AlarmRule> loadRules(QSqlDatabase &db)
{
    static const QStringList columns {
        "rule_id", "device_id", "rule_version", "field", "kind", "trigger_below",
        "threshold_value", "duration_ms", "rate_threshold_per_s", "suppression_window_ms",
        "clock", "severity"
    };
    static const QString select = "SELECT " + columns.join(',') + " FROM rules";
    QSqlQuery query = execute(db, select + " ORDER BY length(rule_id), rule_id, device_id");
    verifyColumns(query, columns);
    std::vector<AlarmRule> rules;
    while (nextRow(query)) {
        const SqlRow row(query, columns);
        AlarmRule rule;
        rule.rule_id = row.u64(0);
        rule.device_id = row.u32(1);
        rule.rule_version = row.u32(2);
        rule.field = row.enumeration(3, TelemetryFieldIndex::HotendTemperature, TelemetryFieldIndex::FaultMask);
        rule.kind = row.enumeration(4, AlarmRuleKind::OverLimit, AlarmRuleKind::RateOfChange);
        rule.trigger_below = row.boolean(5);
        rule.threshold_value = row.i64(6);
        rule.duration_ms = row.u32(7);
        rule.rate_threshold_per_s = row.i64(8);
        rule.suppression_window_ms = row.u32(9);
        rule.clock = row.enumeration(10, AlarmClock::Process, AlarmClock::Real);
        rule.severity = row.enumeration(11, AlarmSeverity::Info, AlarmSeverity::Critical);
        rules.push_back(rule);
    }
    return rules;
}

std::string store(QSqlDatabase &db, const AlarmRecord &alarm)
{
    // The triggering rule, threshold, severity and raised time belong to the original event.
    execute(db, R"(
        INSERT INTO alarms (run_batch_id, event_id, device_id, rule_id, rule_version,
            severity, effective_threshold, raised_utc_ms, ended_utc_ms, phase, acknowledged,
            reminder_count, clock, has_remind_anchor, last_reminded_process_ms,
            last_reminded_real_utc_ms, remind_anchor_unknown_after_restart)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (run_batch_id, event_id) DO UPDATE SET
            ended_utc_ms=excluded.ended_utc_ms, phase=excluded.phase,
            acknowledged=CASE WHEN alarms.acknowledged != 0 OR excluded.acknowledged != 0
                              THEN 1 ELSE 0 END,
            reminder_count=excluded.reminder_count,
            clock=excluded.clock, has_remind_anchor=excluded.has_remind_anchor,
            last_reminded_process_ms=excluded.last_reminded_process_ms,
            last_reminded_real_utc_ms=excluded.last_reminded_real_utc_ms,
            remind_anchor_unknown_after_restart=excluded.remind_anchor_unknown_after_restart
    )", {hex(alarm.run_batch_id), decimal(alarm.event_id), alarm.device_id, decimal(alarm.rule_id),
         alarm.rule_version, static_cast<int>(alarm.severity),
         static_cast<qlonglong>(alarm.effective_threshold), decimal(alarm.raised_utc_ms),
         decimal(alarm.ended_utc_ms), static_cast<int>(alarm.phase), alarm.acknowledged,
         alarm.reminder_count, static_cast<int>(alarm.clock), alarm.has_remind_anchor,
         decimal(alarm.last_reminded_process_ms), decimal(alarm.last_reminded_real_utc_ms),
         alarm.remind_anchor_unknown_after_restart});
    return {};
}

std::vector<AlarmRecord> loadAlarms(QSqlDatabase &db, const HistoryQueryFilter &filter)
{
    static const QStringList columns {
        "run_batch_id", "event_id", "device_id", "rule_id", "rule_version", "severity",
        "effective_threshold", "raised_utc_ms", "ended_utc_ms", "phase", "acknowledged",
        "reminder_count", "clock", "has_remind_anchor", "last_reminded_process_ms",
        "last_reminded_real_utc_ms", "remind_anchor_unknown_after_restart"
    };
    static const QString select = "SELECT " + columns.join(',') + " FROM alarms";
    QString extra;
    QVariantList values;
    if (filter.filter_severity) {
        extra = " AND severity = ?";
        values << static_cast<int>(filter.severity);
    }
    QSqlQuery query = selectRows(db, filter, select, "raised_utc_ms",
                                 "run_batch_id, length(event_id), event_id", extra, values);
    verifyColumns(query, columns);
    std::vector<AlarmRecord> alarms;
    while (nextRow(query)) {
        const SqlRow row(query, columns);
        AlarmRecord alarm;
        alarm.run_batch_id = row.batchId(0);
        alarm.event_id = row.u64(1);
        alarm.device_id = row.u32(2);
        alarm.rule_id = row.u64(3);
        alarm.rule_version = row.u32(4);
        alarm.severity = row.enumeration(5, AlarmSeverity::Info, AlarmSeverity::Critical);
        alarm.effective_threshold = row.i64(6);
        alarm.raised_utc_ms = row.u64(7);
        alarm.ended_utc_ms = row.u64(8);
        alarm.phase = row.enumeration(9, AlarmPhase::Active, AlarmPhase::BatchEndedRecoveryUnknown);
        alarm.acknowledged = row.boolean(10);
        alarm.reminder_count = row.u32(11);
        alarm.clock = row.enumeration(12, AlarmClock::Process, AlarmClock::Real);
        alarm.has_remind_anchor = row.boolean(13);
        alarm.last_reminded_process_ms = row.u64(14);
        alarm.last_reminded_real_utc_ms = row.u64(15);
        alarm.remind_anchor_unknown_after_restart = row.boolean(16);
        alarms.push_back(alarm);
    }
    return alarms;
}

static QVariant textValue(const std::string &bytes)
{
    const QString text = QString::fromUtf8(bytes);
    if (text.toStdString() == bytes) {
        return text;
    }
    // The wire contract bounds the byte count but does not validate UTF-8.
    // Preserve opaque evidence instead of silently inserting replacement characters.
    return QByteArray::fromStdString(bytes);
}

std::string store(QSqlDatabase &db, const CommandDispatchRecord &command)
{
    const CmdRequestPayload &request = command.request;
    const CommandStateEvidence &evidence = command.evidence;
    execute(db, R"(
        INSERT INTO commands (run_batch_id, cmd_id, request_id, target_scope, device_id, cmd_type,
            params, param_digest, issued_utc_ms, issued_ctrl_gen, lifecycle, exec_status,
            has_evidence, evidence_cmd_id, evidence_exec_status, evidence_time_utc_ms,
            applied_device_version, applied_global_control_version, device_state, fault_mask,
            state_summary, archive_status, status_detail)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (run_batch_id, cmd_id) DO UPDATE SET
            request_id=excluded.request_id, target_scope=excluded.target_scope,
            device_id=excluded.device_id, cmd_type=excluded.cmd_type, params=excluded.params,
            param_digest=excluded.param_digest, issued_utc_ms=excluded.issued_utc_ms,
            issued_ctrl_gen=excluded.issued_ctrl_gen, lifecycle=excluded.lifecycle,
            exec_status=excluded.exec_status, has_evidence=excluded.has_evidence,
            evidence_cmd_id=excluded.evidence_cmd_id, evidence_exec_status=excluded.evidence_exec_status,
            evidence_time_utc_ms=excluded.evidence_time_utc_ms,
            applied_device_version=excluded.applied_device_version,
            applied_global_control_version=excluded.applied_global_control_version,
            device_state=excluded.device_state, fault_mask=excluded.fault_mask,
            state_summary=excluded.state_summary, archive_status=excluded.archive_status,
            status_detail=excluded.status_detail
    )", {hex(command.run_batch_id), decimal(request.cmd_id), decimal(command.request_id),
         static_cast<int>(request.target_scope), request.device_id, static_cast<int>(request.cmd_type),
         hex(request.params), hex(request.param_digest), decimal(command.issued_utc_ms),
         command.issued_ctrl_gen, static_cast<int>(command.lifecycle), static_cast<int>(command.exec_status),
         command.has_evidence, decimal(evidence.cmd_id), static_cast<int>(evidence.exec_status),
         decimal(evidence.evidence_time_utc_ms), evidence.applied_device_version,
         evidence.applied_global_control_version, static_cast<int>(evidence.device_state),
         evidence.fault_mask, textValue(evidence.state_summary),
         static_cast<int>(ArchiveStatus::Committed), textValue(command.status_detail)});
    return {};
}

std::vector<CommandDispatchRecord> loadCommands(QSqlDatabase &db, const HistoryQueryFilter &filter)
{
    static const QStringList columns {
        "run_batch_id", "request_id", "cmd_id", "target_scope", "device_id", "cmd_type",
        "params", "param_digest", "issued_utc_ms", "issued_ctrl_gen", "lifecycle", "exec_status",
        "has_evidence", "evidence_cmd_id", "evidence_exec_status", "evidence_time_utc_ms",
        "applied_device_version", "applied_global_control_version", "device_state", "fault_mask",
        "state_summary", "archive_status", "status_detail"
    };
    static const QString select = "SELECT " + columns.join(',') + " FROM commands";
    QString extra;
    QVariantList values;
    if (filter.only_pending_commands) {
        extra = " AND lifecycle = ?";
        values << static_cast<int>(CommandLifecycle::SentPending);
    }
    QSqlQuery query = selectRows(db, filter, select, "issued_utc_ms",
                                 "run_batch_id, length(cmd_id), cmd_id", extra, values);
    verifyColumns(query, columns);
    std::vector<CommandDispatchRecord> commands;
    while (nextRow(query)) {
        const SqlRow row(query, columns);
        CommandDispatchRecord command;
        command.run_batch_id = row.batchId(0);
        command.request_id = row.u64(1);
        CmdRequestPayload &request = command.request;
        request.cmd_id = row.u64(2);
        request.target_scope = row.enumeration(3, CommandScope::SingleDevice, CommandScope::Fleet);
        request.device_id = row.u32(4);
        request.cmd_type = row.enumeration(5, CommandType::InjectFault, CommandType::SetSpeedMultiplier);
        const QByteArray params = row.hexBytes(6);
        request.params.assign(params.begin(), params.end());
        request.param_digest = row.digest(7);
        command.issued_utc_ms = row.u64(8);
        command.issued_ctrl_gen = row.u32(9);
        command.lifecycle = row.enumeration(10, CommandLifecycle::NotSent, CommandLifecycle::UnknownStopped);
        command.exec_status = row.enumeration(11, CommandExecStatus::Accepted, CommandExecStatus::Expired);
        command.has_evidence = row.boolean(12);
        CommandStateEvidence &evidence = command.evidence;
        evidence.cmd_id = row.u64(13);
        evidence.exec_status = row.enumeration(14, CommandExecStatus::Accepted, CommandExecStatus::Expired);
        evidence.evidence_time_utc_ms = row.u64(15);
        evidence.applied_device_version = row.u32(16);
        evidence.applied_global_control_version = row.u32(17);
        evidence.device_state = row.enumeration(18, DeviceState::Offline, DeviceState::Stopping);
        evidence.fault_mask = row.u32(19);
        evidence.state_summary = row.bytes(20);
        command.archive_status = row.enumeration(21, ArchiveStatus::Pending, ArchiveStatus::Failed);
        command.status_detail = row.bytes(22);
        commands.push_back(std::move(command));
    }
    return commands;
}

std::string store(QSqlDatabase &db, const TaskTerminalRecord &task)
{
    if (task.state != TaskTerminalState::Completed && task.state != TaskTerminalState::Canceled) {
        throw std::runtime_error("Task has no explicit terminal state");
    }
    execute(db, R"(
        INSERT INTO task_terminals (run_batch_id, device_id, job_id, sample_seq,
                                    cmd_id, ended_utc_ms, state)
        VALUES (?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (run_batch_id, device_id, job_id) DO UPDATE SET
            sample_seq=excluded.sample_seq, cmd_id=excluded.cmd_id,
            ended_utc_ms=excluded.ended_utc_ms, state=excluded.state
        WHERE NOT (task_terminals.state = ? AND excluded.state = ?)
    )", {hex(task.run_batch_id), task.device_id, decimal(task.job_id), decimal(task.sample_seq),
         decimal(task.cmd_id), decimal(task.ended_utc_ms), static_cast<int>(task.state),
         static_cast<int>(TaskTerminalState::Canceled), static_cast<int>(TaskTerminalState::Completed)});
    return {};
}

std::vector<TaskTerminalRecord> loadTasks(QSqlDatabase &db, const HistoryQueryFilter &filter)
{
    static const QStringList columns {
        "run_batch_id", "device_id", "job_id", "sample_seq", "cmd_id", "ended_utc_ms", "state"
    };
    static const QString select = "SELECT " + columns.join(',') + " FROM task_terminals";
    // Filtering out malformed states in SQL would mask corrupt terminal records.
    QSqlQuery query = selectRows(db, filter, select, "ended_utc_ms",
                                 "run_batch_id, device_id, length(job_id), job_id");
    verifyColumns(query, columns);
    std::vector<TaskTerminalRecord> tasks;
    while (nextRow(query)) {
        const SqlRow row(query, columns);
        TaskTerminalRecord task;
        task.run_batch_id = row.batchId(0);
        task.device_id = row.u32(1);
        task.job_id = row.u64(2);
        task.sample_seq = row.u64(3);
        task.cmd_id = row.u64(4);
        task.ended_utc_ms = row.u64(5);
        task.state = row.enumeration(6, TaskTerminalState::Completed, TaskTerminalState::Canceled);
        tasks.push_back(task);
    }
    return tasks;
}

} // namespace fdm::common::storage

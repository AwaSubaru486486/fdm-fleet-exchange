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
    QSqlQuery query = execute(db, "SELECT * FROM rules ORDER BY length(rule_id), rule_id, device_id");
    std::vector<AlarmRule> rules;
    while (nextRow(query)) {
        const SqlRow row(query);
        AlarmRule rule;
        rule.rule_id = row.u64("rule_id");
        rule.device_id = row.u32("device_id");
        rule.rule_version = row.u32("rule_version");
        rule.field = row.enumeration("field", TelemetryFieldIndex::HotendTemperature,
                                     TelemetryFieldIndex::FaultMask);
        rule.kind = row.enumeration("kind", AlarmRuleKind::OverLimit, AlarmRuleKind::RateOfChange);
        rule.trigger_below = row.boolean("trigger_below");
        rule.threshold_value = row.i64("threshold_value");
        rule.duration_ms = row.u32("duration_ms");
        rule.rate_threshold_per_s = row.i64("rate_threshold_per_s");
        rule.suppression_window_ms = row.u32("suppression_window_ms");
        rule.clock = row.enumeration("clock", AlarmClock::Process, AlarmClock::Real);
        rule.severity = row.enumeration("severity", AlarmSeverity::Info, AlarmSeverity::Critical);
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
    QString extra;
    QVariantList values;
    if (filter.filter_severity) {
        extra = " AND severity = ?";
        values << static_cast<int>(filter.severity);
    }
    QSqlQuery query = selectRows(db, filter, "SELECT * FROM alarms", "raised_utc_ms",
                                 "run_batch_id, length(event_id), event_id", extra, values);
    std::vector<AlarmRecord> alarms;
    while (nextRow(query)) {
        const SqlRow row(query);
        AlarmRecord alarm;
        alarm.run_batch_id = row.batchId();
        alarm.event_id = row.u64("event_id");
        alarm.device_id = row.u32("device_id");
        alarm.rule_id = row.u64("rule_id");
        alarm.rule_version = row.u32("rule_version");
        alarm.severity = row.enumeration("severity", AlarmSeverity::Info, AlarmSeverity::Critical);
        alarm.effective_threshold = row.i64("effective_threshold");
        alarm.raised_utc_ms = row.u64("raised_utc_ms");
        alarm.ended_utc_ms = row.u64("ended_utc_ms");
        alarm.phase = row.enumeration("phase", AlarmPhase::Active, AlarmPhase::BatchEndedRecoveryUnknown);
        alarm.acknowledged = row.boolean("acknowledged");
        alarm.reminder_count = row.u32("reminder_count");
        alarm.clock = row.enumeration("clock", AlarmClock::Process, AlarmClock::Real);
        alarm.has_remind_anchor = row.boolean("has_remind_anchor");
        alarm.last_reminded_process_ms = row.u64("last_reminded_process_ms");
        alarm.last_reminded_real_utc_ms = row.u64("last_reminded_real_utc_ms");
        alarm.remind_anchor_unknown_after_restart = row.boolean("remind_anchor_unknown_after_restart");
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
    QString extra;
    QVariantList values;
    if (filter.only_pending_commands) {
        extra = " AND lifecycle = ?";
        values << static_cast<int>(CommandLifecycle::SentPending);
    }
    QSqlQuery query = selectRows(db, filter, "SELECT * FROM commands", "issued_utc_ms",
                                 "run_batch_id, length(cmd_id), cmd_id", extra, values);
    std::vector<CommandDispatchRecord> commands;
    while (nextRow(query)) {
        const SqlRow row(query);
        CommandDispatchRecord command;
        command.run_batch_id = row.batchId();
        command.request_id = row.u64("request_id");
        CmdRequestPayload &request = command.request;
        request.cmd_id = row.u64("cmd_id");
        request.target_scope = row.enumeration("target_scope", CommandScope::SingleDevice, CommandScope::Fleet);
        request.device_id = row.u32("device_id");
        request.cmd_type = row.enumeration("cmd_type", CommandType::InjectFault, CommandType::SetSpeedMultiplier);
        const QByteArray params = row.hexBytes("params");
        request.params.assign(params.begin(), params.end());
        request.param_digest = row.digest();
        command.issued_utc_ms = row.u64("issued_utc_ms");
        command.issued_ctrl_gen = row.u32("issued_ctrl_gen");
        command.lifecycle = row.enumeration("lifecycle", CommandLifecycle::NotSent,
                                            CommandLifecycle::UnknownStopped);
        command.exec_status = row.enumeration("exec_status", CommandExecStatus::Accepted,
                                              CommandExecStatus::Expired);
        command.has_evidence = row.boolean("has_evidence");
        CommandStateEvidence &evidence = command.evidence;
        evidence.cmd_id = row.u64("evidence_cmd_id");
        evidence.exec_status = row.enumeration("evidence_exec_status", CommandExecStatus::Accepted,
                                               CommandExecStatus::Expired);
        evidence.evidence_time_utc_ms = row.u64("evidence_time_utc_ms");
        evidence.applied_device_version = row.u32("applied_device_version");
        evidence.applied_global_control_version = row.u32("applied_global_control_version");
        evidence.device_state = row.enumeration("device_state", DeviceState::Offline, DeviceState::Stopping);
        evidence.fault_mask = row.u32("fault_mask");
        evidence.state_summary = row.bytes("state_summary");
        command.archive_status = row.enumeration("archive_status", ArchiveStatus::Pending, ArchiveStatus::Failed);
        command.status_detail = row.bytes("status_detail");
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
    // Filtering out malformed states in SQL would mask corrupt terminal records.
    QSqlQuery query = selectRows(db, filter, "SELECT * FROM task_terminals", "ended_utc_ms",
                                 "run_batch_id, device_id, length(job_id), job_id");
    std::vector<TaskTerminalRecord> tasks;
    while (nextRow(query)) {
        const SqlRow row(query);
        TaskTerminalRecord task;
        task.run_batch_id = row.batchId();
        task.device_id = row.u32("device_id");
        task.job_id = row.u64("job_id");
        task.sample_seq = row.u64("sample_seq");
        task.cmd_id = row.u64("cmd_id");
        task.ended_utc_ms = row.u64("ended_utc_ms");
        task.state = row.enumeration("state", TaskTerminalState::Completed, TaskTerminalState::Canceled);
        tasks.push_back(task);
    }
    return tasks;
}

} // namespace fdm::common::storage

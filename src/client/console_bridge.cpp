#include "console_bridge.h"
#include "codec.h"
#include "strict_ids.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QFile>

namespace fdm::client {
using namespace common;
using State = SimulatorProcessState;

static bool stopReady(const ConsoleHealthState &health)
{
    return health.ctrl_handshake_ready && health.simulator_state != State::Stopped;
}

ConsoleBridge::ConsoleBridge(const ClientOptions &options, Factories factories)
    : worker_(options, std::move(factories), inbox_),
      preview_(options.uiPreview && QFile::exists(":/console/preview.json"))
{
    uiClock_.start();
    nextRequest_ = quint64(QDateTime::currentMSecsSinceEpoch()) * 1000;
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.setInterval(100);
    connect(&timer_, &QTimer::timeout, this, &ConsoleBridge::refresh);
    connect(&worker_, &ActionWorker::initialized, this, [this](const Startup &startup) {
        if (closing_) {
            return;
        }
        startup_ = startup;
        busy_ = false;
        message_ = startup.message;
        health_ = inbox_.snapshot();
        invalidateExtension();
        if (startup.canRead) {
            alarmsDirty_ = true;
            enqueue(QueryKind::Rules, {}, {}, true);
        }
        emit changed();
        emit initialized();
    }, Qt::QueuedConnection);
    connect(&worker_, &ActionWorker::replied, this, &ConsoleBridge::actionFinished, Qt::QueuedConnection);
    connect(&worker_.queries, &QueryWorker::completed, this, &ConsoleBridge::acceptResult,
            Qt::QueuedConnection);
    connect(&worker_, &ActionWorker::closeError, this, &ConsoleBridge::closeError, Qt::QueuedConnection);
    connect(&worker_, &QThread::finished, this, &ConsoleBridge::closed, Qt::QueuedConnection);
}

ConsoleBridge::~ConsoleBridge()
{
    // Normally closed() arrives after run() has returned. Stack unwinding
    // and destruction without an event loop must also release all borrowers.
    if (started_ && !worker_.isFinished()) {
        closing_ = true;
        timer_.stop();
        worker_.requestClose();
        worker_.wait();
    }
}

QVariantMap ConsoleBridge::previewData() const
{
    QFile data(":/console/preview.json");
    if (!preview_ || !data.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(data.readAll()).toVariant().toMap();
}

void ConsoleBridge::begin()
{
    if (preview_) {
        busy_ = false;
        message_ = "模拟预览";
        emit initialized();
        emit changed();
        return;
    }
    if (!started_ && !closing_) {
        started_ = true;
        timer_.start();
        worker_.start();
    }
}

void ConsoleBridge::requestExit()
{
    if (closing_) {
        return;
    }
    closing_ = true;
    timer_.stop();
    dismissConfirmation();
    ++generation_;
    pending_.clear();
    message_ = "正在保存数据并安全退出…";
    if (started_) {
        worker_.requestClose();
    }
    emit changed();
    if (!started_) {
        emit closed();
    }
}

QVariantMap ConsoleBridge::health() const
{
    const auto &h = health_;
    return {{"batchId", batchHex(h.active_batch_id)}, {"state", int(h.simulator_state)},
            {"ctrlReady", h.ctrl_handshake_ready}, {"dataReady", h.data_handshake_ready},
            {"speed", h.speed_multiplier_centi}, {"storageDegraded", h.storage_degraded},
            {"canStart", ready() && !startup_.listenAttempted && !h.storage_degraded},
            {"canStop", ready() && stopReady(h)},
            {"canRecover", ready() && startup_.listenAttempted && !h.storage_degraded
                               && h.can_recover_simulator},
            {"canDispatch", ready() && !h.storage_degraded && h.can_dispatch_command},
            {"summary", QString::fromStdString(h.status_summary)}};
}

ConsoleBridge::InFlightKey ConsoleBridge::makeInFlightKey(const BatchId &batch,
                                                          const CmdRequestPayload &command)
{
    InFlightKey key {batch, command.device_id, command.cmd_type, 0};
    CommandParams decoded;
    if (decodeCommandParams(command.cmd_type, command.params, &decoded)) {
        if (const auto *fault = std::get_if<FaultCommandParams>(&decoded)) {
            key.detail = faultMask(fault->fault);
        } else if (const auto *cancel = std::get_if<CancelJobCommandParams>(&decoded)) {
            key.detail = cancel->job_id;
        }
    }
    if (command.cmd_type == CommandType::SetSpeedMultiplier) {
        key.device = 0;
        key.detail = 0;
    }
    return key;
}

bool ConsoleBridge::commandInFlight(unsigned device, int cmdType, const QString &detail) const
{
    if (preview_ || health_.active_batch_id == BatchId{}) {
        return false;
    }
    if (cmdType < int(CommandType::InjectFault) || cmdType > int(CommandType::SetSpeedMultiplier)) {
        return false;
    }
    const auto type = CommandType(cmdType);
    const unsigned normalizedDevice = type == CommandType::SetSpeedMultiplier ? 0 : device;
    if (type == CommandType::InsertJob || type == CommandType::SetSpeedMultiplier) {
        return inFlight_.contains({health_.active_batch_id, normalizedDevice, type, 0});
    }
    if (!detail.isEmpty()) {
        const auto parsed = parseStrictU64(detail);
        return parsed.has_value()
            && inFlight_.contains({health_.active_batch_id, normalizedDevice, type, *parsed});
    }
    for (const auto &[key, guard] : inFlight_) {
        (void)guard;
        if (key.batch == health_.active_batch_id && key.device == normalizedDevice && key.type == type) {
            return true;
        }
    }
    return false;
}

bool ConsoleBridge::updateInFlight(const CommandDispatchRecord &record)
{
    if (record.run_batch_id != health_.active_batch_id) {
        return false;
    }
    const auto key = makeInFlightKey(record.run_batch_id, record.request);
    auto it = inFlight_.find(key);
    if (it == inFlight_.end()) {
        return false;
    }
    auto &guard = it->second;
    const bool matchesRequest = record.request_id != 0 && guard.requestId == record.request_id;
    const bool matchesCmd = record.request.cmd_id != 0 && guard.cmdId != 0
        && guard.cmdId == record.request.cmd_id;
    if ((!matchesRequest && !matchesCmd) || (record.request_id && !matchesRequest)
        || (guard.cmdId && record.request.cmd_id && !matchesCmd) || guard.executed) {
        return false;
    }
    if (record.request.cmd_id != 0) {
        guard.cmdId = record.request.cmd_id;
    }
    if (record.lifecycle == CommandLifecycle::NotSent) {
        inFlight_.erase(it);
        return true;
    }
    const bool invalidEvidence = !record.has_evidence || !record.request.cmd_id
        || record.request.cmd_id != record.evidence.cmd_id
        || record.exec_status != record.evidence.exec_status || !validateCommandEvidence(record.evidence).ok;
    const auto status = record.exec_status;
    if (record.lifecycle == CommandLifecycle::UnknownStopped
        || (record.lifecycle == CommandLifecycle::Concluded && (invalidEvidence
            || (status != CommandExecStatus::Executed && status != CommandExecStatus::RejectedInvalid
                && status != CommandExecStatus::RejectedConflict)))) {
        inFlight_.erase(it);
        manualNoticePending_ = busy_;
        message_ = "指令结果未知，已停止自动对账，请人工核实现场状态";
        return true;
    }
    if (record.lifecycle == CommandLifecycle::Concluded) {
        if (record.has_evidence && record.exec_status == CommandExecStatus::Executed) {
            if (key.type == CommandType::InsertJob) {
                // Only 03's matched receipt carries the assigned job number.
                CommandParams params;
                if (decodeCommandParams(key.type, record.request.params, &params)) {
                    if (const auto *insert = std::get_if<InsertJobCommandParams>(&params))
                        guard.assignedJob = insert->job_id;
                }
            }
            guard.executed = true;
            guard.receiptRevision = devices_.sampleRevision();
            guard.expectedDeviceVersion = record.evidence.applied_device_version;
            guard.expectedGlobalVersion = record.evidence.applied_global_control_version;
            return true;
        }
        inFlight_.erase(it);
        return true;
    }
    return false;
}

bool ConsoleBridge::pruneInFlight()
{
    bool changedAny = false;
    for (auto it = inFlight_.begin(); it != inFlight_.end();) {
        const auto &key = it->first;
        auto &guard = it->second;
        if (key.batch != health_.active_batch_id) {
            it = inFlight_.erase(it);
            changedAny = true;
            continue;
        }
        if (!guard.executed) {
            ++it;
            continue;
        }
        const bool fleet = key.type == CommandType::SetSpeedMultiplier;
        const bool speedReached = !fleet || (guard.expectedSpeed != 0
            && health_.speed_multiplier_centi == guard.expectedSpeed);
        const auto version = fleet ? guard.expectedGlobalVersion : guard.expectedDeviceVersion;
        // A short job may finish before the first refresh containing its receipt.
        // Fence this case at submission and require the assigned job ID.
        const bool zeroInsert = !version && key.type == CommandType::InsertJob;
        const auto detail = zeroInsert ? guard.assignedJob : key.detail;
        const auto after = zeroInsert ? guard.submittedRevision : guard.receiptRevision;
        if (speedReached && devices_.projects(key.type, key.device, detail, version, after)) {
            if (guard.verificationNotified) {
                message_ = QString("设备 %1 已核实任务 %2 的打印或完成采样，插单门禁已解除")
                    .arg(key.device, 3, 10, QChar('0')).arg(guard.assignedJob);
            }
            it = inFlight_.erase(it);
            changedAny = true;
        } else {
            if (zeroInsert && !guard.verificationNotified) {
                guard.verificationNotified = true;
                manualNoticePending_ = busy_;
                message_ = QString("设备 %1 插单 %2（任务 %3）缺少匹配采样，仍禁止重复插单。请人工核实指令记录和现场，"
                                   "等待匹配采样，或在控制台状态中确认停止模拟器，停机后解除。")
                    .arg(key.device, 3, 10, QChar('0')).arg(guard.cmdId)
                    .arg(guard.assignedJob ? QString::number(guard.assignedJob) : QStringLiteral("未知"));
                changedAny = true;
            }
            ++it;
        }
    }
    return changedAny;
}

void ConsoleBridge::refresh()
{
    if (closing_) {
        return;
    }
    auto frame = inbox_.take();
    const auto old = health();
    const int previousOnline = online();
    const bool switched = health_.active_batch_id != frame.health.active_batch_id;
    const bool terminated = health_.simulator_state != frame.health.simulator_state
        && (frame.health.simulator_state == State::Stopped || frame.health.simulator_state == State::CrashedExited);
    health_ = frame.health;
    bool guardChanged = false;
    if (switched) {
        dismissConfirmation();
        selectDevice(0);
        invalidateExtension();
        if (!inFlight_.empty()) {
            inFlight_.clear();
            guardChanged = true;
        }
    }
    alarmsDirty_ |= devices_.apply(frame);
    for (const auto &command : frame.commands) {
        commands_.merge(command);
        guardChanged |= updateInFlight(command);
    }
    guardChanged |= pruneInFlight();
    const bool unresolved = terminated && !inFlight_.empty();
    if (unresolved) {
        inFlight_.clear();
        guardChanged = true;
    }
    if (guardChanged) {
        ++inFlightRevision_;
    }
    const bool wasStopping = stopping_;
    if (stopping_) {
        stopping_ = false;
        if (health_.active_batch_id != stoppingBatch_) {
            message_ = "批次已变化，旧批次停机未确认";
        } else if (health_.simulator_state == State::Stopped) {
            message_ = "已确认模拟器停止";
        } else if (health_.simulator_state == State::CrashedExited) {
            message_ = "模拟器异常退出，未确认正常停机";
        } else if (stopClock_.elapsed() >= 12000) {
            message_ = "停机或排空超时，请核实状态后重试";
        } else {
            stopping_ = true;
        }
    }
    if (unresolved) {
        manualNoticePending_ = busy_;
        message_ = "模拟器已停止，请人工核实尚未确认的指令";
    }
    poll();
    if (guardChanged || wasStopping != stopping_ || old != health() || previousOnline != online()) {
        emit changed();
    }
}

void ConsoleBridge::actionFinished(const ActionReply &reply)
{
    if (closing_) {
        return;
    }
    busy_ = false;
    // A terminal notification can be delivered before the dispatch worker returns.
    if (!manualNoticePending_) message_ = reply.message;
    manualNoticePending_ = false;
    startup_.listenAttempted = reply.listenAttempted;
    if (reply.kind == ActionKind::Stop && reply.accepted) {
        stopping_ = true;
        stopClock_.start();
    }
    // 03 initializes rules before deciding whether Start returns true or false.
    if (reply.kind == ActionKind::Start || (reply.kind == ActionKind::UpdateRule && reply.accepted)) {
        reloadRules();
    } else if (reply.kind == ActionKind::UpdateRule || reply.kind == ActionKind::Recover) {
        if (reply.kind == ActionKind::UpdateRule) {
            submittedRule_.reset();
            ruleEdit_ = RuleEdit::Idle;
        }
        enqueue(QueryKind::Rules, {}, {}, true);
    }
    if (reply.kind == ActionKind::Acknowledge || reply.kind == ActionKind::UpdateRule) {
        alarmsDirty_ = true;
    }
    emit changed();
}

bool ConsoleBridge::reject(const QString &reason)
{
    if (!closing_) {
        message_ = reason;
        emit changed();
    }
    return false;
}

bool ConsoleBridge::send(Action action)
{
    if (!ready() || busy()) {
        return false;
    }
    if (action.kind == ActionKind::Stop) {
        if (!stopReady(health_)) {
            return reject("模拟器已停止或控制通道未就绪，无法请求停机");
        }
    } else if (health_.storage_degraded) {
        return reject("存储降级，拒绝新操作");
    }
    if (action.kind != ActionKind::Acknowledge) {
        action.batch = health_.active_batch_id;
    }
    busy_ = true;
    message_ = "正在处理请求";
    if (action.kind == ActionKind::Dispatch) {
        const auto key = makeInFlightKey(action.batch, action.command);
        if (inFlight_.contains(key)) {
            busy_ = false;
            return reject("同目标指令执行中，请等待设备状态更新后再试");
        }
        action.requestId = ++nextRequest_;
        InFlightGuard guard;
        guard.requestId = action.requestId;
        guard.submittedRevision = devices_.sampleRevision();
        CommandParams decoded;
        if (action.command.cmd_type == CommandType::SetSpeedMultiplier
            && decodeCommandParams(action.command.cmd_type, action.command.params, &decoded)) {
            if (const auto *speed = std::get_if<SetSpeedCommandParams>(&decoded)) {
                guard.expectedSpeed = speed->speed_multiplier_centi;
            }
        }
        inFlight_[key] = guard;
        ++inFlightRevision_;
        CommandDispatchRecord placeholder;
        placeholder.run_batch_id = action.batch;
        placeholder.request_id = action.requestId;
        placeholder.request = action.command;
        commands_.merge(placeholder);
    } else if (action.kind == ActionKind::Stop) {
        stoppingBatch_ = action.batch;
    } else if (action.kind == ActionKind::Start || action.kind == ActionKind::UpdateRule) {
        if (action.kind == ActionKind::UpdateRule) {
            submittedRule_ = action.rule;
        }
        ruleEdit_ = RuleEdit::Submitting;
        pending_.erase(QueryKind::Rules); // discard snapshots from before Start or the edit
    }
    worker_.submit(std::move(action));
    emit changed();
    return true;
}

bool ConsoleBridge::startSimulator()
{
    if (startup_.listenAttempted) {
        return reject("本次主控已请求监听，不能重复启动");
    }
    Action a;
    a.kind = ActionKind::Start;
    return send(a);
}

bool ConsoleBridge::recoverSimulator()
{
    if (!startup_.listenAttempted || !health_.can_recover_simulator) {
        return reject("请先建立监听并核实异常退出，再显式恢复");
    }
    Action a;
    a.kind = ActionKind::Recover;
    return send(a);
}

bool ConsoleBridge::stopSimulator()
{
    Action a;
    a.kind = ActionKind::Stop;
    return send(a);
}

bool ConsoleBridge::dispatch(CommandType type, unsigned device, CommandParams params)
{
    if (!health_.can_dispatch_command) {
        return reject("当前不允许遥控");
    }
    Action a;
    a.kind = ActionKind::Dispatch;
    try {
        a.command = makeCommand(type, device, params);
    } catch (const std::exception &e) {
        return reject(QString::fromUtf8(e.what()));
    }
    if (const auto *cancel = std::get_if<CancelJobCommandParams>(&params)) {
        a.jobId = cancel->job_id;
    }
    return send(std::move(a));
}

bool ConsoleBridge::injectFault(unsigned device, unsigned bit)
{
    return dispatch(CommandType::InjectFault, device, FaultCommandParams{FaultBit(bit)});
}

bool ConsoleBridge::clearFault(unsigned device, unsigned bit)
{
    return dispatch(CommandType::ClearFault, device, FaultCommandParams{FaultBit(bit)});
}

bool ConsoleBridge::insertJob(unsigned device, unsigned layers, unsigned seconds, unsigned mg)
{
    return dispatch(CommandType::InsertJob, device, InsertJobCommandParams{1, layers, seconds, mg});
}

bool ConsoleBridge::cancelJob(unsigned device, const QString &jobId)
{
    const auto job = parseStrictNonZeroU64(jobId);
    return job ? dispatch(CommandType::CancelJob, device, CancelJobCommandParams{*job})
               : reject("任务号无效");
}

bool ConsoleBridge::setSpeed(unsigned multiplier)
{
    return dispatch(CommandType::SetSpeedMultiplier, 0, SetSpeedCommandParams{multiplier});
}

bool ConsoleBridge::acknowledge(const QString &batchId, const QString &eventId)
{
    const auto batch = parseStrictBatchHex(batchId);
    const auto event = parseStrictNonZeroU64(eventId);
    if (!batch || !event) {
        return reject("告警批次或事件号无效");
    }
    Action a;
    a.kind = ActionKind::Acknowledge;
    a.batch = *batch;
    a.eventId = *event;
    return send(a);
}

bool ConsoleBridge::updateRule(const QString &ruleId, unsigned device, const QVariantMap &changes)
{
    if (ruleEditLocked()) {
        return reject(canRetryRulesReload() ? "规则回读失败，请重试回读" : "正在保存并回读规则，暂不能编辑");
    }
    const auto id = parseStrictNonZeroU64(ruleId);
    const auto *rule = id ? rules_.find(*id, device) : nullptr;
    if (!rule || changes.isEmpty()) {
        return reject("规则不存在或缺少修改值");
    }
    Action a;
    a.kind = ActionKind::UpdateRule;
    a.rule = *rule;
    a.rule.device_id = device;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        bool valid = false;
        const auto text = it.value().toString();
        if (it.key() == "threshold") {
            a.rule.threshold_value = text.toLongLong(&valid);
        } else if (it.key() == "rate") {
            a.rule.rate_threshold_per_s = text.toLongLong(&valid);
        } else if (it.key() == "durationMs") {
            a.rule.duration_ms = text.toUInt(&valid);
        } else if (it.key() == "suppressionMs") {
            a.rule.suppression_window_ms = text.toUInt(&valid);
        } else if (it.key() == "severity") {
            const auto severity = text.toUInt(&valid);
            valid = valid && severity <= unsigned(AlarmSeverity::Critical);
            a.rule.severity = AlarmSeverity(severity);
        }
        if (!valid) {
            return reject("规则参数无效 " + it.key());
        }
    }
    return send(a);
}

} // namespace fdm::client

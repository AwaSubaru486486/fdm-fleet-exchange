#include "service.h"

#include <algorithm>

namespace fdm::server {

using State = SimulatorProcessState;

Service::Service(IDataRepository &repository, Options options, Observers &slotsOwner)
    : observers(slotsOwner), repo_(repository), process_(std::move(options)), writer_(new QObject),
      listener_(new QTcpServer(this)), timer_(new QTimer(this)), historyTimer_(new QTimer(this))
{
    writer_->moveToThread(&writerThread_);
    connect(&writerThread_, &QThread::finished, writer_, &QObject::deleteLater);
    writerThread_.start();
    connect(listener_, &QTcpServer::newConnection, this, &Service::newPeer);
    connect(timer_, &QTimer::timeout, this, &Service::check);
    timer_->setTimerType(Qt::PreciseTimer);
    historyTimer_->setSingleShot(true);
    historyTimer_->setTimerType(Qt::PreciseTimer);
    connect(historyTimer_, &QTimer::timeout, this, [this] { flushHistory(false); });
    clock_.start();
}

Service::~Service()
{
    writerThread_.quit();
    writerThread_.wait();
}

static bool completed(const TelemetrySample &row)
{
    using Field = TelemetryFieldIndex;
    return row.field_states.get(Field::JobId) == FieldStatus::Valid
        && row.field_states.get(Field::Progress) == FieldStatus::Valid
        && row.field_states.get(Field::RemainingTime) == FieldStatus::Valid
        && row.job_id != 0 && row.progress_centi_pct == 10000 && row.remaining_time_s == 0;
}

static TaskTerminalRecord completion(const DeviceVisualState &state)
{
    const auto &row = state.sample;
    return {state.run_batch_id, row.device_id, row.job_id, row.sample_seq, 0,
            row.sample_real_utc_ms, TaskTerminalState::Completed};
}

void Service::restore()
{
    // The instance lock belongs to this service until its thread and writer
    // have drained. A rejected controller must never reuse an old snapshot.
    if (!process_.options().valid) {
        degraded("启动参数无效，无法恢复");
        return;
    }
    if (!process_.acquire()) {
        degraded("同实例主控已运行，请关闭旧窗口或重开");
        return;
    }
    // observeHealth delivers this snapshot synchronously before start().
    health.simulator_state = process_.poll();
    HistoryQueryFilter filter;
    filter.only_pending_commands = true;
    std::vector<AlarmRule> rules;
    std::vector<AlarmRecord> events;
    std::vector<CommandDispatchRecord> pending, all;
    std::vector<TaskTerminalRecord> tasks;
    std::vector<DeviceVisualState> history;
    try {
        rules = repo_.rules();
        events = repo_.alarms({});
        pending = repo_.commands(filter);
        all = repo_.commands({});
        tasks = repo_.tasks({});
        history = repo_.history({});
    } catch (...) {
        degraded("恢复读取失败，仅提供只读遥测展示");
        return;
    }

    // Publish only after all reads succeeded. No partial high-water mark can
    // enable an allocation, a batch transition or a write to the repository.
    // Reject legacy or ambiguous overrides before an anchor or terminal
    // repair can write anything back to the existing database.
    if (auto error = alarms_.loadRules(rules); !error.empty()) {
        degraded(std::move(error));
        return;
    }
    alarms_.restore(events);
    restoreCommands(pending, all);
    for (const auto &task : tasks) {
        auto &high = numbers_[task.run_batch_id];
        high.job = std::max(high.job, task.job_id);
        high.command = std::max(high.command, task.cmd_id);
        if (task.state == TaskTerminalState::Completed || task.state == TaskTerminalState::Canceled) {
            recordedTasks_.emplace(task.run_batch_id, task.device_id, task.job_id);
        }
    }
    std::map<TaskKey, TaskTerminalRecord> missing;
    for (const auto &row : history) {
        auto &high = numbers_[row.run_batch_id];
        high.job = std::max(high.job, row.sample.job_id);
        if (row.source == SampleSource::Live) {
            auto &seq = high.lastLive[row.sample.device_id];
            seq = std::max(seq, row.sample.sample_seq);
        }
        const TaskKey key {row.run_batch_id, row.sample.device_id, row.sample.job_id};
        if (completed(row.sample) && !recordedTasks_.contains(key)) {
            missing.try_emplace(key, completion(row));
        }
    }
    restored_ = true;
    // Enqueue anchor updates before any pre-HELLO acknowledgement can enter
    // the FIFO. A later batch selection cannot write an old unacknowledged copy.
    saveAlarms();
    for (const auto &[key, task] : missing) {
        terminal(task);
    }
}

void Service::initializeRules()
{
    if (!restored_) {
        return;
    }
    rulesReady_ = false;
    const auto expected = initialRules(config_);
    std::vector<AlarmRule> missing;
    if (auto error = alarms_.planRules(expected, missing); !error.empty()) {
        degraded(std::move(error));
        return;
    }
    if (!missing.empty()) {
        // Only at startup, before accepting any sockets. Serialize with the
        // restoration writes and verify the complete set, including overrides.
        bool committed = false;
        std::vector<AlarmRule> saved;
        QMetaObject::invokeMethod(writer_, [&] {
            try {
                for (const auto &rule : missing) {
                    if (repo_.saveRule(rule).status != ArchiveStatus::Committed) {
                        return;
                    }
                }
                saved = repo_.rules();
                committed = true;
            } catch (...) {
                committed = false;
            }
        }, Qt::BlockingQueuedConnection);
        if (!committed) {
            degraded("初始规则补齐失败，规则未就绪");
            return;
        }
        if (auto error = alarms_.loadRules(saved, expected); !error.empty()) {
            degraded(std::move(error));
            return;
        }
    }
    rulesReady_ = true;
}

void Service::changeHealth(std::string detail)
{
    const State process = process_.poll(stop_.draining);
    health.ctrl_handshake_ready = sessions_.connected(ChannelRole::Ctrl);
    health.data_handshake_ready = sessions_.connected(ChannelRole::Data);
    health.simulator_state = process;
    if (process == State::RunningVerified && health.active_batch_id != BatchId{}
        && !health.ctrl_handshake_ready && !health.data_handshake_ready) {
        health.simulator_state = State::LinkLostUnverified;
    }
    health.can_recover_simulator = process == State::CrashedExited && !closing_ && !stop_.active();
    health.can_dispatch_command = restored_ && rulesReady_ && health.ctrl_handshake_ready
        && !health.storage_degraded && !stop_.active() && !closing_
        && process == State::RunningVerified;
    if (health.storage_degraded) {
        if (!detail.empty()) {
            detail += "。";
        }
        detail += storageError_ + "存储降级，暂停新遥控";
    }
    health.status_summary = std::move(detail);
    observers.health.post(this, health);
}

void Service::degraded(std::string reason)
{
    if (!reason.empty()) {
        storageError_ = std::move(reason) + "。";
    }
    if (!health.storage_degraded) {
        health.storage_degraded = true;
        changeHealth();
    }
}

bool Service::start(FleetInitConfig config)
{
    if (!process_.ownsInstance()) {
        return false;
    }
    const Options &options = process_.options();
    if (!options.valid || !validateFleetInitConfig(config).ok
        || config.listen_host != kDefaultListenHost || closing_) {
        changeHealth("启动参数或设备配置无效");
        return false;
    }
    // A committed edit is not visible to rule planning until its receipt
    // runs on this thread. Leave the listener and configuration untouched.
    if (!ruleUpdates_.empty()) {
        changeHealth("存在未完成的规则更新，请稍后再启动");
        return false;
    }
    if (listener_->isListening()) {
        if (stop_.active() || process_.poll() != State::Stopped || ctrl_ || data_) {
            changeHealth("已有实例或进程身份待核实");
            return false;
        }
        listener_->close();
    }
    if (options.port) {
        config.listen_port = options.port;
    }
    if (!listener_->listen(QHostAddress::LocalHost, config.listen_port)) {
        changeHealth("回环端口监听失败，端口可能已被占用");
        return false;
    }
    if (!writeConfig(options, config)) {
        listener_->close();
        changeHealth("无法写入并回读运行配置");
        return false;
    }
    config_ = std::move(config);
    initializeRules();
    health.speed_multiplier_centi = config_.default_speed_multiplier_centi;
    stop_ = {};
    timer_->start(1000);
    const State state = process_.poll();
    if (state != State::Stopped) {
        changeHealth("已监听，等待实例续接或核实退出");
        return state == State::RunningVerified || process_.pendingStartClaim();
    }
    const bool launched = process_.start(listener_->serverPort(), false);
    changeHealth(launched ? "已启动，等待握手" : "模拟器启动失败");
    return launched;
}

bool Service::recover()
{
    if (!health.can_recover_simulator || process_.poll() != State::CrashedExited
        || !listener_->isListening() || closing_) {
        return false;
    }
    stop_ = {};
    const bool started = process_.start(listener_->serverPort(), true);
    changeHealth(started ? "已重新启动，等待新批次" : "恢复失败");
    return started;
}

void Service::stop()
{
    if (stop_.waiting() && clock_.elapsed() >= stop_.deadline) {
        cancelStop();
    }
    const ShutdownNoticePayload notice {ShutdownReason::Normal, utcNow()};
    if (!stop_.active() && health.simulator_state != State::Stopped
        && sendCtrl({MsgType::ShutdownNotice, notice})) {
        stop_ = {ctrl_->batch, ctrl_->generation, clock_.elapsed() + 5000, false};
        changeHealth("等待模拟器正常停机确认");
    }
}

void Service::cancelStop()
{
    stop_ = {};
    changeHealth("停机未确认，控制通道就绪后可显式重试");
    if (closing_) {
        finishShutdown();
    }
}

void Service::drainStop()
{
    if (!stop_.draining || data_) {
        return;
    }
    flushHistory(true);
    if (outstanding_) {
        return;
    }
    const auto state = process_.poll();
    if (state == State::Stopped || state == State::CrashedExited) {
        stop_ = {};
        if (state == State::Stopped) {
            timer_->stop();
            changeHealth("模拟器已退出，尾部数据归档队列已排空");
        } else {
            changeHealth("已核实模拟器异常退出，尾部数据归档队列已排空");
        }
    } else if (state == State::LinkLostUnverified) {
        stop_ = {};
        changeHealth("无法核实模拟器退出状态，禁止自动恢复");
    } else if (!closing_ || clock_.elapsed() < stop_.deadline) {
        return;
    }
    if (closing_) {
        finishShutdown();
    }
}

void Service::shutdown()
{
    closing_ = true;
    observers.clear();
    listener_->close();
    if (stop_.active()) {
        // Keep reading the existing sockets even if close() was called
        // before the CTRL acknowledgement. Never extend either deadline.
        timer_->start(100);
        drainStop();
        return;
    }
    finishShutdown();
}

void Service::finishShutdown()
{
    timer_->stop();
    flushHistory(true);
    for (auto &[socket, peer] : peers_) {
        socket->disconnect(this);
        socket->abort();
    }
    ctrl_ = data_ = nullptr;
    if (!outstanding_) {
        thread()->quit();
    }
}

void Service::save(std::function<PersistReceipt(IDataRepository &)> operation, ReceiptCallback done)
{
    ++outstanding_;
    QMetaObject::invokeMethod(writer_, [this, operation, done] {
        PersistReceipt receipt;
        try {
            receipt = operation(repo_);
        } catch (...) {
            receipt = {ArchiveStatus::Failed, 0, "仓库写入异常"};
        }
        QMetaObject::invokeMethod(this, [this, done, receipt] {
            if (receipt.status != ArchiveStatus::Committed) {
                degraded();
            }
            if (done) {
                done(receipt);
            }
            --outstanding_;
            if (stop_.active()) {
                drainStop();
            } else if (closing_ && !outstanding_) {
                thread()->quit();
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Service::archive(const DeviceVisualState &state)
{
    if (!restored_) {
        return;
    }
    save([this, state](IDataRepository &repo) {
        const auto receipt = repo.commit(state);
        // Only a clean receipt proves the sample was accepted as canonical.
        // Nonempty detail includes conflicts, regardless of diagnostic wording.
        if (receipt.status == ArchiveStatus::Committed && receipt.detail.empty()
            && completed(state.sample)) {
            return commitTerminal(repo, completion(state));
        }
        return receipt;
    });
}

PersistReceipt Service::commitTerminal(IDataRepository &repo, const TaskTerminalRecord &task)
{
    const TaskKey key {task.run_batch_id, task.device_id, task.job_id};
    if (task.state == TaskTerminalState::Completed && recordedTasks_.contains(key)) {
        return {ArchiveStatus::Committed, 0, {}};
    }
    const auto receipt = repo.commit(task);
    if (receipt.status == ArchiveStatus::Committed) {
        recordedTasks_.insert(key);
    }
    return receipt;
}

void Service::terminal(const TaskTerminalRecord &task)
{
    save([this, task](IDataRepository &repo) { return commitTerminal(repo, task); });
}

void Service::saveAlarms()
{
    if (alarms_.exhausted()) {
        degraded();
    }
    for (const auto &record : alarms_.takeChanges()) {
        save([record](IDataRepository &repo) { return repo.commit(record); });
    }
}

void Service::updateRule(AlarmRule rule, ReceiptCallback done)
{
    if (!rulesReady_) {
        done({ArchiveStatus::Failed, 0, "规则未就绪"});
        return;
    }
    ruleUpdates_.push_back({rule, std::move(done)});
    if (ruleUpdates_.size() == 1) {
        saveNextRule();
    }
}

void Service::saveNextRule()
{
    // Different rule IDs can collide on one device and measurement. Prepare
    // each edit only after the preceding receipt and successful installation.
    while (!ruleUpdates_.empty()) {
        auto rule = ruleUpdates_.front().rule;
        if (!alarms_.prepare(rule)) {
            ruleUpdates_.front().done({ArchiveStatus::Failed, 0, "规则无效、冲突或版本已耗尽"});
            ruleUpdates_.pop_front();
            continue;
        }
        save([rule](IDataRepository &repo) { return repo.saveRule(rule); },
             [this, rule](PersistReceipt result) {
            if (result.status == ArchiveStatus::Committed) {
                alarms_.install(rule);
            }
            ruleUpdates_.front().done(result);
            ruleUpdates_.pop_front();
            saveNextRule();
        });
        return;
    }
}

void Service::acknowledge(const BatchId &batch, std::uint64_t event, ReceiptCallback done)
{
    AlarmRecord record;
    if (!restored_ || !alarms_.beginAck(batch, event, record)) {
        done({ArchiveStatus::Failed, 0, "未找到待确认告警"});
        return;
    }
    save([record](IDataRepository &repo) { return repo.commit(record); },
         [this, record, done](PersistReceipt result) {
        alarms_.finishAck(record, result.status == ArchiveStatus::Committed);
        saveAlarms();
        const auto device = devices_.find(record.device_id);
        if (health.active_batch_id == record.run_batch_id && device != devices_.end()) {
            auto &state = device->second.state;
            alarms_.summarize(state);
            publishVisual(device->second);
        }
        done(result);
    });
}

void Service::publishVisual(const Device &device)
{
    if (device.awaitingFirstBeat()) {
        // A complete DATA snapshot already enables sampling internally.
        // Only the observer sees the provisional communication state.
        auto copy = device.state;
        copy.offline = false;
        copy.data_stale = true;
        observers.visuals.post(this, copy);
        return;
    }
    observers.visuals.post(this, device.state);
}

void Service::checkHeartbeat(Device &device, std::uint64_t now)
{
    if (device.timeoutReported || now - device.lastBeat < config_.offline_timeout_ms) {
        return;
    }
    device.timeoutReported = true;
    device.state.offline = true;
    device.coverage.timeout(config_.offline_timeout_ms);
    flushHistory(device, true);
    if (rulesReady_) {
        alarms_.communication(device.state, now, utcNow());
        saveAlarms();
    }
    publishVisual(device);
}

void Service::check()
{
    if (stop_.waiting() && clock_.elapsed() >= stop_.deadline) {
        cancelStop();
        if (closing_) {
            return;
        }
    }
    if (closing_ && stop_.waiting()) {
        return;
    }
    if (stop_.draining) {
        if (data_ && clock_.elapsed() >= stop_.deadline) {
            // Consume buffered frames before closing a peer that did not
            // finish its DATA stream within the bounded drain interval.
            receive(*data_);
            data_->socket->abort();
        }
        drainStop();
        return;
    }
    const auto state = process_.poll();
    if (state == State::Stopped && health.simulator_state != State::Stopped) {
        // Reopened while a previously confirmed process was still exiting.
        timer_->stop();
        changeHealth("已核实模拟器正常退出");
        return;
    }
    if (state == State::CrashedExited && !health.can_recover_simulator) {
        changeHealth("已核实模拟器异常退出");
    } else if (state == State::LinkLostUnverified && health.simulator_state != state) {
        changeHealth("无法核实模拟器进程状态，禁止自动恢复");
    }
    const std::uint64_t now = clock_.elapsed();
    for (auto &[id, device] : devices_) {
        checkHeartbeat(device, now);
    }
}

} // namespace fdm::server

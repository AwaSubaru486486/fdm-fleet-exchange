#include "control.h"

#include <atomic>

namespace wave {

void reconcile()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto filter = s.filter();
    // v1 起步，四次成对注入/解除，令真实设备进入无故障的 v9。
    const FaultCommandParams fault {FaultBit::MotorStall};
    for (unsigned i = 0; i < 4; ++i) {
        s.execute(intent(CommandType::InjectFault, fault));
        const auto clear = s.execute(intent(CommandType::ClearFault, fault));
        CHECK(clear.evidence.applied_device_version == 3 + 2 * i);
    }
    CHECK(c.wire.count(fromSim, MsgType::CmdAck) == 8);
    c.command("DROP_ACK 9");
    const auto pending = s.send(insertJob());
    CHECK(pending.request.cmd_id == 9);
    const auto job = jobId(pending);
    const auto printing = s.live([&](const TelemetrySample &a) { return a.job_id == job; });
    CHECK(printing.sample.device_version == 10 && printing.sample.device_state == DeviceState::Printing);
    CHECK(c.wire.count(fromSim, MsgType::CmdAck) == 8 && s.receipts.size() == 8);
    const auto cancel = s.execute(intent(CommandType::CancelJob, CancelJobCommandParams{job}));
    CHECK(cancel.request.cmd_id == 10 && cancel.evidence.applied_device_version == 11);
    const auto now = s.live([](const TelemetrySample &a) { return a.device_version == 11; });
    CHECK(!now.sample.job_id && now.sample.device_state == DeviceState::Idle);
    auto unconfirmed = filter;
    unconfirmed.only_pending_commands = true;
    const auto waiting = s.repo->commands(unconfirmed);
    CHECK(waiting.size() == 1 && waiting[0].request.cmd_id == 9);
    CHECK(waiting[0].lifecycle == CommandLifecycle::SentPending && !waiting[0].has_evidence);
    CHECK(waiting[0].archive_status == ArchiveStatus::Committed);
    CHECK(c.wire.count(fromServer, MsgType::CmdQueryReq) == 0);
    log("DROP_ACK cmd=9 job=%1 SentPending n_v10=%2 cancel_cmd=10 n_v11=%3", job,
        printing.sample.sample_seq, now.sample.sample_seq);

    c.command("BREAK_CHANNEL ctrl 700");
    CHECK(QTest::qWaitFor([&] { return !s.health.ctrl_handshake_ready; }));
    const auto result = s.result(pending);
    CHECK(c.wire.count(fromServer, MsgType::CmdQueryReq) == 1);
    CHECK(c.wire.count(fromSim, MsgType::CmdQueryResp) == 1);
    CHECK(c.wire.count(fromSim, MsgType::CmdAck) == 9);
    CHECK(c.wire.count(fromServer, MsgType::CmdRequest) == 10);
    const auto request = c.wire.last(fromServer, MsgType::CmdQueryReq);
    const auto reply = c.wire.last(fromSim, MsgType::CmdQueryResp);
    CHECK(request.frame.header.channel_gen > pending.issued_ctrl_gen);
    CHECK(reply.frame.header.channel_gen == request.frame.header.channel_gen);
    TypedMessage decoded;
    CHECK(decodeTypedMessage(MsgType::CmdQueryReq, request.frame.payload, &decoded));
    const auto query = std::get<CmdQueryReqPayload>(decoded.body);
    CHECK(query.cmd_id == 9 && query.run_batch_id == filter.run_batch_id);
    CHECK(decodeTypedMessage(MsgType::CmdQueryResp, reply.frame.payload, &decoded));
    const auto found = std::get<CmdQueryRespPayload>(decoded.body);
    CHECK(found.query_status == CmdQueryStatus::Found && found.cmd_id == 9);
    CHECK(found.evidence == result.evidence && result.evidence.applied_device_version == 10);
    CHECK(result.evidence.device_state == DeviceState::Printing);
    CHECK(result.evidence.evidence_time_utc_ms <= cancel.evidence.evidence_time_utc_ms);
    const auto after = s.live([&](const TelemetrySample &a) { return a.sample_seq > now.sample.sample_seq; });
    CHECK(after.sample.device_version == 11 && after.sample.device_state == DeviceState::Idle);
    CHECK(after.sample.job_id == 0 && s.repo->commands(unconfirmed).empty());
    const auto rows = s.repo->commands(filter);
    CHECK(rows.size() == 10 && rows[8].has_evidence && rows[8].evidence == result.evidence);
    CHECK(rows[8].exec_status == CommandExecStatus::Executed && rows[9].evidence == cancel.evidence);
    const auto tasks = s.repo->tasks(filter);
    CHECK(tasks.size() == 1 && tasks[0].job_id == job && tasks[0].state == TaskTerminalState::Canceled);
    log("CmdQueryReq gen=%1 cmd=9 Found Executed has_evidence=1 v10=Printing v11=Idle "
        "task=Canceled n=%2 resends=0", request.frame.header.channel_gen, after.sample.sample_seq);
    c.stop();
    s.close();
    auto reopened = createDataRepository(s.database.toStdString());
    const auto saved = reopened->commands(filter);
    CHECK(saved.size() == 10 && reopened->commands(unconfirmed).empty());
    CHECK(saved[8].request.cmd_id == 9 && saved[8].lifecycle == CommandLifecycle::Concluded);
    CHECK(saved[8].archive_status == ArchiveStatus::Committed && saved[8].has_evidence);
    CHECK(saved[8].evidence == found.evidence && saved[8].evidence.applied_device_version == 10);
    CHECK(saved[9].archive_status == ArchiveStatus::Committed && saved[9].evidence == cancel.evidence);
    reopened->close();
    log("B05 reopen reconciled cmd=9 v10 Concluded archive=Committed pending=0");
}

// 唯一的写失败注入点。规则、遥测、告警和所有查询均使用原始 SQLite 仓库。
class FailFirstIntent final : public IDataRepository {
public:
    explicit FailFirstIntent(const QString &path) : real_(createDataRepository(path.toStdString())) {}

    PersistReceipt commit(const CommandDispatchRecord &r) override
    {
        if (r.lifecycle == CommandLifecycle::SentPending && ++attempts == 1) {
            return {ArchiveStatus::Failed, r.request_id, "test intent write failure"};
        }
        return real_->commit(r);
    }

    PersistReceipt commit(const DeviceVisualState &v) override { return real_->commit(v); }
    PersistReceipt commit(const AlarmRecord &v) override { return real_->commit(v); }
    PersistReceipt commit(const TaskTerminalRecord &v) override { return real_->commit(v); }
    PersistReceipt saveRule(const AlarmRule &r) override { return real_->saveRule(r); }
    void close() override { real_->close(); }
    std::vector<AlarmRule> rules() const override { return real_->rules(); }
    std::vector<DeviceVisualState> history(const HistoryQueryFilter &f) const override
    {
        return real_->history(f);
    }
    std::vector<AlarmRecord> alarms(const HistoryQueryFilter &f) const override
    {
        return real_->alarms(f);
    }
    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter &f) const override
    {
        return real_->tasks(f);
    }
    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter &f) const override
    {
        return real_->commands(f);
    }
    StatsSummary statistics(const HistoryQueryFilter &f) const override { return real_->statistics(f); }
    bool exportHistory(const HistoryQueryFilter &f, const std::string &path) const override
    {
        return real_->exportHistory(f, path);
    }
    std::atomic<int> attempts = 0;

private:
    std::unique_ptr<IDataRepository> real_;
};

void failedIntent()
{
    Controlled c;
    auto &s = c.s;
    auto store = std::make_unique<FailFirstIntent>(s.database);
    const auto *probe = store.get();
    s.repo = std::move(store);
    c.start();
    const auto before = s.live([](const TelemetrySample &a) { return a.device_state == DeviceState::Idle; });
    const auto failed = s.controller->dispatch(3001, insertJob());
    CHECK(failed.archive_status == ArchiveStatus::Failed && failed.lifecycle == CommandLifecycle::NotSent);
    CHECK(failed.request.cmd_id == 1 && failed.request_id == 3001 && !failed.has_evidence);
    CHECK(QTest::qWaitFor([&] { return s.health.storage_degraded && !s.health.can_dispatch_command; }));
    CHECK(s.health.ctrl_handshake_ready && s.health.data_handshake_ready);
    const auto retry = s.controller->dispatch(3002, insertJob());
    CHECK(retry.lifecycle == CommandLifecycle::NotSent && retry.request.cmd_id == 0);
    const auto next = s.live([&](const TelemetrySample &a) {
        return a.sample_seq >= before.sample.sample_seq + 4;
    });
    CHECK(!next.sample.job_id && next.sample.device_state == DeviceState::Idle);
    CHECK(next.sample.device_version == before.sample.device_version && probe->attempts == 1);
    CHECK(QTest::qWaitFor([&] {
        const auto rows = s.repo->history(s.filter());
        return !rows.empty() && rows.back().sample.sample_seq >= next.sample.sample_seq;
    }));
    c.stop(true);
    CHECK(c.wire.count(fromServer, MsgType::CmdRequest) == 0 && c.wire.count(fromSim, MsgType::CmdAck) == 0);
    CHECK(s.repo->commands({}).empty() && s.receipts.empty());
    log("intent cmd=1 archive=Failed NotSent degraded=1 dispatch=0 tcp_commands=0 ack=0 "
        "history_n=%1..%2", before.sample.sample_seq, next.sample.sample_seq);
}

} // namespace wave

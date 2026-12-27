#include "rules.h"

#include <atomic>

namespace wave {

namespace {

// 只计 B 经公共接口发起的访问，继续交给同一数据库的独立 04 连接执行。
// 这样连“读出旧状态但暂时没写”和“把原值写回”也能检出。
struct Access {
    std::atomic_uint reads = 0;
    std::atomic_uint writes = 0;
};

class CountedRepository final : public IDataRepository {
public:
    CountedRepository(const QString &path, Access &access)
        : db(createDataRepository(path.toStdString())), calls(access) {}

    std::vector<DeviceVisualState> history(const HistoryQueryFilter &f) const override
    { ++calls.reads; return db->history(f); }
    std::vector<AlarmRecord> alarms(const HistoryQueryFilter &f) const override
    { ++calls.reads; return db->alarms(f); }
    std::vector<AlarmRule> rules() const override
    { ++calls.reads; return db->rules(); }
    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter &f) const override
    { ++calls.reads; return db->commands(f); }
    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter &f) const override
    { ++calls.reads; return db->tasks(f); }
    StatsSummary statistics(const HistoryQueryFilter &f) const override
    { ++calls.reads; return db->statistics(f); }
    bool exportHistory(const HistoryQueryFilter &f, const std::string &path) const override
    { ++calls.reads; return db->exportHistory(f, path); }
    PersistReceipt commit(const DeviceVisualState &v) override
    { ++calls.writes; return db->commit(v); }
    PersistReceipt commit(const AlarmRecord &v) override
    { ++calls.writes; return db->commit(v); }
    PersistReceipt commit(const TaskTerminalRecord &v) override
    { ++calls.writes; return db->commit(v); }
    PersistReceipt commit(const CommandDispatchRecord &v) override
    { ++calls.writes; return db->commit(v); }
    PersistReceipt saveRule(const AlarmRule &v) override
    { ++calls.writes; return db->saveRule(v); }
    void close() override { db->close(); }

private:
    std::unique_ptr<IDataRepository> db;
    Access &calls;
};

} // namespace

void exclusiveRestore()
{
    Session a;
    a.config.initial_rules = {30000, 100000, 12000};
    a.start();
    const auto f = a.filter();
    auto rule = ruleFor(a.repo->rules(), 1);
    rule.threshold_value = 27000;
    CHECK(a.controller->updateRule(rule).status == ArchiveStatus::Committed);
    const auto job = jobId(a.execute(insertJob()));
    const auto hot = FaultCommandParams{FaultBit::HotendOverTemperature};
    const auto raise = a.execute(intent(CommandType::InjectFault, hot));
    CHECK(QTest::qWaitFor([&] { return a.repo->alarms(f).size() == 1; }));
    const auto active = a.repo->alarms(f).front();
    CHECK(active.phase == AlarmPhase::Active && active.effective_threshold == 27000);
    CHECK(a.repo->commands(f).size() == 2);
    const auto launched = launchedProcesses();

    Access calls;
    Session b;
    CHECK(b.database == a.database && b.instance == a.instance);
    b.repo = std::make_unique<CountedRepository>(b.database, calls);
    b.open();
    CHECK(b.health.storage_degraded && !b.health.can_dispatch_command && b.visuals.empty());
    CHECK(b.health.status_summary.find("同实例主控已运行") != std::string::npos);
    rule.threshold_value = 30000;
    const auto denied = [&](int request) {
        CHECK(!b.controller->startSimulator(a.config) && !b.controller->recoverSimulator());
        CHECK(b.controller->updateRule(rule).status == ArchiveStatus::Failed);
        CHECK(b.controller->acknowledge(f.run_batch_id, active.event_id).status == ArchiveStatus::Failed);
        const auto cmd = b.controller->dispatch(request, insertJob());
        CHECK(cmd.lifecycle == CommandLifecycle::NotSent && cmd.request.cmd_id == 0);
        CHECK(!calls.reads && !calls.writes && launchedProcesses() == launched);
    };
    denied(7001);
    const auto clear = a.execute(intent(CommandType::ClearFault, hot));
    CHECK(clear.request.cmd_id > raise.request.cmd_id);
    const auto cold = a.live([&](const auto &sample) {
        return sample.job_id == job && sample.device_version == clear.evidence.applied_device_version;
    });
    CHECK(!cold.active_fault_mask && cold.unacknowledged_count == 1);
    CHECK(QTest::qWaitFor([&] {
        return a.repo->alarms(f).at(0).phase == AlarmPhase::RecoveredPhysical;
    }));
    const auto recovered = a.repo->alarms(f).at(0);
    const auto prior = a.repo->commands(f);
    CHECK(prior.size() == 3 && recovered.ended_utc_ms && !recovered.acknowledged);
    a.close();
    denied(7002);
    b.close();
    CHECK(!calls.reads && !calls.writes);
    log("R2-01 B locked=1 stale_denied=1 restore_reads=%1 writes=%2 NotSent=2 extra_launches=0",
        calls.reads.load(), calls.writes.load());

    Session c;
    c.config = a.config;
    c.start();
    CHECK(c.process.pid == a.process.pid && c.process.creation == a.process.creation);
    CHECK(c.health.active_batch_id == f.run_batch_id && launchedProcesses() == launched);
    CHECK(c.visuals.back().unacknowledged_count == 1 && c.visuals.back().sample.job_id == job);
    CHECK(findSample(c.repo->history(f), cold.sample.sample_seq).sample == cold.sample);
    const auto saved = ruleFor(c.repo->rules(), 1);
    CHECK(saved.threshold_value == 27000 && saved.rule_version == active.rule_version);
    const auto orders = c.repo->commands(f);
    CHECK(orders.size() == prior.size());
    for (size_t i = 0; i < prior.size(); ++i) {
        CHECK(orders[i].request.cmd_id == prior[i].request.cmd_id && orders[i].evidence == prior[i].evidence);
    }
    const auto verifyRecovered = [&] {
        const auto old = c.repo->alarms(f).at(0);
        CHECK(old.event_id == active.event_id && old.phase == AlarmPhase::RecoveredPhysical);
        CHECK(old.ended_utc_ms == recovered.ended_utc_ms && !old.acknowledged);
    };
    verifyRecovered();
    const auto next = c.execute(intent(CommandType::InjectFault, hot));
    CHECK(next.request.cmd_id > clear.request.cmd_id && c.repo->commands(f).size() == 4);
    CHECK(QTest::qWaitFor([&] { return c.repo->alarms(f).size() == 2; }));
    const auto fresh = c.repo->alarms(f).back();
    CHECK(fresh.event_id > active.event_id && fresh.phase == AlarmPhase::Active);
    verifyRecovered();
    log("R2-01 C pid=%1 job=%2 rules_restored=1 RecoveredPhysical=1 ack=0 cmd=%3..%4 event=%5..%6",
        c.process.pid, job, clear.request.cmd_id, next.request.cmd_id, active.event_id, fresh.event_id);
    c.stop();
}

} // namespace wave

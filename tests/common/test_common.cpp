#include <QtTest>

#include "codec.h"
#include "command_digest.h"
#include "console_contracts.h"
#include "config_loader.h"
#include "contract_state.h"
#include "crc32.h"
#include "filament.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>
#include <limits>
#include <type_traits>
#include <utility>

using namespace fdm::common;

namespace {

std::vector<std::uint8_t> spanBytes(const QByteArray &bytes)
{
    std::vector<std::uint8_t> result;
    result.reserve(bytes.size());
    for (const char byte : bytes) {
        result.push_back(static_cast<std::uint8_t>(
            static_cast<unsigned char>(byte)));
    }
    return result;
}

std::vector<std::uint8_t> readHexFixture()
{
    QFile file(QStringLiteral(FDM_TEST_SOURCE_DIR "/../fixtures/raw/golden_frame.hex"));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    std::vector<std::uint8_t> result;
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        const int comment = line.indexOf('#');
        if (comment >= 0) {
            line = line.left(comment).trimmed();
        }
        for (const QByteArray &part : line.simplified().split(' ')) {
            bool ok = false;
            const int value = part.toInt(&ok, 16);
            if (!ok || value < 0 || value > 0xff) {
                return {};
            }
            result.push_back(static_cast<std::uint8_t>(value));
        }
    }
    return result;
}

Frame makeFrame(ChannelRole role, MsgType type, std::uint64_t sequence,
                std::vector<std::uint8_t> payload = {})
{
    Frame frame;
    frame.header.channel_role = role;
    frame.header.msg_type = type;
    frame.header.channel_gen = 1;
    frame.header.channel_seq = sequence;
    frame.header.run_batch_id[0] = 9;
    frame.payload = std::move(payload);
    return frame;
}

std::vector<std::uint8_t> makeInvalidLengthCandidate()
{
    FrameHeader header;
    header.channel_role = ChannelRole::Data;
    header.msg_type = MsgType::TelemetryBatch;
    header.payload_len = kMaxDataFrameBytes;
    std::vector<std::uint8_t> bytes;
    bytes.insert(bytes.end(), kFrameMagic.begin(), kFrameMagic.end());
    bytes.push_back(header.proto_major);
    bytes.push_back(header.proto_minor);
    bytes.push_back(static_cast<std::uint8_t>(header.channel_role));
    bytes.push_back(static_cast<std::uint8_t>(header.msg_type));
    appendLe16(&bytes, 0);
    appendLe16(&bytes, 0);
    bytes.insert(bytes.end(), header.run_batch_id.begin(), header.run_batch_id.end());
    appendLe32(&bytes, 1);
    appendLe32(&bytes, header.payload_len);
    appendLe64(&bytes, 1);
    return bytes;
}

} // namespace

class CommonContractTests final : public QObject {
    Q_OBJECT

private slots:
    void consoleContracts();
    void consoleCommandRecovery();
    void consoleAlarmRecords();
    void consoleHealthCallbacks();
    void commandParameters();
    void commandDigestAndTargets();
    void frameAndBody();
    void onlineStop();
    void inputBoundaries();
    void exactQueueGaps();
    void crcAndGoldenFrame();
    void messageRoundTrips();
    void typedPayloadRoundTrips();
    void evidenceWireRules();
    void queryResponseEvidenceIds();
    void payloadBudgets();
    void frameRulesAndLimits();
    void streamRecovery();
    void fieldRangesAndFilament();
    void filamentCheckedSteps();
    void reassemblyGenerations();
    void snapshotCutover();
    void reassemblyLimits();
    void commandEvidenceHistory();
    void contractStateMachines();
    void configValidation();
};

// Test-only factories. Production definitions belong to 04, 03, 06.
namespace fdm::common {
namespace {
bool matchesHistory(const HistoryQueryFilter &filter, const BatchId &batch,
                    std::uint32_t device, std::uint64_t time)
{
    return (!filter.filter_batch || filter.run_batch_id == BatchId{} || filter.run_batch_id == batch)
        && (filter.device_id == 0 || filter.device_id == device)
        && time >= filter.from_utc_ms && time <= filter.to_utc_ms;
}

struct MockRepository final : IDataRepository {
    std::vector<DeviceVisualState> states;
    std::vector<AlarmRecord> events;
    std::vector<AlarmRule> savedRules;
    std::vector<TaskTerminalRecord> terminals;
    std::vector<CommandDispatchRecord> records;
    bool failCommandWrite = false;

    std::vector<DeviceVisualState> history(const HistoryQueryFilter &filter) const override
    {
        std::vector<DeviceVisualState> result;
        for (const auto &state : states) {
            if (matchesHistory(filter, state.run_batch_id, state.sample.device_id,
                               state.sample.sample_real_utc_ms)) {
                result.push_back(state);
            }
        }
        return result;
    }
    std::vector<AlarmRecord> alarms(const HistoryQueryFilter &filter) const override
    {
        std::vector<AlarmRecord> result;
        for (const auto &event : events) {
            if (matchesHistory(filter, event.run_batch_id, event.device_id, event.raised_utc_ms)
                && (!filter.filter_severity || filter.severity == event.severity)) {
                result.push_back(event);
            }
        }
        return result;
    }
    std::vector<AlarmRule> rules() const override { return savedRules; }
    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter &filter) const override
    {
        std::vector<CommandDispatchRecord> result;
        for (const auto &row : records) {
            if (matchesHistory(filter, row.run_batch_id, row.request.device_id, row.issued_utc_ms)
                && (!filter.only_pending_commands || row.lifecycle == CommandLifecycle::SentPending)) {
                result.push_back(row);
            }
        }
        return result;
    }
    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter &filter) const override
    {
        std::vector<TaskTerminalRecord> result;
        for (const auto &task : terminals) {
            if (matchesHistory(filter, task.run_batch_id, task.device_id, task.ended_utc_ms)) {
                result.push_back(task);
            }
        }
        return result;
    }
    StatsSummary statistics(const HistoryQueryFilter &filter) const override
    {
        StatsSummary result;
        for (const auto &task : tasks(filter)) {
            if (task.state == TaskTerminalState::Completed) ++result.completed_jobs;
            if (task.state == TaskTerminalState::Canceled) ++result.canceled_jobs;
        }
        return result;
    }
    bool exportHistory(const HistoryQueryFilter &, const std::string &) const override { return true; }
    PersistReceipt commit(const DeviceVisualState &state) override
    {
        states.push_back(state);
        return {ArchiveStatus::Committed};
    }
    PersistReceipt commit(const AlarmRecord &event) override
    {
        for (auto &row : events) {
            if (row.run_batch_id == event.run_batch_id && row.event_id == event.event_id) {
                row = event;
                return {ArchiveStatus::Committed};
            }
        }
        events.push_back(event);
        return {ArchiveStatus::Committed};
    }
    PersistReceipt commit(const TaskTerminalRecord &task) override
    {
        terminals.push_back(task);
        return {ArchiveStatus::Committed};
    }
    PersistReceipt commit(const CommandDispatchRecord &record) override
    {
        if (failCommandWrite) {
            return {ArchiveStatus::Failed, record.request_id, "mock write failed"};
        }
        auto saved = record;
        saved.archive_status = ArchiveStatus::Committed;
        for (auto &row : records) {
            if (row.run_batch_id == record.run_batch_id && row.request.cmd_id == record.request.cmd_id) {
                row = saved;
                return {ArchiveStatus::Committed, record.request_id};
            }
        }
        records.push_back(saved);
        return {ArchiveStatus::Committed, record.request_id};
    }
    PersistReceipt saveRule(const AlarmRule &rule) override
    {
        for (auto &row : savedRules) {
            if (row.rule_id == rule.rule_id && row.device_id == rule.device_id) {
                row = rule;
                return {ArchiveStatus::Committed};
            }
        }
        savedRules.push_back(rule);
        return {ArchiveStatus::Committed};
    }
    void close() override {}
};

struct MockController final : IConsoleController {
    explicit MockController(IDataRepository &repo) : repository(repo)
    {
        HistoryQueryFilter filter;
        filter.only_pending_commands = true;
        for (const auto &row : repository.commands(filter)) {
            recoveryQueries.push_back({row.request.cmd_id, row.run_batch_id});
        }
    }
    IDataRepository &repository;
    std::vector<CmdQueryReqPayload> recoveryQueries;
    ConsoleHealthState health;
    std::function<void(const DeviceVisualState &)> onDevice;
    std::function<void(const CommandDispatchRecord &)> onCommand;
    std::function<void(const ConsoleHealthState &)> onHealth;

    void publishHealth(ConsoleHealthState next)
    {
        next.can_recover_simulator = next.simulator_state == SimulatorProcessState::CrashedExited;
        next.can_dispatch_command = next.ctrl_handshake_ready && !next.storage_degraded
            && next.simulator_state == SimulatorProcessState::RunningVerified;
        health = next;
        if (onHealth) onHealth(health);
    }
    void publishDevice(const DeviceVisualState &state)
    {
        repository.commit(state);
        if (onDevice) onDevice(state);
    }
    CommandDispatchRecord publishCommand(CommandDispatchRecord record)
    {
        const auto receipt = repository.commit(record);
        record.archive_status = receipt.status;
        if (receipt.status == ArchiveStatus::Failed) {
            record.status_detail = receipt.detail;
        }
        if (onCommand) onCommand(record);
        return record;
    }
    CommandDispatchRecord dispatch(std::uint64_t id, const CmdRequestPayload &request) override
    {
        CommandDispatchRecord record;
        record.run_batch_id = health.active_batch_id;
        record.request_id = id;
        record.request = request;
        if (!health.can_dispatch_command) {
            return record;
        }
        record.issued_utc_ms = 1700000000000ull;
        record.issued_ctrl_gen = 3;
        record.lifecycle = CommandLifecycle::SentPending;
        return publishCommand(record);
    }
    PersistReceipt updateRule(const AlarmRule &rule) override { return repository.saveRule(rule); }
    PersistReceipt acknowledge(const BatchId &, std::uint64_t) override { return {}; }
    bool startSimulator(const FleetInitConfig &) override { return true; }
    void stopSimulator() override {}
    bool recoverSimulator() override { return health.can_recover_simulator; }
    void observe(std::function<void(const DeviceVisualState &)> callback) override
    {
        onDevice = std::move(callback);
    }
    void observeCommand(std::function<void(const CommandDispatchRecord &)> callback) override
    {
        onCommand = std::move(callback);
    }
    void observeHealth(std::function<void(const ConsoleHealthState &)> callback) override
    {
        onHealth = std::move(callback);
        if (onHealth) onHealth(health);
    }
    void close() override
    {
        observe({});
        observeCommand({});
        observeHealth({});
    }
};

struct MockProvider final : IExtensionProvider {
    std::string report(const IDataReadRepository &repo, const HistoryQueryFilter &filter) const override
    {
        return std::to_string(repo.statistics(filter).completed_jobs);
    }
};
} // namespace

std::unique_ptr<IDataRepository> createDataRepository(const std::string &)
{
    return std::make_unique<MockRepository>();
}

std::unique_ptr<IConsoleController> createConsoleController(IDataRepository &repo)
{
    return std::make_unique<MockController>(repo);
}

std::unique_ptr<IExtensionProvider> createExtensionProvider()
{
    return std::make_unique<MockProvider>();
}
} // namespace fdm::common

void CommonContractTests::consoleContracts()
{
    static_assert(!std::is_convertible_v<IDataReadRepository *, IDataRepository *>);
    static_assert(!std::is_invocable_v<decltype(&IDataRepository::saveRule),
                                       IDataReadRepository &, const AlarmRule &>);
    auto repo = createDataRepository("");
    auto controller = createConsoleController(*repo);
    auto provider = createExtensionProvider();
    const IDataReadRepository &view = *repo;
    TaskTerminalRecord completed;
    completed.job_id = 7;
    completed.state = TaskTerminalState::Completed;
    QCOMPARE(repo->commit(completed).status, ArchiveStatus::Committed);
    QCOMPARE(provider->report(view, {}), std::string("1"));
    QCOMPARE(controller->updateRule({}).status, ArchiveStatus::Committed);
    QCOMPARE(view.rules().size(), std::size_t(1));
    for (qulonglong id : {9007199254740993ull, 18446744073709551615ull}) {
        CmdRequestPayload request;
        request.cmd_id = id;
        const auto record = controller->dispatch(4, request);
        QCOMPARE(record.lifecycle, CommandLifecycle::NotSent);
        const QString digits = QString::number(record.request.cmd_id);
        bool ok = false;
        QCOMPARE(digits.toULongLong(&ok), id);
        QVERIFY(ok);
    }
    provider.reset();
    controller->close();
    controller.reset();
    repo->close();
}

namespace {
ConsoleHealthState runningHealth(const BatchId &batch)
{
    ConsoleHealthState state;
    state.active_batch_id = batch;
    state.ctrl_handshake_ready = true;
    state.data_handshake_ready = true;
    state.simulator_state = SimulatorProcessState::RunningVerified;
    return state;
}

CmdRequestPayload jobCommand(std::uint64_t id, CommandType type, std::uint64_t job)
{
    CmdRequestPayload request;
    request.cmd_id = id;
    request.device_id = 7;
    request.cmd_type = type;
    request.params = type == CommandType::InsertJob
        ? encodeCommandParams(type, InsertJobCommandParams{job, 20, 15, 400})
        : encodeCommandParams(type, CancelJobCommandParams{job});
    request.param_digest = computeCommandParamDigest(request);
    return request;
}

void markExecuted(CommandDispatchRecord &record, std::uint32_t version)
{
    record.lifecycle = CommandLifecycle::Concluded;
    record.exec_status = CommandExecStatus::Executed;
    record.has_evidence = true;
    record.evidence.cmd_id = record.request.cmd_id;
    record.evidence.exec_status = record.exec_status;
    record.evidence.applied_device_version = version;
    record.evidence.applied_global_control_version = 2;
    record.evidence.device_state = record.request.cmd_type == CommandType::InsertJob
        ? DeviceState::Printing : DeviceState::Idle;
}
} // namespace

void CommonContractTests::consoleCommandRecovery()
{
    MockRepository repo;
    const IDataReadRepository &view = repo;
    const BatchId a{1}, b{2};
    const auto insert = jobCommand(1, CommandType::InsertJob, 42);
    const auto cancel = jobCommand(2, CommandType::CancelJob, 42);
    {
        MockController first(repo);
        first.publishHealth(runningHealth(a));
        auto added = first.dispatch(101, insert);
        markExecuted(added, 10);
        QCOMPARE(first.publishCommand(added).archive_status, ArchiveStatus::Committed);
        auto canceled = first.dispatch(102, cancel);
        markExecuted(canceled, 11);
        QCOMPARE(first.publishCommand(canceled).archive_status, ArchiveStatus::Committed);
        TaskTerminalRecord terminal{a, 7, 42, 81, cancel.cmd_id, 1700000010000ull,
                                    TaskTerminalState::Canceled};
        QCOMPARE(repo.commit(terminal).status, ArchiveStatus::Committed);

        const auto pending = jobCommand(3, CommandType::InsertJob, 43);
        first.dispatch(103, pending);
        first.publishHealth(runningHealth(b));
        auto stopped = first.dispatch(201, insert);
        stopped.lifecycle = CommandLifecycle::UnknownStopped;
        stopped.status_detail = "evidence expired";
        first.publishCommand(stopped);
        first.dispatch(203, pending); // Same cmd_id, different batch.
        first.close();
    }

    MockController rebuilt(repo);
    QCOMPARE(rebuilt.recoveryQueries.size(), std::size_t(2));
    QCOMPARE(rebuilt.recoveryQueries[0].run_batch_id, a);
    QCOMPARE(rebuilt.recoveryQueries[1].run_batch_id, b);
    for (const auto &query : rebuilt.recoveryQueries) {
        QCOMPARE(query.cmd_id, 3ull);
    }
    HistoryQueryFilter filter;
    filter.run_batch_id = b;
    filter.only_pending_commands = true;
    QCOMPARE(view.commands(filter).size(), std::size_t(2)); // filter_batch is false.
    filter.filter_batch = true;
    const auto pending = view.commands(filter);
    QCOMPARE(pending.size(), std::size_t(1));
    QCOMPARE(pending[0].request_id, 203ull);
    QCOMPARE(pending[0].lifecycle, CommandLifecycle::SentPending);
    QVERIFY(!pending[0].has_evidence);
    filter.run_batch_id = {};
    QCOMPARE(view.commands(filter).size(), std::size_t(2)); // All-zero batch.
    filter.only_pending_commands = false;
    filter.run_batch_id = b;
    const auto stopped = view.commands(filter);
    QCOMPARE(stopped.size(), std::size_t(2));
    QCOMPARE(stopped[0].lifecycle, CommandLifecycle::UnknownStopped);
    QCOMPARE(stopped[0].status_detail, std::string("evidence expired"));
    QVERIFY(view.tasks(filter).empty());

    filter.run_batch_id = a;
    filter.device_id = 7;
    const auto records = view.commands(filter);
    QCOMPARE(records.size(), std::size_t(3));
    QCOMPARE(records[0].request.cmd_type, CommandType::InsertJob);
    QCOMPARE(records[0].request.params, insert.params);
    QVERIFY(verifyCommandParamDigest(records[0].request));
    QCOMPARE(records[0].issued_ctrl_gen, 3u);
    QCOMPARE(records[0].issued_utc_ms, 1700000000000ull);
    QCOMPARE(records[0].lifecycle, CommandLifecycle::Concluded);
    QVERIFY(records[0].has_evidence && records[1].has_evidence);
    QCOMPARE(records[0].evidence.exec_status, CommandExecStatus::Executed);
    QCOMPARE(records[0].evidence.applied_device_version, 10u);
    QCOMPARE(records[0].evidence.device_state, DeviceState::Printing);
    QCOMPARE(records[1].request.cmd_type, CommandType::CancelJob);
    QCOMPARE(records[1].evidence.applied_device_version, 11u);
    const auto tasks = view.tasks(filter);
    QCOMPARE(tasks.size(), std::size_t(1));
    QCOMPARE(tasks[0].state, TaskTerminalState::Canceled);
    QCOMPARE(tasks[0].job_id, 42ull);
    QCOMPARE(tasks[0].cmd_id, records[1].request.cmd_id);
    rebuilt.close();
}

void CommonContractTests::consoleAlarmRecords()
{
    MockRepository repo;
    MockController controller(repo);
    const IDataReadRepository &view = repo;
    AlarmRule hot;
    hot.rule_id = 1;
    hot.rule_version = 1;
    hot.clock = AlarmClock::Real;
    hot.severity = AlarmSeverity::Critical;
    AlarmRule low;
    low.rule_id = 2;
    low.rule_version = 1;
    low.device_id = 7;
    low.field = TelemetryFieldIndex::RemainingFilament;
    low.trigger_below = true;
    low.threshold_value = 500000; // REQ-B01b4, mg.
    QCOMPARE(controller.updateRule(hot).status, ArchiveStatus::Committed);
    QCOMPARE(controller.updateRule(low).status, ArchiveStatus::Committed);
    const auto rules = view.rules();
    QCOMPARE(rules.size(), std::size_t(2));
    QCOMPARE(rules[0].device_id, 0u);
    QCOMPARE(rules[0].field, TelemetryFieldIndex::HotendTemperature);
    QCOMPARE(rules[0].threshold_value, 26500);
    QVERIFY(!rules[0].trigger_below);
    QCOMPARE(rules[1].device_id, 7u);
    QCOMPARE(rules[1].kind, AlarmRuleKind::OverLimit);
    QCOMPARE(rules[1].field, TelemetryFieldIndex::RemainingFilament);
    QVERIFY(rules[1].trigger_below);
    QCOMPARE(rules[1].threshold_value, 500000);

    AlarmRecord process;
    process.run_batch_id = {1};
    process.event_id = 1;
    process.device_id = low.device_id;
    process.rule_id = low.rule_id;
    process.rule_version = low.rule_version;
    process.clock = low.clock;
    process.severity = low.severity;
    process.effective_threshold = low.threshold_value;
    process.raised_utc_ms = 1700000000000ull;
    process.has_remind_anchor = true;
    process.last_reminded_process_ms = 42000;
    process.reminder_count = 1;
    QCOMPARE(repo.commit(process).status, ArchiveStatus::Committed);
    process.phase = AlarmPhase::RecoveredPhysical;
    process.ended_utc_ms = process.raised_utc_ms + 1200;
    QCOMPARE(repo.commit(process).status, ArchiveStatus::Committed);

    AlarmRecord real;
    real.run_batch_id = process.run_batch_id;
    real.event_id = 2;
    real.device_id = 7;
    real.rule_id = hot.rule_id;
    real.rule_version = hot.rule_version;
    real.clock = hot.clock;
    real.severity = hot.severity;
    real.effective_threshold = hot.threshold_value;
    real.raised_utc_ms = 1700000005000ull;
    real.has_remind_anchor = true;
    real.last_reminded_real_utc_ms = real.raised_utc_ms;
    real.reminder_count = 1;
    QCOMPARE(repo.commit(real).status, ArchiveStatus::Committed);
    ++hot.rule_version;
    hot.severity = AlarmSeverity::Info;
    hot.threshold_value = 27000;
    QCOMPARE(controller.updateRule(hot).status, ArchiveStatus::Committed);
    QCOMPARE(view.rules().at(0).rule_version, 2u);
    const auto events = view.alarms({});
    QCOMPARE(events.size(), std::size_t(2));
    QCOMPARE(events[0].phase, AlarmPhase::RecoveredPhysical);
    QCOMPARE(events[0].clock, AlarmClock::Process);
    QVERIFY(events[0].has_remind_anchor);
    QCOMPARE(events[0].last_reminded_process_ms, 42000ull);
    QCOMPARE(events[0].last_reminded_real_utc_ms, 0ull);
    QCOMPARE(events[0].effective_threshold, 500000);
    QCOMPARE(events[1].clock, AlarmClock::Real);
    QVERIFY(events[1].has_remind_anchor);
    QCOMPARE(events[1].last_reminded_real_utc_ms, real.raised_utc_ms);
    QCOMPARE(events[1].last_reminded_process_ms, 0ull);
    QCOMPARE(events[1].severity, AlarmSeverity::Critical);
    QCOMPARE(events[1].effective_threshold, 26500);
    QCOMPARE(events[1].rule_version, 1u);

    real.run_batch_id = {2};
    real.has_remind_anchor = false;
    real.last_reminded_real_utc_ms = 0;
    real.remind_anchor_unknown_after_restart = true;
    QCOMPARE(repo.commit(real).status, ArchiveStatus::Committed);
    HistoryQueryFilter filter;
    filter.filter_batch = true;
    filter.run_batch_id = real.run_batch_id;
    const auto afterRestart = view.alarms(filter);
    QCOMPARE(afterRestart.size(), std::size_t(1));
    QVERIFY(!afterRestart[0].has_remind_anchor);
    QVERIFY(afterRestart[0].remind_anchor_unknown_after_restart);
    controller.close();
}

void CommonContractTests::consoleHealthCallbacks()
{
    MockRepository repo;
    MockController mock(repo);
    IConsoleController &controller = mock;
    auto state = runningHealth({1});
    state.speed_multiplier_centi = 1000;
    state.status_summary = "ready";
    mock.publishHealth(state);

    std::vector<ConsoleHealthState> health;
    std::vector<CommandDispatchRecord> updates;
    int deviceCalls = 0;
    controller.observe([&deviceCalls](const DeviceVisualState &) { ++deviceCalls; });
    controller.observeCommand([&updates](const CommandDispatchRecord &row) { updates.push_back(row); });
    controller.observeHealth([&health](const ConsoleHealthState &s) { health.push_back(s); });
    QCOMPARE(health.size(), std::size_t(1)); // Delivered before registration returned.
    QCOMPARE(health[0].active_batch_id, state.active_batch_id);
    QCOMPARE(health[0].speed_multiplier_centi, 1000u);
    QCOMPARE(health[0].status_summary, std::string("ready"));
    QVERIFY(health[0].ctrl_handshake_ready && health[0].data_handshake_ready);
    QVERIFY(health[0].can_dispatch_command && !health[0].can_recover_simulator);
    DeviceVisualState device;
    device.run_batch_id = state.active_batch_id;
    device.sample.device_id = 7;
    mock.publishDevice(device);
    QCOMPARE(deviceCalls, 1);

    const auto insert = jobCommand(1, CommandType::InsertJob, 42);
    auto late = controller.dispatch(101, insert);
    QCOMPARE(updates.size(), std::size_t(1));
    QCOMPARE(updates[0].lifecycle, CommandLifecycle::SentPending);
    QCOMPARE(updates[0].archive_status, ArchiveStatus::Committed);
    repo.failCommandWrite = true;
    markExecuted(late, 10);
    mock.publishCommand(late);
    QCOMPARE(updates.size(), std::size_t(2));
    QCOMPARE(updates[1].request_id, 101ull);
    QCOMPARE(updates[1].request.cmd_id, insert.cmd_id);
    QCOMPARE(updates[1].lifecycle, CommandLifecycle::Concluded);
    QCOMPARE(updates[1].exec_status, CommandExecStatus::Executed);
    QVERIFY(updates[1].has_evidence && updates[1].evidence == late.evidence);
    QCOMPARE(updates[1].archive_status, ArchiveStatus::Failed);
    QCOMPARE(updates[1].status_detail, std::string("mock write failed"));
    const auto stored = repo.commands({});
    QCOMPARE(stored.size(), std::size_t(1));
    QCOMPARE(stored[0].lifecycle, CommandLifecycle::SentPending);
    QVERIFY(!stored[0].has_evidence);

    state.storage_degraded = true;
    mock.publishHealth(state);
    QVERIFY(health.back().storage_degraded && !health.back().can_dispatch_command);
    QCOMPARE(controller.dispatch(102, insert).lifecycle, CommandLifecycle::NotSent);
    repo.failCommandWrite = false;
    state.storage_degraded = false;
    state.ctrl_handshake_ready = false;
    mock.publishHealth(state);
    QVERIFY(!health.back().ctrl_handshake_ready && health.back().data_handshake_ready);
    QVERIFY(!health.back().can_dispatch_command);
    state.data_handshake_ready = false;
    state.simulator_state = SimulatorProcessState::LinkLostUnverified;
    mock.publishHealth(state);
    QCOMPARE(health.back().simulator_state, SimulatorProcessState::LinkLostUnverified);
    QVERIFY(!health.back().can_recover_simulator && !controller.recoverSimulator());
    state.simulator_state = SimulatorProcessState::CrashedExited;
    mock.publishHealth(state);
    QCOMPARE(health.back().simulator_state, SimulatorProcessState::CrashedExited);
    QVERIFY(health.back().can_recover_simulator && controller.recoverSimulator());
    QCOMPARE(health.size(), std::size_t(5));

    controller.observe({});
    controller.observeCommand({});
    controller.observeHealth({});
    mock.publishDevice(device);
    QCOMPARE(mock.publishCommand(late).archive_status, ArchiveStatus::Committed);
    mock.publishHealth(runningHealth({2}));
    QCOMPARE(deviceCalls, 1);
    QCOMPARE(updates.size(), std::size_t(2));
    QCOMPARE(health.size(), std::size_t(5));
    controller.close();
}

void CommonContractTests::crcAndGoldenFrame()
{
    const QByteArray known("123456789");
    const std::vector<std::uint8_t> knownBytes = spanBytes(known);
    QCOMPARE(crc32(knownBytes), 0xcbf43926u);

    const std::vector<std::uint8_t> fixture = readHexFixture();
    QCOMPARE(fixture.size(), std::size_t(179));
    Frame frame;
    std::size_t consumed = 0;
    QCOMPARE(decodeFrame(fixture, &frame, &consumed), DecodeError::None);
    QCOMPARE(consumed, fixture.size());
    QCOMPARE(frame.header.proto_major, kProtocolMajor);
    QCOMPARE(frame.header.channel_role, ChannelRole::Data);
    QCOMPARE(frame.header.msg_type, MsgType::TelemetryBatch);
    QCOMPARE(frame.header.channel_gen, 2u);
    QCOMPARE(frame.header.channel_seq, std::uint64_t(7));
    QCOMPARE(frame.header.payload_len, 131u);
    TypedMessage decoded;
    QVERIFY(decodeTypedMessage(frame.header.msg_type, frame.payload, &decoded));
    const auto *telemetry = std::get_if<TelemetryBatchPayload>(&decoded.body);
    QVERIFY(telemetry != nullptr);
    QCOMPARE(telemetry->samples.size(), std::size_t(1));
    QCOMPARE(telemetry->samples.front().process_time_ms,
             std::uint64_t(0x0102030405060709ull));
    QCOMPARE(telemetry->samples.front().job_id,
             std::uint64_t(0x1122334455667788ull));
    QCOMPARE(telemetry->samples.front().fan_speed_centi_pct,
             std::uint16_t(10000));
    QCOMPARE(telemetry->samples.front().fault_mask, kValidFaultMask);
    QCOMPARE(encodeTypedMessage(decoded), frame.payload);
    QCOMPARE(encodeFrame(frame), fixture);
}

void CommonContractTests::messageRoundTrips()
{
    const std::array<MsgType, 13> types = {
        MsgType::HelloReq, MsgType::HelloAck, MsgType::ErrorNack,
        MsgType::HeartbeatBatch, MsgType::CmdRequest, MsgType::CmdAck,
        MsgType::CmdQueryReq, MsgType::CmdQueryResp, MsgType::ShutdownNotice,
        MsgType::FreshSnapshot, MsgType::TelemetryBatch,
        MsgType::TelemetryGapNotice, MsgType::BackfillBatch
    };
    for (const MsgType type : types) {
        Message original;
        original.type = type;
        original.payload = {1, 2, 3, static_cast<std::uint8_t>(type)};
        const std::vector<std::uint8_t> bytes = encodeMessage(original);
        Message decoded;
        QVERIFY(decodeMessage(bytes, &decoded));
        QCOMPARE(decoded.type, original.type);
        QCOMPARE(decoded.payload, original.payload);
    }
}

void CommonContractTests::typedPayloadRoundTrips()
{
    HelloReqPayload helloReq;
    helloReq.requested_gen = 3;
    helloReq.pid_clue = 123;
    helloReq.instance_token[15] = 8;
    HelloAckPayload helloAck;
    helloAck.confirmed_gen = 4;
    helloAck.start_time_hint_utc_ms = 0x100000007ull;
    ErrorNackPayload nack;
    nack.error_code = ErrorCode::BadCrc;
    nack.rejected_type = MsgType::CmdRequest;
    HeartbeatBatchPayload heartbeat;
    heartbeat.items.push_back({1, DeviceState::Printing, 2, 8, 0, true});
    heartbeat.process_time_ms = 0x100000001ull;
    CmdRequestPayload request;
    request.cmd_id = 9;
    request.cmd_type = CommandType::InsertJob;
    request.device_id = 1;
    request.params = encodeCommandParams(request.cmd_type, InsertJobCommandParams{42, 20, 15, 400});
    request.param_digest[31] = 7;
    CmdAckPayload ack;
    ack.cmd_id = 9;
    ack.exec_status = CommandExecStatus::Executed;
    ack.evidence.cmd_id = 9;
    ack.evidence.exec_status = ack.exec_status;
    ack.applied_device_version = 3;
    ack.applied_global_control_version = 11;
    ack.evidence.applied_device_version = ack.applied_device_version;
    ack.evidence.applied_global_control_version = ack.applied_global_control_version;
    ack.evidence.state_summary = "inserted";
    CmdQueryReqPayload queryRequest;
    queryRequest.cmd_id = 9;
    queryRequest.run_batch_id[1] = 5;
    CmdQueryRespPayload queryResponse;
    queryResponse.cmd_id = 9;
    queryResponse.query_status = CmdQueryStatus::Found;
    queryResponse.evidence = ack.evidence;
    ShutdownNoticePayload shutdown;
    shutdown.reason = ShutdownReason::Restart;
    shutdown.shutdown_utc_ms = 0x100000008ull;
    TelemetrySample sample;
    sample.device_id = 1;
    sample.sample_seq = 8;
    sample.process_time_ms = 0x100000002ull;
    sample.job_id = 42;
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    sample.device_state = DeviceState::Printing;
    sample.fault_mask = faultMask(FaultBit::HeaterFailure)
        | faultMask(FaultBit::MotorStall);
    sample.fan_speed_centi_pct = 10000;
    FreshSnapshotPayload snapshot;
    snapshot.chunk.chunk_count = 1;
    FreshSnapshotItem snapshotItem;
    snapshotItem.heartbeat = heartbeat.items.front();
    snapshotItem.latest_sample = sample;
    snapshotItem.live_start_seq = 9;
    snapshot.items.push_back(snapshotItem);
    FreshSnapshotPayload mismatchedSnapshot = snapshot;
    mismatchedSnapshot.items.front().heartbeat.device_id = 2;
    QVERIFY(encodeTypedMessage(
                {MsgType::FreshSnapshot, mismatchedSnapshot})
            .empty());
    TelemetryBatchPayload telemetry;
    telemetry.chunk.chunk_count = 1;
    telemetry.samples.push_back(sample);
    TelemetryGapNoticePayload gap;
    gap.run_batch_id[0] = 7;
    gap.device_id = 1;
    gap.missing_seq_from = 6;
    gap.missing_seq_to = 8;
    gap.dropped_count = 3;
    BackfillBatchPayload backfill;
    backfill.chunk.chunk_count = 1;
    backfill.samples.push_back(sample);
    backfill.samples.front().sample_seq = 6;

    const std::vector<TypedMessage> messages = {
        {MsgType::HelloReq, helloReq},
        {MsgType::HelloAck, helloAck},
        {MsgType::ErrorNack, nack},
        {MsgType::HeartbeatBatch, heartbeat},
        {MsgType::CmdRequest, request},
        {MsgType::CmdAck, ack},
        {MsgType::CmdQueryReq, queryRequest},
        {MsgType::CmdQueryResp, queryResponse},
        {MsgType::ShutdownNotice, shutdown},
        {MsgType::FreshSnapshot, snapshot},
        {MsgType::TelemetryBatch, telemetry},
        {MsgType::TelemetryGapNotice, gap},
        {MsgType::BackfillBatch, backfill}
    };
    for (const TypedMessage &original : messages) {
        const std::vector<std::uint8_t> bytes = encodeTypedMessage(original);
        QVERIFY(!bytes.empty());
        TypedMessage decoded;
        QVERIFY(decodeTypedMessage(original.type, bytes, &decoded));
        QCOMPARE(decoded.type, original.type);
        QCOMPARE(decoded.body.index(), original.body.index());
        QCOMPARE(encodeTypedMessage(decoded), bytes);
        const auto &body = decoded.body;
        switch (original.type) {
        case MsgType::HelloReq: {
            const auto &req = std::get<HelloReqPayload>(body);
            QCOMPARE(req.requested_gen, helloReq.requested_gen);
            QCOMPARE(req.pid_clue, helloReq.pid_clue);
            QCOMPARE(req.instance_token, helloReq.instance_token);
            break;
        }
        case MsgType::HelloAck: {
            const auto &reply = std::get<HelloAckPayload>(body);
            QCOMPARE(reply.confirmed_gen, helloAck.confirmed_gen);
            QCOMPARE(reply.start_time_hint_utc_ms, helloAck.start_time_hint_utc_ms);
            break;
        }
        case MsgType::ErrorNack: {
            const auto &error = std::get<ErrorNackPayload>(body);
            QCOMPARE(error.error_code, nack.error_code);
            QCOMPARE(error.rejected_type, nack.rejected_type);
            break;
        }
        case MsgType::HeartbeatBatch: {
            const auto &batch = std::get<HeartbeatBatchPayload>(body);
            QCOMPARE(batch.process_time_ms, heartbeat.process_time_ms);
            QCOMPARE(batch.items.size(), heartbeat.items.size());
            QCOMPARE(batch.items[0].last_sample_seq, heartbeat.items[0].last_sample_seq);
            break;
        }
        case MsgType::CmdRequest: {
            const auto &cmd = std::get<CmdRequestPayload>(body);
            QCOMPARE(cmd.cmd_id, request.cmd_id);
            QCOMPARE(cmd.cmd_type, request.cmd_type);
            QCOMPARE(cmd.params, request.params);
            QCOMPARE(cmd.param_digest, request.param_digest);
            break;
        }
        case MsgType::CmdAck: {
            const auto &reply = std::get<CmdAckPayload>(body);
            QCOMPARE(reply.cmd_id, ack.cmd_id);
            QCOMPARE(reply.exec_status, ack.exec_status);
            QCOMPARE(reply.evidence.exec_status, ack.exec_status);
            QCOMPARE(reply.evidence.applied_device_version, ack.applied_device_version);
            break;
        }
        case MsgType::CmdQueryReq: {
            const auto &query = std::get<CmdQueryReqPayload>(body);
            QCOMPARE(query.cmd_id, queryRequest.cmd_id);
            QCOMPARE(query.run_batch_id, queryRequest.run_batch_id);
            break;
        }
        case MsgType::CmdQueryResp: {
            const auto &reply = std::get<CmdQueryRespPayload>(body);
            QCOMPARE(reply.query_status, queryResponse.query_status);
            QCOMPARE(reply.evidence.exec_status, ack.exec_status);
            QCOMPARE(reply.evidence.applied_global_control_version,
                     ack.applied_global_control_version);
            QCOMPARE(reply.evidence.state_summary, ack.evidence.state_summary);
            break;
        }
        case MsgType::ShutdownNotice: {
            const auto &notice = std::get<ShutdownNoticePayload>(body);
            QCOMPARE(notice.reason, shutdown.reason);
            QCOMPARE(notice.shutdown_utc_ms, shutdown.shutdown_utc_ms);
            break;
        }
        case MsgType::FreshSnapshot: {
            const auto &items = std::get<FreshSnapshotPayload>(body).items;
            QCOMPARE(items.size(), snapshot.items.size());
            QCOMPARE(items[0].live_start_seq, snapshotItem.live_start_seq);
            QCOMPARE(items[0].latest_sample.job_id, sample.job_id);
            break;
        }
        case MsgType::TelemetryBatch: {
            const auto &samples = std::get<TelemetryBatchPayload>(body).samples;
            QCOMPARE(samples.size(), telemetry.samples.size());
            QCOMPARE(samples[0].process_time_ms, sample.process_time_ms);
            QCOMPARE(samples[0].fan_speed_centi_pct, sample.fan_speed_centi_pct);
            break;
        }
        case MsgType::TelemetryGapNotice: {
            const auto &notice = std::get<TelemetryGapNoticePayload>(body);
            QCOMPARE(notice.run_batch_id, gap.run_batch_id);
            QCOMPARE(notice.missing_seq_from, gap.missing_seq_from);
            QCOMPARE(notice.missing_seq_to, gap.missing_seq_to);
            QCOMPARE(notice.dropped_count, gap.dropped_count);
            break;
        }
        case MsgType::BackfillBatch: {
            const auto &samples = std::get<BackfillBatchPayload>(body).samples;
            QCOMPARE(samples.size(), backfill.samples.size());
            QCOMPARE(samples[0].sample_seq, backfill.samples[0].sample_seq);
            QCOMPARE(samples[0].fault_mask, sample.fault_mask);
            break;
        }
        }
        const std::span<const std::uint8_t> truncated(bytes.data(), bytes.size() - 1);
        QVERIFY(!decodeTypedMessage(original.type, truncated, &decoded));
    }
}

void CommonContractTests::commandParameters()
{
    struct Example {
        CommandType type;
        CommandParams params;
        QByteArray hex;
    };
    const Example examples[] = {
        {CommandType::InjectFault, FaultCommandParams{FaultBit::MotorStall}, "20000000"},
        {CommandType::ClearFault, FaultCommandParams{FaultBit::HeaterFailure}, "10000000"},
        {CommandType::InsertJob, InsertJobCommandParams{0x0102030405060708ull, 2, 3, 4},
         "0807060504030201020000000300000004000000"},
        {CommandType::CancelJob, CancelJobCommandParams{9}, "0900000000000000"},
        {CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000}, "e8030000"}
    };
    for (const auto &example : examples) {
        auto bytes = encodeCommandParams(example.type, example.params);
        QCOMPARE(bytes, spanBytes(QByteArray::fromHex(example.hex)));
        CommandParams decoded;
        QVERIFY(decodeCommandParams(example.type, bytes, &decoded));
        QCOMPARE(encodeCommandParams(example.type, decoded), bytes);
        CmdRequestPayload request;
        request.cmd_id = 1;
        request.cmd_type = example.type;
        request.params = bytes;
        const bool fleet = example.type == CommandType::SetSpeedMultiplier;
        request.device_id = fleet ? 0 : 7;
        request.target_scope = fleet ? CommandScope::Fleet : CommandScope::SingleDevice;
        const auto wire = encodeTypedMessage({MsgType::CmdRequest, request});
        TypedMessage message;
        QVERIFY(decodeTypedMessage(MsgType::CmdRequest, wire, &message));
        for (int offset : {0, 8, 9, 13, 18}) {
            auto bad = wire;
            bad[offset] = (offset == 8 || offset == 13 || offset == 18) ? 0xff : 0;
            if (offset == 9 && fleet) {
                bad[offset] = 1;
            }
            if (offset == 18) {
                std::fill(bad.begin() + 18, bad.end() - 32, 0);
            }
            QVERIFY(!decodeTypedMessage(MsgType::CmdRequest, bad, &message));
        }
        request.device_id = fleet ? 7 : 0;
        QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());
        request.device_id = fleet ? 0 : 7;
        request.target_scope = fleet ? CommandScope::SingleDevice : CommandScope::Fleet;
        QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());
        bytes.push_back(0);
        QVERIFY(!decodeCommandParams(example.type, bytes, &decoded));
        bytes.resize(bytes.size() - 2);
        QVERIFY(!decodeCommandParams(example.type, bytes, &decoded));
    }
    for (auto type : {CommandType::InjectFault, CommandType::ClearFault}) {
        for (auto fault : {FaultBit::HotendOverTemperature, FaultBit::FilamentRunout,
                           FaultBit::HeaterFailure, FaultBit::MotorStall}) {
            QVERIFY(!encodeCommandParams(type, FaultCommandParams{fault}).empty());
        }
        for (auto bad : {FaultBit::None, FaultBit::NozzleClog, FaultBit::BedOverTemperature,
                         static_cast<FaultBit>(0x3f)}) {
            QVERIFY(encodeCommandParams(type, FaultCommandParams{bad}).empty());
        }
    }
    for (const auto &bad : {InsertJobCommandParams{0,1,1,1}, InsertJobCommandParams{1,0,1,1},
                           InsertJobCommandParams{1,1,0,1}, InsertJobCommandParams{1,1,1,0}}) {
        QVERIFY(encodeCommandParams(CommandType::InsertJob, bad).empty());
    }
    QVERIFY(encodeCommandParams(CommandType::CancelJob, CancelJobCommandParams{}).empty());
    QVERIFY(encodeCommandParams(CommandType::CancelJob, SetSpeedCommandParams{}).empty());
    QVERIFY(!encodeCommandParams(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{100}).empty());
    QVERIFY(encodeCommandParams(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{101}).empty());
}

void CommonContractTests::commandDigestAndTargets()
{
    CmdRequestPayload request;
    request.cmd_id = 4;
    request.device_id = 7;
    request.params = encodeCommandParams(request.cmd_type, FaultCommandParams{FaultBit::HeaterFailure});
    QCOMPARE(encodeCanonicalCommandDigestInput(request),
             spanBytes(QByteArray::fromHex("0107000000010400000010000000")));
    request.param_digest = computeCommandParamDigest(request);
    const auto expected = spanBytes(QByteArray::fromHex(
        "5aba9fd84f2713fd139fe6990e56d3a1baaf13439514f6fa97e295eab54dc645"));
    QVERIFY(std::equal(expected.begin(), expected.end(), request.param_digest.begin(), request.param_digest.end()));
    ++request.cmd_id;
    QVERIFY(verifyCommandParamDigest(request));
    request.params[0] = 32;
    QVERIFY(!verifyCommandParamDigest(request));
    request.params[0] = 16;
    ++request.device_id;
    QVERIFY(!verifyCommandParamDigest(request));
    --request.device_id;
    request.param_digest[0] ^= 1;
    QVERIFY(!verifyCommandParamDigest(request));
    request.cmd_id = 0;
    QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());
    request.cmd_id = 4;
    request.target_scope = CommandScope::Task;
    QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());
    request.target_scope = CommandScope::SingleDevice;
    request.cmd_type = static_cast<CommandType>(255);
    request.param_digest = {};
    QVERIFY(!verifyCommandParamDigest(request));
    QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());
}

void CommonContractTests::evidenceWireRules()
{
    CmdAckPayload ack;
    ack.cmd_id = 7;
    ack.exec_status = CommandExecStatus::RejectedConflict;
    ack.evidence.cmd_id = ack.cmd_id;
    ack.evidence.exec_status = ack.exec_status;
    ack.evidence.fault_mask = 0x3fu;
    ack.evidence.state_summary.assign(kMaxStateSummaryBytes, 'x');
    CmdQueryRespPayload response;
    response.cmd_id = ack.cmd_id;
    response.query_status = CmdQueryStatus::Found;
    response.evidence = ack.evidence;

    // Both prefixes are 17 bytes. Evidence starts with u64 ID + u8 status,
    // then time, two versions, device state, u32 mask and u16 text length.
    constexpr std::size_t statusOffset = 17 + 8;
    constexpr std::size_t maskOffset = statusOffset + 1 + 8 + 4 + 4 + 1;
    constexpr std::size_t lengthOffset = maskOffset + 4;
    for (const MsgType type : {MsgType::CmdAck, MsgType::CmdQueryResp}) {
        const TypedMessage message = type == MsgType::CmdAck
            ? TypedMessage{type, ack} : TypedMessage{type, response};
        const auto bytes = encodeTypedMessage(message);
        QCOMPARE(bytes.size(), lengthOffset + 2 + kMaxStateSummaryBytes);
        QCOMPARE(bytes[maskOffset], 0x3fu);
        TypedMessage decoded;
        QVERIFY(decodeTypedMessage(type, bytes, &decoded));
        const auto &evidence = type == MsgType::CmdAck
            ? std::get<CmdAckPayload>(decoded.body).evidence
            : std::get<CmdQueryRespPayload>(decoded.body).evidence;
        QCOMPARE(evidence.exec_status, ack.exec_status);
        QCOMPARE(evidence.fault_mask, 0x3fu);
        QCOMPARE(evidence.state_summary, ack.evidence.state_summary);
        auto invalid = bytes;
        invalid[maskOffset] = 1u << 6;
        QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        invalid = bytes;
        invalid[statusOffset] = 0xff;
        QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        invalid = bytes;
        ++invalid[lengthOffset]; // 1024 -> 1025, with all text bytes present.
        invalid.push_back('x');
        QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        if (type == MsgType::CmdAck) {
            for (int offset : {9, 13}) {
                invalid = bytes;
                ++invalid[offset];
                QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
            }
            invalid = bytes;
            ++invalid[0];
            QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
            invalid = bytes;
            invalid[8] = static_cast<std::uint8_t>(CommandExecStatus::Executed);
            QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        }
    }

    // Zero both IDs so a mismatch alone cannot explain rejection.
    auto zeroAck = ack;
    zeroAck.cmd_id = zeroAck.evidence.cmd_id = 0;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, zeroAck}).empty());
    auto ackBytes = encodeTypedMessage({MsgType::CmdAck, ack});
    QVERIFY(ackBytes.size() >= statusOffset);
    std::fill_n(ackBytes.begin(), 8, 0);
    std::fill_n(ackBytes.begin() + 17, 8, 0);
    TypedMessage decodedAck;
    QVERIFY(!decodeTypedMessage(MsgType::CmdAck, ackBytes, &decodedAck));

    CmdAckPayload mismatch = ack;
    ++mismatch.applied_device_version;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
    mismatch = ack;
    ++mismatch.applied_global_control_version;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
    mismatch = ack;
    ++mismatch.cmd_id;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
    mismatch = ack;
    mismatch.exec_status = CommandExecStatus::Executed;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
    auto badMask = ack.evidence;
    badMask.fault_mask = 1u << 6;
    auto tooLong = ack.evidence;
    tooLong.state_summary.push_back('x');
    auto badStatus = ack.evidence;
    badStatus.exec_status = static_cast<CommandExecStatus>(0xff);
    for (const auto &invalid : {badMask, tooLong, badStatus}) {
        QVERIFY(!validateCommandEvidence(invalid).ok);
        mismatch.evidence = invalid;
        mismatch.exec_status = invalid.exec_status;
        response.evidence = invalid;
        QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
        QVERIFY(encodeTypedMessage({MsgType::CmdQueryResp, response}).empty());
    }
}

void CommonContractTests::queryResponseEvidenceIds()
{
    constexpr MsgType type = MsgType::CmdQueryResp;
    CmdQueryRespPayload found;
    found.cmd_id = 10;
    found.query_status = CmdQueryStatus::Found;
    found.evidence.cmd_id = 10;
    auto bytes = encodeTypedMessage({type, found});
    TypedMessage decoded;
    QVERIFY(decodeTypedMessage(type, bytes, &decoded));
    const auto &reply = std::get<CmdQueryRespPayload>(decoded.body);
    QCOMPARE(reply.query_status, CmdQueryStatus::Found);
    QCOMPARE(reply.cmd_id, std::uint64_t(10));
    QCOMPARE(reply.evidence.cmd_id, reply.cmd_id);

    found.evidence.cmd_id = 12;
    QVERIFY(encodeTypedMessage({type, found}).empty());
    // Skip cmd_id (8), query_status (1), oldest_retained_cmd_id (8).
    constexpr std::size_t evidenceIdOffset = 8 + 1 + 8;
    QVERIFY(bytes.size() >= evidenceIdOffset + 8);
    QCOMPARE(bytes[evidenceIdOffset], 10u);
    bytes[evidenceIdOffset] = 12;
    QVERIFY(!decodeTypedMessage(type, bytes, &decoded));

    for (const auto status : {CmdQueryStatus::NotFoundInBatch,
                              CmdQueryStatus::EvidenceExpired}) {
        CmdQueryRespPayload empty;
        empty.cmd_id = 10;
        empty.query_status = status;
        empty.oldest_retained_cmd_id = status == CmdQueryStatus::EvidenceExpired ? 11 : 0;
        const auto encoded = encodeTypedMessage({type, empty});
        QVERIFY(decodeTypedMessage(type, encoded, &decoded));
        const auto &result = std::get<CmdQueryRespPayload>(decoded.body);
        QCOMPARE(result.query_status, status);
        QCOMPARE(result.cmd_id, empty.cmd_id);
        QCOMPARE(result.oldest_retained_cmd_id, empty.oldest_retained_cmd_id);
        QCOMPARE(result.evidence.cmd_id, std::uint64_t(0));
        QVERIFY(result.evidence == CommandStateEvidence{});
        QCOMPARE(result.evidence.exec_status, CommandExecStatus::Unknown);
        QCOMPARE(result.evidence.device_state, DeviceState::Offline);
        for (int offset : {0, 8, 17, 25, 42}) {
            auto bad = encoded;
            bad[offset] = offset == 8 ? 0xff : (offset == 0 || offset == 25 ? 0 : 1);
            QVERIFY(!decodeTypedMessage(type, bad, &decoded));
        }
        auto bad = empty;
        bad.evidence.exec_status = CommandExecStatus::Accepted;
        QVERIFY(encodeTypedMessage({type, bad}).empty());
        bad.evidence.exec_status = CommandExecStatus::Executed;
        bad.evidence.cmd_id = empty.cmd_id;
        QVERIFY(encodeTypedMessage({type, bad}).empty());
        bad = empty;
        bad.evidence.device_state = DeviceState::Idle;
        QVERIFY(encodeTypedMessage({type, bad}).empty());
        bad = empty;
        bad.query_status = static_cast<CmdQueryStatus>(3);
        QVERIFY(encodeTypedMessage({type, bad}).empty());
        empty.cmd_id = 0;
        QVERIFY(encodeTypedMessage({type, empty}).empty());
    }
}

void CommonContractTests::payloadBudgets()
{
    const std::array<std::uint8_t, 8> bytes {};
    std::uint16_t value16 = 0;
    std::uint32_t value32 = 0;
    std::uint64_t value64 = 0;
    QVERIFY(!readLe16(bytes, SIZE_MAX, &value16));
    QVERIFY(!readLe32(bytes, SIZE_MAX, &value32));
    QVERIFY(!readLe64(bytes, SIZE_MAX, &value64));
    QVERIFY(!readLe16(bytes, 7, &value16));
    QVERIFY(!readLe32(bytes, 5, &value32));
    QVERIFY(!readLe64(bytes, 1, &value64));
    TypedMessage unknown;
    QVERIFY(!decodeTypedMessage(static_cast<MsgType>(0xff), {}, &unknown));

    for (const auto role : {ChannelRole::Ctrl, ChannelRole::Data}) {
        Frame frame = makeFrame(role, MsgType::HelloReq, 1);
        frame.payload.resize(maxFrameBytes(role) - 48);
        QCOMPARE(encodeFrame(frame).size(), std::size_t(maxFrameBytes(role)));
        frame.payload.push_back(0);
        QVERIFY(encodeFrame(frame).empty());
    }

    // Independent wire-width arithmetic, including per-message fixed fields.
    constexpr std::size_t ctrl = kMaxCtrlFrameBytes - 48;
    constexpr std::size_t data = kMaxDataFrameBytes - 48;
    HeartbeatBatchPayload heartbeats;
    heartbeats.items.resize((ctrl - 36) / 22, HeartbeatItem{1});
    QCOMPARE(encodeTypedMessage({MsgType::HeartbeatBatch, heartbeats}).size(),
             36 + 22 * heartbeats.items.size());
    heartbeats.items.push_back(HeartbeatItem{1});
    QVERIFY(encodeTypedMessage({MsgType::HeartbeatBatch, heartbeats}).empty());
    CmdRequestPayload request;
    request.cmd_id = 1;
    request.device_id = 1;
    request.params.resize(ctrl - 50 + 1);
    QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());

    FreshSnapshotItem item;
    item.heartbeat.device_id = 1;
    item.latest_sample.device_id = 1;
    item.live_start_seq = 1;
    FreshSnapshotPayload snapshot;
    snapshot.chunk.chunk_count = 1;
    snapshot.items.assign((data - 28) / 133, item);
    QCOMPARE(encodeTypedMessage({MsgType::FreshSnapshot, snapshot}).size(),
             28 + 133 * snapshot.items.size());
    snapshot.items.push_back(item);
    QVERIFY(encodeTypedMessage({MsgType::FreshSnapshot, snapshot}).empty());
    TelemetryBatchPayload live;
    live.chunk.chunk_count = 1;
    item.latest_sample.sample_seq = 1;
    live.samples.assign((data - 28) / 103, item.latest_sample);
    BackfillBatchPayload backfill {live.chunk, live.samples};
    const auto expected = 28 + 103 * live.samples.size();
    QCOMPARE(encodeTypedMessage({MsgType::TelemetryBatch, live}).size(), expected);
    QCOMPARE(encodeTypedMessage({MsgType::BackfillBatch, backfill}).size(), expected);
    live.samples.push_back(item.latest_sample);
    backfill.samples.push_back(item.latest_sample);
    QVERIFY(encodeTypedMessage({MsgType::TelemetryBatch, live}).empty());
    QVERIFY(encodeTypedMessage({MsgType::BackfillBatch, backfill}).empty());
}

void CommonContractTests::frameRulesAndLimits()
{
    const Frame valid = makeFrame(
        ChannelRole::Ctrl, MsgType::CmdRequest, 4, {0xaa, 0xbb});
    const std::vector<std::uint8_t> bytes = encodeFrame(valid);
    QVERIFY(!bytes.empty());
    Frame decoded;
    std::size_t consumed = 0;
    QCOMPARE(decodeFrame(bytes, &decoded, &consumed), DecodeError::None);
    QCOMPARE(decoded.payload, valid.payload);

    Frame unknownLow = valid;
    unknownLow.header.flags = 0x0004;
    QVERIFY(encodeFrame(unknownLow).empty());

    Frame optionalHigh = valid;
    optionalHigh.header.flags = 0x8000;
    QVERIFY(!encodeFrame(optionalHigh).empty());

    Frame wrongRole = makeFrame(
        ChannelRole::Data, MsgType::CmdRequest, 5, {});
    QVERIFY(encodeFrame(wrongRole).empty());
    QVERIFY(shouldEmitErrorNack(MsgType::CmdRequest, DecodeError::BadCrc));
    QVERIFY(!shouldEmitErrorNack(MsgType::ErrorNack, DecodeError::BadCrc));
    QVERIFY(!shouldEmitErrorNack(MsgType::CmdRequest,
                                 DecodeError::NeedMoreData));

    std::vector<std::uint8_t> badLength = makeInvalidLengthCandidate();
    QCOMPARE(decodeFrame(badLength, &decoded, &consumed), DecodeError::BadLength);
    QCOMPARE(consumed, std::size_t(1));

    std::vector<std::uint8_t> badVersion = bytes;
    badVersion[4] = 2;
    QCOMPARE(decodeFrame(badVersion, &decoded, &consumed), DecodeError::BadVersion);
    QCOMPARE(consumed, bytes.size());

    std::vector<std::uint8_t> badReserved = bytes;
    badReserved[10] = 1;
    QCOMPARE(decodeFrame(badReserved, &decoded, &consumed),
             DecodeError::InvalidFlagsOrReserved);
    QCOMPARE(consumed, bytes.size());

    std::vector<std::uint8_t> invalidRole = bytes;
    invalidRole[6] = 3;
    QCOMPARE(decodeFrame(invalidRole, &decoded, &consumed),
             DecodeError::ChannelRoleMismatch);
    QCOMPARE(consumed, bytes.size());
    QCOMPARE(maxFrameBytes(static_cast<ChannelRole>(3)), 0u);

    std::vector<std::uint8_t> unknownMessage = bytes;
    unknownMessage[7] = 0xff;
    QCOMPARE(decodeFrame(unknownMessage, &decoded, &consumed),
             DecodeError::UnsupportedMessage);
    QCOMPARE(consumed, bytes.size());

    QCOMPARE(computeMaxSamplesPerFrame(32, 100), std::size_t(2620));
    QVERIFY(computeMaxSamplesPerFrame(0, 0) == 0);
}

void CommonContractTests::frameAndBody()
{
    const auto ctrl = ChannelRole::Ctrl;
    const auto data = ChannelRole::Data;
    auto header = makeFrame(ctrl, MsgType::HelloReq, 1).header;
    TypedMessage hello{MsgType::HelloReq, HelloReqPayload{1}};
    const auto payload = encodeTypedMessage(hello);
    const auto wire = encodeFrame(header, payload);
    QCOMPARE(wire.size(), kFrameHeaderBytes + payload.size() + kFrameTrailerBytes);
    QVERIFY(std::equal(payload.begin(), payload.end(), wire.begin() + kFrameHeaderBytes));
    QVERIFY(!validateFrameAndBody(header, hello, data));
    header.proto_minor = 1;
    QVERIFY(!validateFrameAndBody(header, hello, ctrl));
    QVERIFY(encodeFrame(header, payload).empty());
    auto wrongMinor = wire;
    wrongMinor[5] = 1;
    Frame frame;
    std::size_t consumed = 0;
    QCOMPARE(decodeFrame(wrongMinor, &frame, &consumed), DecodeError::BadVersion);
    header.proto_minor = 0;
    header.channel_gen = 2;
    QVERIFY(!validateFrameAndBody(header, hello, ctrl));
    header.msg_type = MsgType::HelloAck;
    QVERIFY(!validateFrameAndBody(header, {header.msg_type, HelloAckPayload{1}}, ctrl));
    QVERIFY(validateFrameAndBody(header, {header.msg_type, HelloAckPayload{2}}, ctrl));
    header.msg_type = MsgType::CmdQueryReq;
    CmdQueryReqPayload query{1, header.run_batch_id};
    QVERIFY(validateFrameAndBody(header, {header.msg_type, query}, ctrl));
    auto queryBytes = encodeTypedMessage({header.msg_type, query});
    QCOMPARE(queryBytes.size(), std::size_t(8 + 16));
    TypedMessage decodedQuery;
    QVERIFY(decodeTypedMessage(header.msg_type, queryBytes, &decodedQuery));
    const auto &roundTrip = std::get<CmdQueryReqPayload>(decodedQuery.body);
    QCOMPARE(roundTrip.cmd_id, query.cmd_id);
    QCOMPARE(roundTrip.run_batch_id, query.run_batch_id);
    const CmdQueryReqPayload zeroQuery{0, header.run_batch_id};
    QVERIFY(encodeTypedMessage({header.msg_type, zeroQuery}).empty());
    std::fill_n(queryBytes.begin(), 8, 0);
    QVERIFY(!decodeTypedMessage(header.msg_type, queryBytes, &decodedQuery));
    QVERIFY(!validateFrameAndBody(header, {header.msg_type, zeroQuery}, ctrl));
    ++query.run_batch_id[0];
    QVERIFY(encodeFrame(header, encodeTypedMessage({header.msg_type, query})).empty());

    header.channel_role = data;
    header.msg_type = MsgType::TelemetryGapNotice;
    TelemetryGapNoticePayload gap{header.run_batch_id, 1, 3, 5, GapReason::Reconnect, 1};
    QVERIFY(validateFrameAndBody(header, {header.msg_type, gap}, data));
    for (int n = 0; n < 4; ++n) {
        auto bad = gap;
        if (n == 0) ++bad.run_batch_id[0];
        if (n == 1) bad.device_id = 0;
        if (n == 2) bad.missing_seq_to = 2;
        if (n == 3) bad.reason = static_cast<GapReason>(0);
        QVERIFY(!validateFrameAndBody(header, {header.msg_type, bad}, data));
    }
    header.flags = kFlagChunked;
    QVERIFY(!validateFrameAndBody(header, {header.msg_type, gap}, data));
    const ChunkHeader chunks{{2}, 1, 2}; // Independent from run_batch_id.
    for (const auto &message : {TypedMessage{MsgType::FreshSnapshot, FreshSnapshotPayload{chunks}},
                                TypedMessage{MsgType::TelemetryBatch, TelemetryBatchPayload{chunks}},
                                TypedMessage{MsgType::BackfillBatch, BackfillBatchPayload{chunks}}}) {
        header.msg_type = message.type;
        header.flags = kFlagChunked;
        QVERIFY(validateFrameAndBody(header, message, data));
        header.flags = 0;
        QVERIFY(!validateFrameAndBody(header, message, data));
    }

    TypedMessage unchanged{MsgType::CmdQueryReq, query};
    auto extra = payload;
    extra.push_back(0);
    QVERIFY(!decodeTypedMessage(hello.type, extra, &unchanged));
    extra.resize(payload.size() - 1);
    QVERIFY(!decodeTypedMessage(hello.type, extra, &unchanged));
    QCOMPARE(unchanged.type, MsgType::CmdQueryReq);
    QCOMPARE(std::get<CmdQueryReqPayload>(unchanged.body).run_batch_id, query.run_batch_id);
}

void CommonContractTests::onlineStop()
{
    const auto payload = encodeTypedMessage({MsgType::HelloReq, HelloReqPayload{1}});
    const auto first = encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::HelloReq, 1).header, payload);
    const auto last = encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::HelloReq, 2).header, payload);
    auto stream = first;
    const auto bad = makeInvalidLengthCandidate();
    stream.insert(stream.end(), bad.begin(), bad.end());
    stream.insert(stream.end(), last.begin(), last.end());
    FrameDecoder decoder;
    const auto events = decoder.pushOnline(stream);
    QCOMPARE(events.size(), std::size_t(2));
    QCOMPARE(events[0].issue.error, DecodeError::None);
    QCOMPARE(events[0].frame.header.channel_seq, 1ull);
    QCOMPARE(events[1].issue.offset, first.size());
    QCOMPARE(events[1].issue.error, DecodeError::BadLength);
    QVERIFY(events[1].issue.has_message_type);
    QCOMPARE(events[1].issue.received_type, MsgType::TelemetryBatch);
    QVERIFY(events[1].disconnect && decoder.stopped());
    QVERIFY(decoder.pushOnline(last).empty());

    // The same oversized length with an illegal role still has no trusted end.
    decoder.reset();
    stream[first.size() + 6] = 3;
    const auto fatal = decoder.pushOnline(stream);
    QCOMPARE(fatal.size(), std::size_t(2));
    QCOMPARE(fatal[0].issue.error, DecodeError::None);
    QCOMPARE(fatal[0].frame.header.channel_seq, 1ull);
    QCOMPARE(fatal[1].issue.offset, first.size());
    QCOMPARE(fatal[1].issue.error, DecodeError::ChannelRoleMismatch);
    QVERIFY(fatal[1].disconnect && decoder.stopped());
    QVERIFY(decoder.pushOnline({}).empty());
    QVERIFY(decoder.pushOnline(last).empty());

    FrameDecoder offline;
    const auto recovered = offline.push(stream);
    QCOMPARE(recovered.size(), std::size_t(2));
    QCOMPARE(recovered[0].header.channel_seq, 1ull);
    QCOMPARE(recovered[1].header.channel_seq, 2ull);

    // A role error with a trusted length skips just that frame.
    decoder.reset();
    auto bounded = first;
    bounded[6] = 3;
    bounded.insert(bounded.end(), last.begin(), last.end());
    const auto resumed = decoder.pushOnline(bounded);
    QCOMPARE(resumed.size(), std::size_t(2));
    QCOMPARE(resumed[0].issue.error, DecodeError::ChannelRoleMismatch);
    QVERIFY(!resumed[0].disconnect && !decoder.stopped());
    QCOMPARE(resumed[1].issue.error, DecodeError::None);
    QCOMPARE(resumed[1].frame.header.channel_seq, 2ull);

    decoder.reset();
    std::vector<std::uint8_t> noise(100, 0);
    const auto initial = decoder.pushOnline(noise);
    QCOMPARE(initial.size(), std::size_t(1));
    QCOMPARE(initial[0].issue.error, DecodeError::BadMagic);
    QVERIFY(!initial[0].issue.has_message_type);
    auto nack = encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::ErrorNack, 1));
    nack.back() ^= 1;
    noise.insert(noise.end(), nack.begin(), nack.end());
    noise.insert(noise.end(), last.begin(), last.end());
    const auto tail = decoder.pushOnline(noise);
    QCOMPARE(tail.size(), std::size_t(2));
    const auto &issue = tail[0].issue;
    QCOMPARE(issue.error, DecodeError::BadCrc);
    QCOMPARE(issue.offset, 200ull);
    QCOMPARE(issue.received_type, MsgType::ErrorNack);
    QVERIFY(!shouldEmitErrorNack(issue.received_type, issue.error));
    QCOMPARE(tail[1].frame.header.channel_seq, 2ull);
}

void CommonContractTests::streamRecovery()
{
    const std::vector<std::uint8_t> first =
        encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::HeartbeatBatch, 1));
    const std::vector<std::uint8_t> second =
        encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::CmdAck, 2));
    const std::vector<std::uint8_t> third =
        encodeFrame(makeFrame(ChannelRole::Data, MsgType::TelemetryBatch, 3));
    std::vector<std::uint8_t> three = first;
    three.insert(three.end(), second.begin(), second.end());
    three.insert(three.end(), third.begin(), third.end());
    FrameDecoder decoder;
    QCOMPARE(decoder.push(three).size(), std::size_t(3));

    decoder.reset();
    std::vector<Frame> oneByteFrames;
    for (const std::uint8_t byte : three) {
        const std::vector<std::uint8_t> part = {byte};
        const std::vector<Frame> frames = decoder.push(part);
        oneByteFrames.insert(oneByteFrames.end(), frames.begin(), frames.end());
    }
    QCOMPARE(oneByteFrames.size(), std::size_t(3));

    decoder.reset();
    std::vector<std::uint8_t> badMagic = {0x00, 0x99};
    badMagic.insert(badMagic.end(), first.begin(), first.end());
    QCOMPARE(decoder.push(badMagic).size(), std::size_t(1));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadMagic;
                        }));

    decoder.reset();
    std::vector<std::uint8_t> badCrc = first;
    badCrc[20] ^= 0x55;
    badCrc.insert(badCrc.end(), second.begin(), second.end());
    const std::vector<Frame> recovered = decoder.push(badCrc);
    QCOMPARE(recovered.size(), std::size_t(1));
    QCOMPARE(recovered.front().header.channel_seq, std::uint64_t(2));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadCrc;
                        }));

    decoder.reset();
    std::vector<std::uint8_t> badSemantic = first;
    badSemantic[4] = 2;
    badSemantic.insert(badSemantic.end(), second.begin(), second.end());
    const std::vector<Frame> afterSemanticError = decoder.push(badSemantic);
    QCOMPARE(afterSemanticError.size(), std::size_t(1));
    QCOMPARE(afterSemanticError.front().header.channel_seq, std::uint64_t(2));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadVersion;
                        }));

    decoder.reset();
    Frame overlapSource = makeFrame(ChannelRole::Data,
                                    MsgType::TelemetryBatch, 3);
    overlapSource.header.run_batch_id[12] = 0xff;
    overlapSource.header.run_batch_id[13] = 0xff;
    overlapSource.header.run_batch_id[14] = 0xff;
    overlapSource.header.run_batch_id[15] = 0xff;
    const std::vector<std::uint8_t> overlapFrame = encodeFrame(overlapSource);
    std::vector<std::uint8_t> badLength = makeInvalidLengthCandidate();
    badLength.resize(8);
    badLength.insert(badLength.end(), overlapFrame.begin(), overlapFrame.end());
    const std::vector<Frame> afterBadLength = decoder.push(badLength);
    QCOMPARE(afterBadLength.size(), std::size_t(1));
    QCOMPARE(afterBadLength.front().header.channel_seq, std::uint64_t(3));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadLength;
                        }));
}

void CommonContractTests::inputBoundaries()
{
    FieldStateSet fields{0x55555555};
    for (auto index : {TelemetryFieldIndex::Count, static_cast<TelemetryFieldIndex>(255)}) {
        QCOMPARE(fields.get(index), FieldStatus::Invalid);
        QVERIFY(!fields.set(index, FieldStatus::Valid));
    }
    QVERIFY(!fields.set(TelemetryFieldIndex::JobId, static_cast<FieldStatus>(4)));
    QCOMPARE(fields.bits, 0x55555555u);

    HeartbeatBatchPayload heartbeat;
    heartbeat.items.push_back({1});
    auto bytes = encodeTypedMessage({MsgType::HeartbeatBatch, heartbeat});
    QCOMPARE(bytes.size(), kHeartbeatBatchFixedBytes + kHeartbeatItemWireBytes);
    TypedMessage decoded;
    bytes.back() = 2;
    QVERIFY(!decodeTypedMessage(MsgType::HeartbeatBatch, bytes, &decoded));
    bytes.back() = 1;
    bytes[kHeartbeatBatchFixedBytes + 4] = 255;
    QVERIFY(!decodeTypedMessage(MsgType::HeartbeatBatch, bytes, &decoded));
    heartbeat.items[0].device_id = 0;
    QVERIFY(encodeTypedMessage({MsgType::HeartbeatBatch, heartbeat}).empty());

    FreshSnapshotItem item;
    item.heartbeat.device_id = item.latest_sample.device_id = 1;
    item.live_start_seq = 1;
    QVERIFY(validateTelemetrySample(item.latest_sample).ok);
    QVERIFY(validateFreshSnapshotItem(item).ok);
    ChunkHeader chunk{{1}, 0, 1};
    auto cold = encodeTypedMessage({MsgType::FreshSnapshot, FreshSnapshotPayload{chunk, {item}}});
    QVERIFY(decodeTypedMessage(MsgType::FreshSnapshot, cold, &decoded));
    QVERIFY(std::get<FreshSnapshotPayload>(decoded.body).items.at(0) == item);
    cold.back() = 1;
    QVERIFY(!decodeTypedMessage(MsgType::FreshSnapshot, cold, &decoded));
    TelemetryBatchPayload live{chunk, {item.latest_sample}};
    BackfillBatchPayload history{chunk, live.samples};
    QVERIFY(encodeTypedMessage({MsgType::TelemetryBatch, live}).empty());
    QVERIFY(encodeTypedMessage({MsgType::BackfillBatch, history}).empty());
    live.samples[0].sample_seq = 1;
    auto wire = encodeTypedMessage({MsgType::TelemetryBatch, live});
    QCOMPARE(wire.size(), kChunkBatchFixedBytes + kTelemetrySampleWireBytes);
    wire[kChunkBatchFixedBytes + 4] = 0;
    for (auto type : {MsgType::TelemetryBatch, MsgType::BackfillBatch}) {
        QVERIFY(!decodeTypedMessage(type, wire, &decoded));
    }
    item.heartbeat.last_sample_seq = 1;
    QVERIFY(!validateFreshSnapshotItem(item).ok);
    item.latest_sample.sample_seq = 1;
    QVERIFY(!validateFreshSnapshotItem(item).ok);
    item.heartbeat.last_sample_seq = item.latest_sample.sample_seq = UINT64_MAX;
    item.live_start_seq = 0;
    QVERIFY(!validateFreshSnapshotItem(item).ok);
    auto copy = live.samples[0];
    copy.recv_real_utc_ms = 500;
    QVERIFY(samplesHaveSameSourceFacts(live.samples[0], copy));
    ++copy.device_version;
    QVERIFY(!samplesHaveSameSourceFacts(live.samples[0], copy));
    copy.device_state = static_cast<DeviceState>(255);
    QVERIFY(!validateTelemetrySample(copy).ok);
}

void CommonContractTests::fieldRangesAndFilament()
{
    FieldStateSet fields;
    fields.set(TelemetryFieldIndex::HotendTemperature, FieldStatus::Missing);
    fields.set(TelemetryFieldIndex::Progress, FieldStatus::Valid);
    fields.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
    fields.set(TelemetryFieldIndex::DeviceState, FieldStatus::Valid);
    fields.set(TelemetryFieldIndex::FaultMask, FieldStatus::Valid);
    QCOMPARE(fields.get(TelemetryFieldIndex::HotendTemperature),
             FieldStatus::Missing);
    QCOMPARE(fields.get(TelemetryFieldIndex::Progress), FieldStatus::Valid);
    QCOMPARE(fields.get(TelemetryFieldIndex::JobId), FieldStatus::NotApplicable);
    QCOMPARE(static_cast<unsigned>(TelemetryFieldIndex::Count), 15u);
    for (std::uint8_t raw = 0;
         raw < static_cast<std::uint8_t>(TelemetryFieldIndex::Count); ++raw) {
        const TelemetryFieldIndex index = static_cast<TelemetryFieldIndex>(raw);
        const FieldStatus status = static_cast<FieldStatus>(raw % 4);
        fields.set(index, status);
        QCOMPARE(fields.get(index), status);
    }

    TelemetrySample sample;
    sample.device_id = 1;
    sample.hotend_temperature_centi_c = 10000;
    sample.material_flow_mg_per_min = 100000;
    sample.fault_mask = kValidFaultMask;
    sample.fan_speed_centi_pct = 0;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.fan_speed_centi_pct = 10000;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.fan_speed_centi_pct = 10001;
    QVERIFY(!validateTelemetrySample(sample).ok);
    sample.fan_speed_centi_pct = 0;
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    sample.job_id = 99;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.job_id = 100;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.job_id = 0;
    QVERIFY(!validateTelemetrySample(sample).ok);
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Missing);
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
    sample.fault_mask = kValidFaultMask | (1u << 6);
    QVERIFY(!validateTelemetrySample(sample).ok);
    sample.fault_mask = kValidFaultMask;
    sample.material_flow_mg_per_min = 100001;
    QVERIFY(!validateTelemetrySample(sample).ok);

    const std::uint32_t allRequiredFaults =
        faultMask(FaultBit::HotendOverTemperature)
        | faultMask(FaultBit::BedOverTemperature)
        | faultMask(FaultBit::NozzleClog)
        | faultMask(FaultBit::FilamentRunout)
        | faultMask(FaultBit::HeaterFailure)
        | faultMask(FaultBit::MotorStall);
    QCOMPARE(allRequiredFaults, kValidFaultMask);

    HeartbeatBatchPayload invalidHeartbeat;
    invalidHeartbeat.items.push_back({1, DeviceState::Fault, 1, 1,
                                      1u << 6, true});
    QVERIFY(encodeTypedMessage(
                {MsgType::HeartbeatBatch, invalidHeartbeat})
            .empty());

    FilamentDeductionAccumulator accumulator;
    BatchId batch {};
    std::uint64_t emitted = 0;
    for (int step = 0; step < 120; ++step) {
        emitted += accumulator.addSample(batch, 5000, 500);
    }
    QCOMPARE(emitted, std::uint64_t(5000));
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(5000));
    BatchId nextBatch {};
    nextBatch[0] = 1;
    QCOMPARE(accumulator.addSample(nextBatch, 5000, 500), 41u);
}

void CommonContractTests::filamentCheckedSteps()
{
    FilamentDeductionAccumulator accumulator;
    const BatchId batch {1};
    const BatchId other {2};
    const auto first = accumulator.addSampleChecked(batch, 5000, 500);
    QVERIFY(first.ok);
    QCOMPARE(first.emitted_mg, 41u);
    const auto badFlow = accumulator.addSampleChecked(other, 100001, 500);
    const auto badTime = accumulator.addSampleChecked(other, 5000, 3000000000u);
    QVERIFY(!badFlow.ok && !badTime.ok);
    QCOMPARE(badFlow.emitted_mg, 0u);
    QCOMPARE(badTime.emitted_mg, 0u);
    QVERIFY(!accumulator.addSampleChecked(batch, 1, 3600001).ok);
    QCOMPARE(accumulator.addSample(other, UINT32_MAX, UINT32_MAX), 0u);
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(41));
    QCOMPARE(accumulator.fractionalMicroMg(), std::uint64_t(666));

    // The exact 40000/60000 mg residue must survive every rejected step.
    const auto below = accumulator.addSampleChecked(batch, 1, 19999);
    QVERIFY(below.ok);
    QCOMPARE(below.emitted_mg, 0u);
    QCOMPARE(accumulator.addSample(batch, 1, 1), 1u);
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(42));
    // Step 716 takes the same batch's cumulative total past UINT32_MAX.
    for (int step = 1; step <= 716; ++step) {
        const auto upper = accumulator.addSampleChecked(other, 100000, 3600000);
        QVERIFY(upper.ok);
        QCOMPARE(upper.emitted_mg, 6000000u);
        QCOMPARE(accumulator.totalEmittedMg(), step * 6000000ull);
    }
    QCOMPARE(accumulator.totalEmittedMg(), 4296000000ull);
    QCOMPARE(accumulator.fractionalMicroMg(), std::uint64_t(0));
    const auto next = accumulator.addSampleChecked(BatchId{3}, 5000, 500);
    QVERIFY(next.ok);
    QCOMPARE(next.emitted_mg, 41u);
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(41));
    QCOMPARE(accumulator.fractionalMicroMg(), std::uint64_t(666));
}

void CommonContractTests::reassemblyGenerations()
{
    const BatchId batch{9}, other{10};
    SampleBatchReassembler samples;
    TelemetrySample sample;
    sample.device_id = 7;
    sample.sample_seq = 1;
    TelemetryBatchPayload live{{{1}, 0, 2}, {sample}};
    QVERIFY(samples.accept(batch, 3, live).rejected);
    QVERIFY(!samples.confirmDataGeneration(batch, 0));
    QVERIFY(samples.confirmDataGeneration(batch, 3));
    for (std::uint32_t index : {1u, 0u}) {
        live.chunk.chunk_index = index;
        live.samples[0].sample_seq = 11 + index;
        BackfillBatchPayload history{live.chunk, {sample}};
        history.samples[0].sample_seq = 1 + index;
        for (const auto &message : {TypedMessage{MsgType::TelemetryBatch, live},
                                    TypedMessage{MsgType::BackfillBatch, history}}) {
            auto header = makeFrame(ChannelRole::Data, message.type, index + 1).header;
            header.channel_gen = 3;
            header.flags = kFlagChunked;
            const auto wire = encodeFrame(header, encodeTypedMessage(message));
            Frame frame;
            std::size_t consumed = 0;
            QCOMPARE(decodeFrame(wire, &frame, &consumed), DecodeError::None);
            TypedMessage decoded;
            QVERIFY(decodeTypedMessage(frame.header.msg_type, frame.payload, &decoded));
            QVERIFY(validateFrameAndBody(frame.header, decoded, ChannelRole::Data));
            const bool isLive = decoded.type == MsgType::TelemetryBatch;
            auto result = isLive
                ? samples.accept(batch, 3, std::get<TelemetryBatchPayload>(decoded.body))
                : samples.accept(batch, 3, std::get<BackfillBatchPayload>(decoded.body));
            QVERIFY(result.accepted);
            QCOMPARE(result.type, message.type);
            QCOMPARE(result.complete, index == 0);
            if (index == 1) {
                QVERIFY(result.samples.empty());
            } else {
                QCOMPARE(result.samples.size(), std::size_t(2));
                QCOMPARE(result.samples[0].sample_seq, isLive ? 11ull : 1ull);
                QCOMPARE(result.samples[1].sample_seq, isLive ? 12ull : 2ull);
            }
        }
        if (index == 1) {
            QVERIFY(samples.confirmDataGeneration(batch, 3));
            QVERIFY(samples.accept(batch, 3, live).duplicate);
            auto bad = live;
            ++bad.samples[0].device_version;
            QVERIFY(samples.accept(batch, 3, bad).rejected);
            ++bad.chunk.chunk_count;
            QVERIFY(samples.accept(batch, 3, bad).rejected);
            QVERIFY(samples.accept(batch, 4, live).rejected);
            QVERIFY(samples.accept(other, 3, live).rejected);
            QCOMPARE(samples.pendingCount(), std::size_t(2));
        }
    }
    QCOMPARE(samples.pendingCount(), std::size_t(0));
    QVERIFY(samples.accept(batch, 3, live).accepted);
    QVERIFY(samples.confirmDataGeneration(batch, 4));
    QCOMPARE(samples.pendingCount(), std::size_t(0));
    QVERIFY(!samples.confirmDataGeneration(batch, 3));
    QVERIFY(!samples.confirmDataGeneration(other, 5));
    QVERIFY(samples.accept(batch, 3, live).rejected);
    samples.resetForBatch(other);
    QVERIFY(!samples.confirmDataGeneration(batch, 5));
    QVERIFY(samples.confirmDataGeneration(other, 1));
    QVERIFY(samples.accept(other, 1, live).accepted);
}

void CommonContractTests::snapshotCutover()
{
    const BatchId batch{9}, other{10};
    FreshSnapshotReassembler snapshots;
    FreshSnapshotItem first;
    first.heartbeat.device_id = first.latest_sample.device_id = 1;
    first.live_start_seq = 1;
    auto second = first;
    second.heartbeat.device_id = second.latest_sample.device_id = 2;
    second.heartbeat.last_sample_seq = second.latest_sample.sample_seq = 8;
    second.live_start_seq = 9;
    FreshSnapshotPayload head{{{3}, 0, 2}, {first}};
    FreshSnapshotPayload tail{{{3}, 1, 2}, {second}};
    QVERIFY(snapshots.accept(batch, 3, tail).rejected);
    QVERIFY(snapshots.confirmDataGeneration(batch, 3));
    const auto partial = snapshots.accept(batch, 3, tail);
    QVERIFY(partial.accepted && !partial.complete && partial.snapshot.items.empty());
    QVERIFY(snapshots.confirmDataGeneration(batch, 3));
    QVERIFY(snapshots.accept(batch, 3, tail).duplicate);
    auto conflict = tail;
    conflict.items = {first};
    QVERIFY(snapshots.accept(batch, 3, conflict).rejected);
    conflict = head;
    conflict.items = {second};
    QVERIFY(snapshots.accept(batch, 3, conflict).rejected);
    conflict.items = {first, first};
    QVERIFY(snapshots.accept(batch, 3, conflict).rejected);
    QVERIFY(snapshots.accept(batch, 4, head).rejected);
    QVERIFY(!snapshots.ready());
    const auto complete = snapshots.accept(batch, 3, head);
    QVERIFY(complete.complete && snapshots.ready());
    QCOMPARE(complete.snapshot.items.size(), std::size_t(2));
    QVERIFY(complete.snapshot.items[0] == first && complete.snapshot.items[1] == second);
    QVERIFY(snapshots.confirmDataGeneration(batch, 4));
    QVERIFY(!snapshots.ready());
    QVERIFY(!snapshots.confirmDataGeneration(batch, 3));
    QVERIFY(snapshots.accept(batch, 3, head).rejected);
    QVERIFY(snapshots.accept(batch, 4, head).accepted);
    QVERIFY(snapshots.accept(batch, 4, tail).complete);
    QVERIFY(snapshots.accept(batch, 4, head).accepted);
    QVERIFY(snapshots.confirmDataGeneration(batch, 5));
    QCOMPARE(snapshots.pendingCount(), std::size_t(0));
    QVERIFY(!snapshots.accept(batch, 5, tail).complete);
    snapshots.resetForBatch(other);
    QVERIFY(!snapshots.ready());
    QVERIFY(!snapshots.confirmDataGeneration(batch, 6));
    QVERIFY(snapshots.confirmDataGeneration(other, 1));
    QVERIFY(!snapshots.accept(other, 1, head).complete);
}

void CommonContractTests::reassemblyLimits()
{
    const BatchId batch{1};
    SampleBatchReassembler samples;
    FreshSnapshotReassembler snapshots;
    QVERIFY(samples.confirmDataGeneration(batch, 2));
    QVERIFY(snapshots.confirmDataGeneration(batch, 2));
    TelemetrySample sample;
    sample.device_id = 1;
    sample.sample_seq = 1;
    FreshSnapshotItem item;
    item.latest_sample = sample;
    item.heartbeat.device_id = 1;
    item.heartbeat.last_sample_seq = 1;
    item.live_start_seq = 2;
    TelemetryBatchPayload live{{{}, 0, 2}, {sample}};
    FreshSnapshotPayload snapshot{live.chunk, {item}};
    for (const auto &header : {ChunkHeader{}, ChunkHeader{{}, 2, 2},
                               ChunkHeader{{}, 0, kCandidateMaxChunkCount + 1}}) {
        live.chunk = snapshot.chunk = header;
        QVERIFY(samples.accept(batch, 2, live).rejected);
        QVERIFY(snapshots.accept(batch, 2, snapshot).rejected);
    }
    live.chunk = snapshot.chunk = {{}, 0, kCandidateMaxChunkCount};
    for (std::size_t i = 0; i < kCandidateMaxPendingChunkSets; ++i) {
        live.chunk.chunk_set_id[0] = snapshot.chunk.chunk_set_id[0] = static_cast<std::uint8_t>(i);
        QVERIFY(samples.accept(batch, 2, live).accepted);
        QVERIFY(snapshots.accept(batch, 2, snapshot).accepted);
    }
    live.chunk.chunk_set_id[0] = snapshot.chunk.chunk_set_id[0] = 99;
    QVERIFY(samples.accept(batch, 2, live).rejected);
    QVERIFY(snapshots.accept(batch, 2, snapshot).rejected);
    QCOMPARE(samples.pendingCount(), kCandidateMaxPendingChunkSets);
    QCOMPARE(snapshots.pendingCount(), kCandidateMaxPendingChunkSets);
    samples.expireAll();
    snapshots.expireAll();

    live.samples.assign(computeMaxSamplesPerFrame(28, 103) + 1, sample);
    QVERIFY(samples.accept(batch, 2, live).rejected);
    snapshot.items.assign(computeMaxSamplesPerFrame(28, 133) + 1, item);
    QVERIFY(snapshots.accept(batch, 2, snapshot).rejected);
    live.samples.assign(1024, sample);
    for (std::size_t i = 0; i < kCandidateMaxPendingSamples / 1024; ++i) {
        live.chunk.chunk_index = static_cast<std::uint32_t>(i);
        QVERIFY(samples.accept(batch, 2, live).accepted);
    }
    snapshot.items.resize(1024);
    for (std::size_t i = 0; i < kCandidateMaxSnapshotItems / 1024; ++i) {
        snapshot.chunk.chunk_index = static_cast<std::uint32_t>(i);
        for (std::uint32_t n = 0; n < snapshot.items.size(); ++n) {
            auto &entry = snapshot.items[n];
            entry.heartbeat.device_id = entry.latest_sample.device_id = i * 1024 + n + 1;
        }
        QVERIFY(snapshots.accept(batch, 2, snapshot).accepted);
    }
    QVERIFY(samples.accept(batch, 2, live).duplicate);
    QVERIFY(snapshots.accept(batch, 2, snapshot).duplicate);
    live.chunk = snapshot.chunk = {{100}, 0, 2};
    QVERIFY(samples.accept(batch, 2, live).rejected);
    QVERIFY(snapshots.accept(batch, 2, snapshot).rejected);
    QCOMPARE(samples.pendingCount(), std::size_t(1));
    QCOMPARE(snapshots.pendingCount(), std::size_t(1));
    QVERIFY(samples.confirmDataGeneration(batch, 3));
    QVERIFY(snapshots.confirmDataGeneration(batch, 3));
    QVERIFY(samples.accept(batch, 3, live).accepted);
    QVERIFY(snapshots.accept(batch, 3, snapshot).accepted);
}

void CommonContractTests::commandEvidenceHistory()
{
    BatchId batch {};
    CmdRequestPayload request;
    request.cmd_id = 1;
    request.params = {7};
    CommandStateEvidence evidence;
    evidence.cmd_id = 1;
    evidence.state_summary = "inserted";
    CommandEvidenceStore store(1);
    const auto &digest = request.param_digest;
    QCOMPARE(store.evaluateRequest(batch, 0, digest).action, RequestAction::Conflict);
    QCOMPARE(store.evaluateRequest(batch, 1, digest).action, RequestAction::Execute);
    evidence.exec_status = CommandExecStatus::Accepted;
    QCOMPARE(store.put(batch, request, evidence), EvidencePutStatus::Conflict);
    evidence.exec_status = CommandExecStatus::Executed;
    QCOMPARE(store.put(batch, {}, {}), EvidencePutStatus::Conflict);
    QCOMPARE(store.size(), std::size_t(0));
    QCOMPARE(store.put(batch, request, evidence), EvidencePutStatus::Inserted);
    const auto replay = store.evaluateRequest(batch, 1, digest);
    QCOMPARE(replay.action, RequestAction::Replay);
    QVERIFY(replay.evidence == evidence);
    auto different = digest;
    ++different[0];
    QCOMPARE(store.evaluateRequest(batch, 1, different).action, RequestAction::Conflict);
    QCOMPARE(store.put(batch, request, evidence), EvidencePutStatus::DuplicateSame);
    CommandStateEvidence dirty = evidence;
    dirty.fault_mask = 1u << 6;
    QCOMPARE(store.put(batch, request, dirty), EvidencePutStatus::Conflict);
    CmdRequestPayload conflict = request;
    conflict.params = {8};
    QCOMPARE(store.put(batch, conflict, evidence), EvidencePutStatus::Conflict);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::Found);
    CmdRequestPayload next = request;
    next.cmd_id = 5;
    next.params = {5};
    QCOMPARE(store.put(batch, next, evidence), EvidencePutStatus::Conflict);
    dirty.cmd_id = 5;
    QCOMPARE(store.put(batch, next, dirty), EvidencePutStatus::Conflict);
    QCOMPARE(store.query(batch, 5).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::Found);
    CommandStateEvidence nextEvidence = evidence;
    nextEvidence.cmd_id = 5;
    QCOMPARE(store.put(batch, next, nextEvidence), EvidencePutStatus::Inserted);
    QCOMPARE(store.query(batch, 0).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 5000).status, CmdQueryStatus::NotFoundInBatch);
    CmdRequestPayload latest = next;
    latest.cmd_id = 10;
    latest.params = {10};
    CommandStateEvidence latestEvidence = evidence;
    latestEvidence.cmd_id = 10;
    latestEvidence.state_summary = "cancelled";
    QCOMPARE(store.put(batch, latest, latestEvidence), EvidencePutStatus::Inserted);
    QCOMPARE(store.evaluateRequest(batch, 5, digest).action, RequestAction::ExpiredOrOutOfOrder);
    QCOMPARE(store.evaluateRequest(batch, 7, digest).action, RequestAction::ExpiredOrOutOfOrder);
    QCOMPARE(store.evaluateRequest(batch, 11, digest).action, RequestAction::Execute);
    QCOMPARE(store.evaluateRequest(BatchId{2}, 1, digest).action, RequestAction::Execute);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 1).oldest_retained_cmd_id, std::uint64_t(10));
    QCOMPARE(store.query(batch, 3).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 5).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 7).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 5000).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 10).evidence.state_summary,
             std::string("cancelled"));
    CommandEvidenceStore evolutionStore(4);
    CmdRequestPayload insertTask = request;
    insertTask.cmd_id = 10;
    insertTask.cmd_type = CommandType::InsertJob;
    insertTask.device_id = 7;
    CommandStateEvidence insertEvidence = evidence;
    insertEvidence.cmd_id = 10;
    insertEvidence.exec_status = CommandExecStatus::Executed;
    insertEvidence.applied_device_version = 10;
    insertEvidence.applied_global_control_version = 25;
    insertEvidence.state_summary = "v10 inserted";
    QCOMPARE(evolutionStore.put(batch, insertTask, insertEvidence),
             EvidencePutStatus::Inserted);
    CmdRequestPayload cancelTask = insertTask;
    cancelTask.cmd_id = 11;
    cancelTask.cmd_type = CommandType::CancelJob;
    CommandStateEvidence cancelEvidence = insertEvidence;
    cancelEvidence.cmd_id = 11;
    cancelEvidence.applied_device_version = 11;
    cancelEvidence.state_summary = "v11 cancelled";
    QCOMPARE(evolutionStore.put(batch, cancelTask, cancelEvidence),
             EvidencePutStatus::Inserted);
    cancelTask.cmd_id = 12;
    cancelEvidence.cmd_id = 12;
    cancelEvidence.exec_status = CommandExecStatus::RejectedConflict;
    cancelEvidence.state_summary = "already cancelled";
    QCOMPARE(evolutionStore.put(batch, cancelTask, cancelEvidence),
             EvidencePutStatus::Inserted);
    const CommandQueryResult inserted = evolutionStore.query(batch, 10);
    QCOMPARE(inserted.status, CmdQueryStatus::Found);
    QCOMPARE(inserted.evidence.cmd_id, std::uint64_t(10));
    QCOMPARE(inserted.evidence.exec_status, CommandExecStatus::Executed);
    QCOMPARE(inserted.evidence.applied_device_version, 10u);
    QCOMPARE(inserted.evidence.applied_global_control_version, 25u);
    QCOMPARE(inserted.evidence.state_summary, std::string("v10 inserted"));
    const CommandStateEvidence cancelled = evolutionStore.query(batch, 11).evidence;
    QCOMPARE(cancelled.exec_status, CommandExecStatus::Executed);
    QCOMPARE(cancelled.applied_device_version, 11u);
    QCOMPARE(cancelled.applied_global_control_version, 25u);
    const CommandStateEvidence rejected = evolutionStore.query(batch, 12).evidence;
    QCOMPARE(rejected.exec_status, CommandExecStatus::RejectedConflict);
    QCOMPARE(rejected.applied_device_version, 11u);
    QCOMPARE(rejected.applied_global_control_version, 25u);
    BatchId otherBatch {};
    otherBatch[0] = 1;
    QCOMPARE(store.query(otherBatch, 10).status, CmdQueryStatus::NotFoundInBatch);
    CmdRequestPayload otherRequest = request;
    otherRequest.cmd_id = 1;
    QCOMPARE(store.put(otherBatch, otherRequest, evidence),
             EvidencePutStatus::Inserted);
    QCOMPARE(store.query(otherBatch, 1).status, CmdQueryStatus::Found);
}

void CommonContractTests::contractStateMachines()
{
    BatchId batch {};
    ChannelSessionTracker tracker;
    const BatchId other{7};
    const auto invalid = static_cast<ChannelRole>(3);
    QVERIFY(!tracker.accept(ChannelRole::Ctrl, batch, 1, 1).accepted);
    QVERIFY(!tracker.confirmHandshake(invalid, batch, 1));
    QVERIFY(!tracker.confirmHandshake(ChannelRole::Ctrl, batch, 0));
    QVERIFY(tracker.confirmHandshake(ChannelRole::Ctrl, batch, 1));
    QVERIFY(!tracker.confirmHandshake(ChannelRole::Data, other, 9));
    QVERIFY(tracker.confirmHandshake(ChannelRole::Data, batch, 9));
    SessionDecision session = tracker.accept(ChannelRole::Ctrl, batch, 1, 1);
    QVERIFY(session.accepted);
    QVERIFY(tracker.confirmHandshake(ChannelRole::Ctrl, batch, 1));
    QVERIFY(!tracker.accept(ChannelRole::Ctrl, batch, 1, 1).accepted);
    QVERIFY(!tracker.accept(ChannelRole::Ctrl, batch, UINT32_MAX, 10).accepted);
    QVERIFY(!tracker.accept(invalid, batch, 9, 20).accepted);
    QVERIFY(!tracker.accept(ChannelRole::Ctrl, other, 1, 8).accepted);
    session = tracker.accept(ChannelRole::Ctrl, batch, 1, 4);
    QVERIFY(session.accepted);
    QVERIFY(session.sequenceGap);
    QCOMPARE(session.missingFrom, std::uint64_t(2));
    QCOMPARE(session.missingTo, std::uint64_t(3));
    session = tracker.accept(ChannelRole::Data, batch, 9, 1);
    QVERIFY(session.accepted);
    session = tracker.accept(ChannelRole::Ctrl, batch, 0, 5);
    QVERIFY(session.oldGeneration);
    QCOMPARE(tracker.currentGeneration(ChannelRole::Data), 9u);

    tracker.markDisconnected(ChannelRole::Data);
    QVERIFY(!tracker.accept(ChannelRole::Data, batch, 9, 2).accepted);
    QVERIFY(!tracker.confirmHandshake(ChannelRole::Data, batch, 8));
    QVERIFY(!tracker.confirmHandshake(ChannelRole::Data, batch, 9));
    QVERIFY(tracker.confirmHandshake(ChannelRole::Data, batch, 10));
    QVERIFY(!tracker.markDisconnected(ChannelRole::Data, batch, 9));
    QVERIFY(!tracker.markDisconnected(ChannelRole::Data, other, 10));
    QVERIFY(!tracker.accept(ChannelRole::Data, batch, 9, 2).accepted);
    QVERIFY(tracker.accept(ChannelRole::Data, batch, 10, 0).accepted);
    QVERIFY(tracker.accept(ChannelRole::Ctrl, batch, 1, 5).accepted);
    tracker.resetForNewBatch();
    QVERIFY(!tracker.initialized(ChannelRole::Data));
    batch = other;
    QVERIFY(tracker.confirmHandshake(ChannelRole::Ctrl, batch, 1));
    session = tracker.accept(ChannelRole::Ctrl, batch, 1, UINT64_MAX);
    QVERIFY(session.accepted);
    session = tracker.accept(ChannelRole::Ctrl, batch, 1, 0);
    QVERIFY(session.accepted);
    QVERIFY(session.sequenceWrapped);

    TelemetryQueueGuard queue(10, 100);
    TelemetryQueueItem queueItem;
    queueItem.batch_id = batch;
    queueItem.device_id = 4;
    queueItem.missing_seq_from = 1;
    queueItem.missing_seq_to = 2;
    queueItem.bytes = 8;
    QueueAdmission data = queue.admit(ChannelRole::Data, queueItem, 0);
    QVERIFY(data.accepted);
    TelemetryQueueItem secondQueueItem = queueItem;
    secondQueueItem.bytes = 1;
    secondQueueItem.missing_seq_from = 3;
    secondQueueItem.missing_seq_to = 3;
    data = queue.admit(ChannelRole::Data, secondQueueItem, 99);
    QVERIFY(data.accepted);
    QVERIFY(!data.shouldEmitGapNotice);
    data = queue.admit(ChannelRole::Data, secondQueueItem, 100);
    QVERIFY(data.accepted);
    QVERIFY(data.shouldEmitGapNotice);
    QCOMPARE(data.gapNotices.size(), std::size_t(1));
    QCOMPARE(data.gapNotices.front().dropped_count, 1u);

    TelemetryQueueGuard byteQueue(10, 1000);
    TelemetryQueueItem byteItem = queueItem;
    byteItem.bytes = 7;
    QVERIFY(byteQueue.admit(ChannelRole::Data, byteItem, 0).accepted);
    byteItem.missing_seq_from = 9;
    byteItem.missing_seq_to = 10;
    byteItem.bytes = 4;
    const QueueAdmission byteAdmission =
        byteQueue.admit(ChannelRole::Data, byteItem, 1);
    QVERIFY(byteAdmission.accepted);
    QVERIFY(byteAdmission.shouldEmitGapNotice);

    TelemetryQueueGuard mergeQueue(10, 10);
    TelemetryQueueItem mergeItem = queueItem;
    mergeItem.bytes = 2;
    QVERIFY(mergeQueue.admit(ChannelRole::Data, mergeItem, 0).accepted);
    mergeItem.missing_seq_from = 3;
    mergeItem.missing_seq_to = 5;
    QVERIFY(mergeQueue.admit(ChannelRole::Data, mergeItem, 0).accepted);
    const QueueAdmission merged = mergeQueue.admit(
        ChannelRole::Data, TelemetryQueueItem{batch, 4, 6, 6, 1}, 10);
    QVERIFY(merged.accepted);
    QCOMPARE(merged.gapNotices.size(), std::size_t(1));
    QCOMPARE(merged.gapNotices.front().dropped_count, 2u);
    QCOMPARE(merged.gapNotices.front().missing_seq_from, std::uint64_t(1));
    QCOMPARE(merged.gapNotices.front().missing_seq_to, std::uint64_t(5));

    TelemetryQueueGuard controlQueue(10, 100);
    const QueueAdmission control = controlQueue.admit(
        ChannelRole::Ctrl, std::uint64_t(10), 0);
    QVERIFY(control.accepted);
    QVERIFY(control.controlPriority);
    QVERIFY(!controlQueue.admit(ChannelRole::Ctrl, std::uint64_t(1), 0).accepted);
    controlQueue.releaseControl(10);
    QVERIFY(controlQueue.admit(ChannelRole::Ctrl, std::uint64_t(1), 0).accepted);
    queueItem.bytes = 10;
    QVERIFY(controlQueue.admit(ChannelRole::Data, queueItem, 0).accepted);
}

void CommonContractTests::exactQueueGaps()
{
    const auto data = ChannelRole::Data;
    const BatchId batch{1};
    TelemetryQueueGuard queue(12, 100);
    QVERIFY(!queue.admit(data, std::uint64_t(1), 0).accepted); // Cannot identify a DATA gap.
    QVERIFY(!queue.admit(data, {batch, 1, 1, 1, 0}, 0).accepted);
    QVERIFY(!queue.admit(data, {batch, 1, 4, 3, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, 5, 7, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, 1, 2, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, 6, 8, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, 4, 4, 1, GapReason::Reconnect}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, UINT64_MAX, UINT64_MAX, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, UINT64_MAX - 1, UINT64_MAX, 1,
                               GapReason::QueueLimit, UINT32_MAX}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 2, 1, 2, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {BatchId{2}, 1, 1, 2, 1}, 0).accepted);
    QVERIFY(queue.admit(data, {batch, 1, 3, 4, 1}, 50).accepted);
    QVERIFY(!queue.expireStale(99).shouldEmitGapNotice);
    const auto expired = queue.expireStale(100);
    QVERIFY(expired.shouldEmitGapNotice);
    const auto &gaps = expired.gapNotices;
    QCOMPARE(gaps.size(), std::size_t(6));
    QCOMPARE(gaps[0].reason, GapReason::Reconnect);
    QCOMPARE(gaps[1].missing_seq_from, 1ull);
    QCOMPARE(gaps[1].missing_seq_to, 2ull);
    QCOMPARE(gaps[2].missing_seq_from, 5ull);
    QCOMPARE(gaps[2].missing_seq_to, 8ull);
    QCOMPARE(gaps[2].dropped_count, 2u);
    QCOMPARE(gaps[3].missing_seq_to, UINT64_MAX);
    QCOMPARE(gaps[3].dropped_count, UINT32_MAX);
    QCOMPARE(queue.queuedDataBytes(), 1ull);

    TelemetryQueueGuard send(10, 10);
    QVERIFY(!send.beginSendFront());
    QVERIFY(send.admit(data, {batch, 1, 1, 1, 8}, 0).accepted);
    QVERIFY(send.beginSendFront());
    QVERIFY(send.completeInFlight(3));
    QVERIFY(!send.completeInFlight(6));
    QVERIFY(send.admit(data, {batch, 1, 2, 2, 5}, 1).accepted);
    QVERIFY(!send.beginSendFront());
    auto blocked = send.admit(data, {batch, 1, 3, 3, 6}, 2);
    QVERIFY(!blocked.accepted && blocked.shouldEmitGapNotice);
    QCOMPARE(blocked.gapNotices.at(0).missing_seq_from, 3ull);
    QCOMPARE(send.queuedDataBytes(), 10ull);
    QCOMPARE(send.expireStale(11).gapNotices.at(0).missing_seq_from, 2ull);
    QCOMPARE(send.queuedDataBytes(), 5ull);
    QVERIFY(send.completeInFlight(5));
    QCOMPARE(send.queuedDataBytes(), 0ull);
    QVERIFY(send.admit(data, {batch, 1, 4, 4, 4}, 20).accepted);
    QVERIFY(send.beginSendFront());
    QVERIFY(send.completeInFlight(1));
    QVERIFY(send.admit(data, {batch, 1, 5, 5, 6}, 21).accepted);
    const auto pressure = send.admit(data, {batch, 1, 6, 6, 7}, 22);
    QVERIFY(pressure.accepted && pressure.shouldEmitGapNotice);
    QCOMPARE(pressure.gapNotices.size(), std::size_t(1));
    QCOMPARE(pressure.gapNotices[0].missing_seq_from, 5ull);
    QVERIFY(send.completeInFlight(3));
    QVERIFY(send.beginSendFront());
    QVERIFY(send.completeInFlight(7));
    QCOMPARE(send.queuedDataBytes(), 0ull);
}

void CommonContractTests::configValidation()
{
    const QString path = QStringLiteral(
        FDM_TEST_SOURCE_DIR "/../../config/default_fleet.example.json");
    const ConfigLoadResult loaded = loadFleetInitConfig(path);
    QVERIFY2(loaded.ok, qPrintable(loaded.errors.join('\n')));
    QCOMPARE(loaded.config.devices.size(), std::size_t(100));
    const auto &config = loaded.config;
    QCOMPARE(config.listen_host, std::string("127.0.0.1"));
    QCOMPARE(config.listen_port, 18420u);
    QCOMPARE(config.process_sample_interval_ms, 500u);
    QCOMPARE(config.offline_timeout_ms, 5000u);
    QCOMPARE(config.initial_rules.overtemp_duration_ms, 3000u);
    QCOMPARE(config.initial_rules.temp_rate_limit_centi_c_per_s, 1500u);
    QCOMPARE(config.initial_rules.suppression_window_ms, 30000u);
    for (const auto &device : config.devices) {
        QCOMPARE(device.hotend_limit_centi_c, 26500u);
        QCOMPARE(device.bed_limit_centi_c, 11500u);
        QCOMPARE(device.initial_filament_mg, 2000000u);
        QVERIFY(!device.model.empty());
    }
    for (auto port : {1023u, 1024u, 65535u, 65536u}) {
        auto candidate = config;
        candidate.listen_port = port;
        QCOMPARE(validateFleetInitConfig(candidate).ok, port == 1024 || port == 65535);
    }
    auto cfg = config;
    cfg.default_speed_multiplier_centi = 1000;
    cfg.offline_timeout_ms = 3 * cfg.heartbeat_interval_ms;
    QVERIFY(validateFleetInitConfig(cfg).ok);
    --cfg.offline_timeout_ms;
    QVERIFY(!validateFleetInitConfig(cfg).ok);
    cfg = config;
    cfg.default_speed_multiplier_centi = 101;
    QVERIFY(!validateFleetInitConfig(cfg).ok);
    cfg = config;
    cfg.devices[0].device_id = cfg.max_devices + 1;
    QVERIFY(!validateFleetInitConfig(cfg).ok);
    cfg = config;
    cfg.devices[0].model.clear();
    QVERIFY(!validateFleetInitConfig(cfg).ok);
    cfg = config;
    cfg.devices[0].initial_filament_mg = cfg.devices[0].low_filament_threshold_mg;
    QVERIFY(!validateFleetInitConfig(cfg).ok);
    QFile source(path);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const QByteArray json = source.readAll();

    const QJsonObject valid = QJsonDocument::fromJson(json).object();
    for (const auto key : {"listen_host", "listen_port", "process_sample_interval_ms",
                           "offline_timeout_ms", "initial_rules"}) {
        auto incomplete = valid;
        incomplete.remove(key);
        QVERIFY(!parseFleetInitConfig(incomplete).ok);
    }
    auto rules = valid["initial_rules"].toObject();
    auto changed = valid;
    rules["extra"] = 1;
    changed["initial_rules"] = rules;
    QVERIFY(!parseFleetInitConfig(changed).ok);
    QVERIFY(parseFleetInitConfig(changed, false).ok);
    rules.remove("extra");
    rules["overtemp_duration_ms"] = 0;
    changed["initial_rules"] = rules;
    QVERIFY(!parseFleetInitConfig(changed).ok);
    for (const auto key : {"heartbeat_interval_ms", "telemetry_interval_ms", "process_sample_interval_ms"}) {
        changed = valid;
        changed[key] = 0;
        QVERIFY(!parseFleetInitConfig(changed).ok);
        changed[key] = 60001;
        QVERIFY(!parseFleetInitConfig(changed).ok);
    }
    changed = valid;
    changed["schema_version"] = 2;
    QVERIFY(!parseFleetInitConfig(changed).ok);
    QJsonObject unknown = valid;
    unknown.insert(QStringLiteral("unknown"), 1);
    QVERIFY(!parseFleetInitConfig(unknown).ok);
    QVERIFY(parseFleetInitConfig(unknown, false).ok);

    QJsonObject missing = valid;
    missing.remove(QStringLiteral("schema_version"));
    const auto missingResult = parseFleetInitConfig(missing);
    QVERIFY(!missingResult.ok);
    QVERIFY(missingResult.errors.contains(QStringLiteral("missing field: schema_version")));

    QJsonObject duplicate = valid;
    QJsonArray devices = duplicate.value(QStringLiteral("devices")).toArray();
    devices[1] = devices[0];
    duplicate.insert(QStringLiteral("devices"), devices);
    QVERIFY(!parseFleetInitConfig(duplicate).ok);

    QJsonObject unknownDevice = valid;
    QJsonArray deviceList = valid.value(QStringLiteral("devices")).toArray();
    QJsonObject first = deviceList[0].toObject();
    first.insert(QStringLiteral("unexpected"), 1);
    deviceList[0] = first;
    unknownDevice.insert(QStringLiteral("devices"), deviceList);
    const auto deviceResult = parseFleetInitConfig(unknownDevice);
    QVERIFY(!deviceResult.ok);
    QVERIFY(deviceResult.errors.contains(
        QStringLiteral("devices[0].unknown field: unexpected")));
    QVERIFY(parseFleetInitConfig(unknownDevice, false).ok);

    const double infinity = std::numeric_limits<double>::infinity();
    for (double number : {std::numeric_limits<double>::quiet_NaN(), infinity, -infinity}) {
        QJsonObject invalidNumber = valid;
        QJsonArray list = valid.value(QStringLiteral("devices")).toArray();
        QJsonObject device = list[0].toObject();
        device.insert(QStringLiteral("hotend_limit_centi_c"), number);
        list[0] = device;
        invalidNumber.insert(QStringLiteral("devices"), list);
        const auto result = parseFleetInitConfig(invalidNumber);
        QVERIFY(!result.ok);
        QVERIFY(result.errors.join('\n').contains(QStringLiteral("hotend_limit_centi_c")));
    }
}

QTEST_MAIN(CommonContractTests)
#include "test_common.moc"

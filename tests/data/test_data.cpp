#include "codec.h"
#include "command_digest.h"
#include "console_contracts.h"

#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

#include <atomic>
#include <future>
#include <latch>
#include <stdexcept>
#include <thread>

using namespace fdm::common;

namespace {

constexpr std::uint64_t high = 1ULL << 63;
constexpr std::uint64_t large = UINT64_MAX - 7;
constexpr BatchId firstBatch {0xab, 0x01, 0xdf, 0xff};
constexpr BatchId secondBatch {0xfe, 0x90};

// Keep independent databases inside this test executable's isolated build directory.
struct TestFiles {
    QTemporaryDir directory {QCoreApplication::applicationDirPath() + "/data-XXXXXX"};
    QString database = directory.filePath("中文 目录/批次 01/设备 数据.sqlite");
    std::unique_ptr<IDataRepository> open() const
    {
        return createDataRepository(database.toStdString());
    }
};

// Independent inspection connection, created and destroyed on the test thread.
struct Inspection {
    QString name = QUuid::createUuid().toString();
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", name);

    explicit Inspection(const QString &path)
    {
        db.setDatabaseName(path);
    }

    ~Inspection()
    {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
};

DeviceVisualState sample(std::uint64_t sequence, std::uint64_t utc, std::uint32_t device = 37)
{
    DeviceVisualState state;
    state.run_batch_id = firstBatch;
    state.source = SampleSource::Live;
    state.offline = false;
    state.data_stale = false;
    state.active_fault_mask = 3;
    state.unacknowledged_count = 12;
    state.highest_unacknowledged = AlarmSeverity::Critical;
    state.effective_rule_version = 89;
    TelemetrySample &s = state.sample;
    s.device_id = device;
    s.sample_seq = sequence;
    s.sample_real_utc_ms = utc;
    s.recv_real_utc_ms = large;
    s.process_time_ms = high + 10;
    s.global_control_version = UINT32_MAX;
    s.device_version = 42;
    s.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    s.job_id = large;
    s.device_state = DeviceState::Printing;
    s.hotend_temperature_centi_c = 20456;
    s.bed_temperature_centi_c = -505;
    s.heater_power_centi_pct = 8517;
    s.fan_speed_centi_pct = 7300;
    s.feed_rate_centi_mm_s = 183;
    s.material_flow_mg_per_min = 933;
    s.current_layer = 9;
    s.total_layers = 52;
    s.progress_centi_pct = 1723;
    s.remaining_time_s = 72;
    s.filament_remaining_mg = 123456;
    s.filament_consumed_delta_mg = 15;
    return state;
}

void checkState(const DeviceVisualState &actual, const DeviceVisualState &expected)
{
    QCOMPARE(actual.run_batch_id, expected.run_batch_id);
    QCOMPARE(actual.sample, expected.sample);
    QCOMPARE(actual.source, expected.source);
    QCOMPARE(actual.data_stale, expected.data_stale);
    QCOMPARE(actual.offline, expected.offline);
    QCOMPARE(actual.active_fault_mask, expected.active_fault_mask);
    QCOMPARE(actual.unacknowledged_count, expected.unacknowledged_count);
    QCOMPARE(actual.highest_unacknowledged, expected.highest_unacknowledged);
    QCOMPARE(actual.effective_rule_version, expected.effective_rule_version);
}

} // namespace

class DataTest : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }
    void driverAndRestart();
    void unsignedOrderAndWindows();
    void batchDeviceAndFallback();
    void backfillAndConflicts();
    void snapshotReplay();
    void ruleAndAlarmRecovery();
    void commandRecovery();
    void fixedStatistics();
    void invalidIntervalsAndSaturation();
    void csvMatchesHistory();
    void concurrentReadersAndWriter();
    void closeDuringWrites();
    void visibleWriteFailures();
    void readFailuresAndEmptyDatabase();
    void corruptRows_data();
    void corruptRows();
    void acknowledgementIsMonotonic();
    void canceledTaskWins();
    void atomicCommandArchive();
    void backfillDuration_data();
    void backfillDuration();
    void snapshotOnlineEvidence();
    void writesDuringExport();
    void readAfterWrite_data();
    void readAfterWrite();
    void closeBothQueues_data();
    void closeBothQueues();
};

void DataTest::driverAndRestart()
{
    const bool available = QSqlDatabase::isDriverAvailable("QSQLITE");
    qInfo() << "QSqlDatabase::isDriverAvailable(\"QSQLITE\") ==" << available
            << "Qt" << qVersion();
    QVERIFY(available);
    TestFiles files;
    QVERIFY(files.directory.isValid());
    const QStringList before = QSqlDatabase::connectionNames();
    DeviceVisualState live = sample(large, UINT64_MAX);
    live.sample.fault_mask = kValidFaultMask;
    live.sample.field_states.set(TelemetryFieldIndex::FanSpeedCentiPct, FieldStatus::Invalid);
    {
        auto repository = files.open();
        const PersistReceipt receipt = repository->commit(live);
        QVERIFY2(receipt.status == ArchiveStatus::Committed, receipt.detail.c_str());
        QVERIFY(QFile::exists(files.database));
        const auto rows = repository->history({});
        QCOMPARE(rows.size(), 1u);
        checkState(rows.front(), live);
        repository->close();
        repository->close();
        QCOMPARE(repository->commit(live).status, ArchiveStatus::Failed);
    }
    QCOMPARE(QSqlDatabase::connectionNames(), before);
    {
        Inspection inspection(files.database);
        QVERIFY(inspection.db.open());
        QSqlQuery query(inspection.db);
        QVERIFY(query.exec("SELECT sqlite_version()"));
        QVERIFY(query.next());
        qInfo() << "QSQLITE open, SQLite" << query.value(0).toString();
        QVERIFY(query.exec("PRAGMA journal_mode"));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), "wal");
        QVERIFY(query.exec("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name"));
        QStringList names;
        while (query.next()) {
            names << query.value(0).toString();
        }
        QCOMPARE(names, (QStringList {"alarms", "commands", "rules", "task_terminals",
                                      "telemetry_conflicts", "telemetry_samples"}));
        QVERIFY(query.exec("SELECT run_batch_id, typeof(sample_seq), typeof(process_time_ms), "
                           "typeof(job_id), typeof(sample_real_utc_ms), typeof(recv_real_utc_ms) "
                           "FROM telemetry_samples"));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), "ab01dfff000000000000000000000000");
        for (int i = 1; i <= 5; ++i) {
            QCOMPARE(query.value(i).toString(), "text");
        }
    }
    {
        auto repository = files.open();
        const auto rows = repository->history({});
        QCOMPARE(rows.size(), 1u);
        checkState(rows.front(), live);
        QCOMPARE(repository->commit(sample(high, high)).status, ArchiveStatus::Committed);
        QCOMPARE(repository->history({}).size(), 2u);
    }
    QCOMPARE(QSqlDatabase::connectionNames(), before);
}

void DataTest::unsignedOrderAndWindows()
{
    TestFiles files;
    auto repository = files.open();
    const std::array<std::uint64_t, 6> ids {9, 10, high, high + 1, large, UINT64_MAX};
    for (std::size_t i = ids.size(); i > 0; --i) {
        const std::uint64_t id = ids[i - 1];
        QCOMPARE(repository->commit(sample(id, id)).status, ArchiveStatus::Committed);
        AlarmRecord alarm;
        alarm.run_batch_id = firstBatch;
        alarm.event_id = id;
        alarm.device_id = 37;
        alarm.raised_utc_ms = id;
        QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
        CommandDispatchRecord command;
        command.run_batch_id = firstBatch;
        command.request.cmd_id = id;
        command.request.device_id = 37;
        command.issued_utc_ms = id;
        command.request_id = id;
        const PersistReceipt receipt = repository->commit(command);
        QVERIFY2(receipt.status == ArchiveStatus::Committed, receipt.detail.c_str());
        QCOMPARE(receipt.request_id, id);
        TaskTerminalRecord task {firstBatch, 37, id, id, id, id, TaskTerminalState::Completed};
        QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    }
    repository->close();
    repository = files.open();
    const auto samples = repository->history({});
    const auto alarms = repository->alarms({});
    const auto commands = repository->commands({});
    const auto tasks = repository->tasks({});
    QCOMPARE(samples.size(), ids.size());
    QCOMPARE(alarms.size(), ids.size());
    QCOMPARE(commands.size(), ids.size());
    QCOMPARE(tasks.size(), ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        QCOMPARE(samples[i].sample.sample_seq, ids[i]);
        QCOMPARE(alarms[i].event_id, ids[i]);
        QCOMPARE(commands[i].request.cmd_id, ids[i]);
        QCOMPARE(commands[i].request_id, ids[i]);
        QCOMPARE(tasks[i].job_id, ids[i]);
        QCOMPARE(tasks[i].sample_seq, ids[i]);
        QCOMPARE(tasks[i].cmd_id, ids[i]);
        QCOMPARE(tasks[i].ended_utc_ms, ids[i]);
        HistoryQueryFilter exact;
        exact.device_id = 37;
        exact.from_utc_ms = exact.to_utc_ms = ids[i];
        const auto h = repository->history(exact);
        const auto a = repository->alarms(exact);
        const auto c = repository->commands(exact);
        const auto t = repository->tasks(exact);
        QCOMPARE(h.size(), 1u);
        QCOMPARE(a.size(), 1u);
        QCOMPARE(c.size(), 1u);
        QCOMPARE(t.size(), 1u);
        QCOMPARE(h.front().sample.sample_real_utc_ms, ids[i]);
        QCOMPARE(a.front().raised_utc_ms, ids[i]);
        QCOMPARE(c.front().issued_utc_ms, ids[i]);
        QCOMPARE(t.front().job_id, ids[i]);
    }
    HistoryQueryFilter window;
    window.from_utc_ms = high + 1;
    window.to_utc_ms = large;
    QCOMPARE(repository->history(window).size(), 2u);
    QCOMPARE(repository->alarms(window).size(), 2u);
    QCOMPARE(repository->commands(window).size(), 2u);
    QCOMPARE(repository->tasks(window).size(), 2u);
    window.from_utc_ms = UINT64_MAX;
    QVERIFY(repository->history(window).empty());
    QVERIFY(repository->alarms(window).empty());
    QVERIFY(repository->commands(window).empty());
    QVERIFY(repository->tasks(window).empty());
}

void DataTest::batchDeviceAndFallback()
{
    TestFiles files;
    auto repository = files.open();
    DeviceVisualState row = sample(10, 0);
    row.sample.recv_real_utc_ms = high;
    QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
    row.run_batch_id = secondBatch;
    QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(sample(10, high, 1)).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(sample(1, 9)).status, ArchiveStatus::Committed);

    HistoryQueryFilter filter;
    filter.run_batch_id = secondBatch;
    const auto all = repository->history(filter);
    QCOMPARE(all.size(), 4u);
    QCOMPARE(all[0].sample.device_id, 1u);
    QCOMPARE(all[1].sample.sample_seq, 1u);
    QCOMPARE(all[2].run_batch_id, firstBatch);
    QCOMPARE(all[3].run_batch_id, secondBatch);
    filter.filter_batch = true;
    QCOMPARE(repository->history(filter).size(), 1u);
    filter.run_batch_id = {};
    filter.device_id = 37;
    filter.from_utc_ms = filter.to_utc_ms = high;
    QCOMPARE(repository->history(filter).size(), 2u);
    filter.run_batch_id = firstBatch;
    filter.filter_severity = true;
    filter.only_pending_commands = true;
    const auto filtered = repository->history(filter);
    QCOMPARE(filtered.size(), 1u);
    QCOMPARE(filtered.front().sample.sample_real_utc_ms, 0u);
    QCOMPARE(filtered.front().sample.recv_real_utc_ms, high);
    QCOMPARE(repository->statistics(filter).consumed_mg, 15u);
    filter.from_utc_ms = filter.to_utc_ms = large;
    QVERIFY(repository->history(filter).empty()); // Nonzero sample time wins over receipt.
}

void DataTest::backfillAndConflicts()
{
    TestFiles files;
    auto repository = files.open();
    const DeviceVisualState original = sample(large, high);
    const PersistReceipt inserted = repository->commit(original);
    QCOMPARE(inserted.status, ArchiveStatus::Committed);
    QCOMPARE(inserted.request_id, 0u);
    QVERIFY(inserted.detail.empty());
    DeviceVisualState replay = original;
    replay.source = SampleSource::Backfill;
    replay.sample.recv_real_utc_ms = UINT64_MAX;
    replay.data_stale = true;
    replay.offline = true;
    replay.effective_rule_version = 99;
    const PersistReceipt duplicate = repository->commit(replay);
    QCOMPARE(duplicate.status, ArchiveStatus::Committed);
    QCOMPARE(duplicate.request_id, 0u);
    QVERIFY(duplicate.detail.empty());
    replay.sample.filament_consumed_delta_mg = 999;
    replay.sample.hotend_temperature_centi_c = 33333;
    const PersistReceipt conflict = repository->commit(replay);
    QCOMPARE(conflict.status, ArchiveStatus::Committed);
    QCOMPARE(conflict.request_id, 0u);
    QCOMPARE(conflict.detail, std::string("conflict"));
    repository->close();
    repository = files.open();
    const auto rows = repository->history({});
    QCOMPARE(rows.size(), 1u);
    checkState(rows.front(), original);
    QCOMPARE(repository->statistics({}).consumed_mg, 15u);
    repository->close();

    Inspection inspection(files.database);
    QVERIFY(inspection.db.open());
    QSqlQuery query(inspection.db);
    QVERIFY(query.exec("SELECT * FROM telemetry_conflicts"));
    QVERIFY(query.next());
    QCOMPARE(query.value("sample_seq").toString(), QString::number(large));
    QCOMPARE(query.value("original_source").toInt(), static_cast<int>(SampleSource::Live));
    QCOMPARE(query.value("incoming_source").toInt(), static_cast<int>(SampleSource::Backfill));
    const QJsonObject old = QJsonDocument::fromJson(query.value("original_json").toByteArray()).object();
    const QJsonObject incoming = QJsonDocument::fromJson(query.value("incoming_json").toByteArray()).object();
    QCOMPARE(old.size(), 31);
    QCOMPARE(incoming.size(), 31);
    QCOMPARE(old["recv_real_utc_ms"].toString(), QString::number(large));
    QCOMPARE(incoming["recv_real_utc_ms"].toString(), QString::number(UINT64_MAX));
    QCOMPARE(old["hotend_temperature_centi_c"].toInt(), 20456);
    QCOMPARE(incoming["hotend_temperature_centi_c"].toInt(), 33333);
    QCOMPARE(incoming["filament_consumed_delta_mg"].toInt(), 999);
    QCOMPARE(incoming["effective_rule_version"].toInt(), 99);
    QVERIFY(!query.next());
}

void DataTest::snapshotReplay()
{
    TestFiles files;
    auto repository = files.open();
    DeviceVisualState first = sample(20, high);
    first.source = SampleSource::Snapshot;
    QCOMPARE(repository->commit(first).status, ArchiveStatus::Committed);
    DeviceVisualState live = first;
    live.source = SampleSource::Live;
    live.sample.recv_real_utc_ms = UINT64_MAX;
    QCOMPARE(repository->commit(live).status, ArchiveStatus::Committed);
    const auto rows = repository->history({});
    QCOMPARE(rows.size(), 1u);
    checkState(rows.front(), first);
    QCOMPARE(repository->statistics({}).consumed_mg, 15u);
}

void DataTest::ruleAndAlarmRecovery()
{
    TestFiles files;
    auto repository = files.open();
    AlarmRule rule;
    rule.rule_id = large;
    rule.rule_version = 1;
    QCOMPARE(repository->saveRule(rule).status, ArchiveStatus::Committed);
    rule.device_id = 37;
    QCOMPARE(repository->saveRule(rule).status, ArchiveStatus::Committed);
    rule.rule_version = 2;
    rule.field = TelemetryFieldIndex::RemainingFilament;
    rule.kind = AlarmRuleKind::RateOfChange;
    rule.trigger_below = true;
    rule.threshold_value = 50000;
    rule.duration_ms = 500;
    rule.rate_threshold_per_s = -12345678901LL;
    rule.suppression_window_ms = 20000;
    rule.clock = AlarmClock::Real;
    rule.severity = AlarmSeverity::Critical;
    QCOMPARE(repository->saveRule(rule).status, ArchiveStatus::Committed);

    AlarmRecord alarm;
    alarm.run_batch_id = firstBatch;
    alarm.event_id = large;
    alarm.device_id = 37;
    alarm.rule_id = rule.rule_id;
    alarm.rule_version = rule.rule_version;
    alarm.severity = rule.severity;
    alarm.effective_threshold = rule.rate_threshold_per_s;
    alarm.raised_utc_ms = high;
    alarm.clock = AlarmClock::Real;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    alarm.severity = AlarmSeverity::Info;
    alarm.effective_threshold = 42;
    alarm.acknowledged = true;
    alarm.ended_utc_ms = large;
    alarm.phase = AlarmPhase::RecoveredPhysical;
    alarm.has_remind_anchor = true;
    alarm.last_reminded_real_utc_ms = high + 3;
    alarm.reminder_count = 7;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    alarm.run_batch_id = secondBatch;
    alarm.clock = AlarmClock::Process;
    alarm.last_reminded_real_utc_ms = 0;
    alarm.last_reminded_process_ms = high;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    alarm.last_reminded_process_ms = UINT64_MAX;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    alarm.event_id = high;
    alarm.device_id = 8;
    alarm.has_remind_anchor = false;
    alarm.last_reminded_process_ms = 0;
    alarm.remind_anchor_unknown_after_restart = true;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    repository->close();
    repository = files.open();

    const auto rules = repository->rules();
    QCOMPARE(rules.size(), 2u);
    QCOMPARE(rules[0].device_id, 0u);
    QCOMPARE(rules[0].rule_version, 1u);
    const AlarmRule &saved = rules[1];
    QCOMPARE(saved.rule_id, large);
    QCOMPARE(saved.device_id, 37u);
    QCOMPARE(saved.rule_version, 2u);
    QCOMPARE(saved.field, rule.field);
    QCOMPARE(saved.kind, rule.kind);
    QVERIFY(saved.trigger_below);
    QCOMPARE(saved.threshold_value, rule.threshold_value);
    QCOMPARE(saved.duration_ms, rule.duration_ms);
    QCOMPARE(saved.rate_threshold_per_s, rule.rate_threshold_per_s);
    QCOMPARE(saved.suppression_window_ms, rule.suppression_window_ms);
    QCOMPARE(saved.clock, rule.clock);
    QCOMPARE(saved.severity, rule.severity);

    const auto all = repository->alarms({});
    QCOMPARE(all.size(), 3u);
    QVERIFY(all[1].remind_anchor_unknown_after_restart);
    QCOMPARE(all[2].clock, AlarmClock::Process);
    QCOMPARE(all[2].last_reminded_process_ms, UINT64_MAX);
    QCOMPARE(all[2].last_reminded_real_utc_ms, 0u);
    HistoryQueryFilter filter;
    filter.device_id = 37;
    filter.from_utc_ms = filter.to_utc_ms = high;
    QCOMPARE(repository->alarms(filter).size(), 2u);
    filter.filter_severity = true;
    filter.severity = AlarmSeverity::Critical;
    const auto raised = repository->alarms(filter);
    QCOMPARE(raised.size(), 1u);
    const AlarmRecord &event = raised.front();
    QCOMPARE(event.run_batch_id, firstBatch);
    QCOMPARE(event.rule_id, rule.rule_id);
    QCOMPARE(event.rule_version, 2u);
    QCOMPARE(event.severity, AlarmSeverity::Critical);
    QCOMPARE(event.effective_threshold, rule.rate_threshold_per_s);
    QCOMPARE(event.phase, AlarmPhase::RecoveredPhysical);
    QCOMPARE(event.ended_utc_ms, large);
    QVERIFY(event.acknowledged && event.has_remind_anchor);
    QCOMPARE(event.reminder_count, 7u);
    QCOMPARE(event.clock, AlarmClock::Real);
    QCOMPARE(event.last_reminded_real_utc_ms, high + 3);
    QCOMPARE(event.last_reminded_process_ms, 0u);
    filter.filter_batch = true;
    filter.run_batch_id = secondBatch;
    QVERIFY(repository->alarms(filter).empty());
    QCOMPARE(repository->statistics({}).fault_events, 0u);
}

void DataTest::commandRecovery()
{
    TestFiles files;
    auto repository = files.open();
    CommandDispatchRecord command;
    command.run_batch_id = firstBatch;
    command.request_id = UINT64_MAX;
    command.request.cmd_id = high;
    command.request.device_id = 37;
    command.request.cmd_type = CommandType::CancelJob;
    command.request.params = encodeCommandParams(command.request.cmd_type, CancelJobCommandParams{large});
    command.request.param_digest = computeCommandParamDigest(command.request);
    QVERIFY(verifyCommandParamDigest(command.request));
    command.issued_utc_ms = high;
    command.issued_ctrl_gen = UINT32_MAX;
    command.lifecycle = CommandLifecycle::SentPending;
    QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);

    CommandDispatchRecord other = command;
    other.run_batch_id = secondBatch;
    QCOMPARE(repository->commit(other).status, ArchiveStatus::Committed);
    other.run_batch_id = firstBatch;
    other.request.cmd_id = 10;
    QCOMPARE(repository->commit(other).status, ArchiveStatus::Committed);
    other.request.cmd_id = 11;
    other.lifecycle = CommandLifecycle::NotSent;
    QCOMPARE(repository->commit(other).status, ArchiveStatus::Committed);
    other.request.cmd_id = 12;
    other.lifecycle = CommandLifecycle::UnknownStopped;
    QCOMPARE(repository->commit(other).status, ArchiveStatus::Committed);

    command.lifecycle = CommandLifecycle::Concluded;
    command.exec_status = CommandExecStatus::Executed;
    command.has_evidence = true;
    command.evidence = {high, CommandExecStatus::Executed, large, 17, 82,
                        DeviceState::Idle, 5, "任务已取消，保留当时状态"};
    command.archive_status = ArchiveStatus::Committed;
    command.status_detail = "已收到 '回执'，设备 37";
    const PersistReceipt receipt = repository->commit(command);
    QCOMPARE(receipt.status, ArchiveStatus::Committed);
    QCOMPARE(receipt.request_id, UINT64_MAX);
    repository->close();
    repository = files.open();

    const auto all = repository->commands({});
    QCOMPARE(all.size(), 5u);
    QCOMPARE(all[1].lifecycle, CommandLifecycle::NotSent);
    QCOMPARE(all[2].lifecycle, CommandLifecycle::UnknownStopped);
    const auto &concluded = all[3];
    QCOMPARE(concluded.run_batch_id, firstBatch);
    QCOMPARE(concluded.request_id, UINT64_MAX);
    QCOMPARE(concluded.request.cmd_id, high);
    QCOMPARE(concluded.request.device_id, 37u);
    QCOMPARE(concluded.request.target_scope, CommandScope::SingleDevice);
    QCOMPARE(concluded.request.cmd_type, CommandType::CancelJob);
    QCOMPARE(concluded.request.params, command.request.params);
    QCOMPARE(concluded.request.param_digest, command.request.param_digest);
    QVERIFY(verifyCommandParamDigest(concluded.request));
    QCOMPARE(concluded.issued_utc_ms, high);
    QCOMPARE(concluded.issued_ctrl_gen, UINT32_MAX);
    QCOMPARE(concluded.lifecycle, CommandLifecycle::Concluded);
    QCOMPARE(concluded.exec_status, command.exec_status);
    QVERIFY(concluded.has_evidence);
    QCOMPARE(concluded.evidence, command.evidence);
    QCOMPARE(concluded.archive_status, command.archive_status);
    QCOMPARE(concluded.status_detail, command.status_detail);

    HistoryQueryFilter filter;
    filter.only_pending_commands = true;
    filter.filter_batch = true; // Zero batch still selects all batches.
    const auto pending = repository->commands(filter);
    QCOMPARE(pending.size(), 2u);
    QCOMPARE(pending[0].request.cmd_id, 10u);
    QCOMPARE(pending[1].run_batch_id, secondBatch);
    QCOMPARE(pending[1].request.cmd_id, high);
    for (const auto &row : pending) {
        QCOMPARE(row.lifecycle, CommandLifecycle::SentPending);
        QVERIFY(!row.has_evidence);
    }
    filter.run_batch_id = firstBatch;
    filter.device_id = 37;
    filter.from_utc_ms = filter.to_utc_ms = high;
    QCOMPARE(repository->commands(filter).size(), 1u);
    filter.device_id = 38;
    QVERIFY(repository->commands(filter).empty());

    command.evidence.state_summary.append("\0\xFF", 2);
    QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
    const auto opaque = repository->commands({});
    QCOMPARE(opaque.size(), 5u);
    QCOMPARE(opaque[3].evidence.state_summary, command.evidence.state_summary);
    repository->close();

    Inspection inspection(files.database);
    QVERIFY(inspection.db.open());
    QSqlQuery query(inspection.db);
    QVERIFY(query.exec("SELECT params, param_digest, typeof(evidence_cmd_id), "
                       "typeof(evidence_time_utc_ms) FROM commands WHERE has_evidence=1"));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), "f8ffffffffffffff");
    QCOMPARE(query.value(1).toString().size(), 64);
    QCOMPARE(query.value(1).toString(), query.value(1).toString().toLower());
    QCOMPARE(query.value(2).toString(), "text");
    QCOMPARE(query.value(3).toString(), "text");
}

void DataTest::fixedStatistics()
{
    TestFiles files;
    auto repository = files.open();
    const StatsSummary empty = repository->statistics({});
    QCOMPARE(empty.observed_ms, 0u);
    QCOMPARE(empty.printing_ms, 0u);
    QCOMPARE(empty.fault_events, 0u);
    QVERIFY(empty.top_faults.empty());

    const std::array<int, 7> process {0, 100, 250, 475, 500, 900, 1000};
    const std::array<std::uint32_t, 7> faults {0, 63, 63, 0, 36, 32, 36};
    // Insert backwards: adjacency is by sequence, never by insertion order.
    for (int i = 6; i >= 0; --i) {
        DeviceVisualState row = sample(i + 1, 100 + i * 10);
        row.sample.process_time_ms = process[i];
        row.sample.fault_mask = faults[i];
        row.sample.job_id = high + i;
        row.sample.device_state = (i == 0 || i == 1 || i == 4)
            ? DeviceState::Printing : DeviceState::Idle;
        row.sample.filament_consumed_delta_mg = i + 1;
        if (i == 1 || i == 3) {
            row.sample.field_states.set(TelemetryFieldIndex::ConsumedDelta,
                                        i == 1 ? FieldStatus::Invalid : FieldStatus::Missing);
        }
        QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
    }
    QCOMPARE(repository->statistics({}).completed_jobs, 0u);
    TaskTerminalRecord task {firstBatch, 37, high, 2, 9, 110, TaskTerminalState::Completed};
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    task.job_id = large;
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    task.state = TaskTerminalState::Canceled;
    task.cmd_id = high;
    task.sample_seq = 5;
    task.ended_utc_ms = 140;
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    task.state = TaskTerminalState::Unknown;
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Failed);
    task.state = TaskTerminalState::Completed;
    task.job_id = UINT64_MAX;
    task.ended_utc_ms = 160;
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    task.device_id = 38;
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    task.run_batch_id = secondBatch;
    task.device_id = 37;
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    repository->close();
    repository = files.open();
    QCOMPARE(repository->tasks({}).size(), 5u);
    HistoryQueryFilter filter;
    filter.filter_batch = true;
    filter.run_batch_id = firstBatch;
    filter.device_id = 37;
    const StatsSummary stats = repository->statistics(filter);
    QCOMPARE(stats.completed_jobs, 2u);
    QCOMPARE(stats.canceled_jobs, 1u);
    QCOMPARE(stats.consumed_mg, 22u);    // 1 + 3 + 5 + 6 + 7
    QCOMPARE(stats.printing_ms, 650u);   // 100 + 150 + 400
    QCOMPARE(stats.observed_ms, 1000u);
    QCOMPARE(stats.fault_events, 9u);    // 6 + 2 + 1, including the bit outside TOP5
    QCOMPARE(stats.top_faults.size(), 5u);
    const std::array<std::uint32_t, 5> ranked {4, 32, 1, 2, 8};
    const std::array<int, 5> counts {3, 2, 1, 1, 1};
    for (std::size_t i = 0; i < ranked.size(); ++i) {
        QCOMPARE(faultMask(stats.top_faults[i].fault), ranked[i]);
        QCOMPARE(stats.top_faults[i].event_count, static_cast<std::uint64_t>(counts[i]));
    }
    filter.from_utc_ms = 110;
    filter.to_utc_ms = 140;
    const auto tasks = repository->tasks(filter);
    QCOMPARE(tasks.size(), 2u);
    QCOMPARE(tasks[1].state, TaskTerminalState::Canceled);
    QCOMPARE(tasks[1].sample_seq, 5u);
    QCOMPARE(tasks[1].cmd_id, high);
    QCOMPARE(tasks[1].ended_utc_ms, 140u);
    const StatsSummary part = repository->statistics(filter);
    QCOMPARE(part.completed_jobs, 1u);
    QCOMPARE(part.canceled_jobs, 1u);
    QCOMPARE(part.consumed_mg, 8u);
    QCOMPARE(part.observed_ms, 400u);
    QCOMPARE(part.printing_ms, 150u);
    QCOMPARE(part.fault_events, 2u);
    qInfo() << "Fixed sample: completed=2 canceled=1 mg=22 printing=650 observed=1000"
               " events=9 TOP5=4:3,32:2,1:1,2:1,8:1";
}

void DataTest::invalidIntervalsAndSaturation()
{
    TestFiles files;
    auto repository = files.open();
    DeviceVisualState cold = sample(0, 10);
    cold.source = SampleSource::Snapshot;
    cold.offline = true;
    cold.sample.process_time_ms = 0;
    QCOMPARE(repository->commit(cold).status, ArchiveStatus::Committed);
    QCOMPARE(repository->statistics({}).consumed_mg, 0u);

    for (int i : {1, 2, 3, 4, 6, 7}) {
        DeviceVisualState row = sample(i, 10 + i * 5);
        row.sample.process_time_ms = i < 6 ? 100 * i : 0;
        if (i == 1) {
            row.offline = true;
            row.sample.field_states.set(TelemetryFieldIndex::FaultMask, FieldStatus::Missing);
        } else if (i == 2) {
            row.sample.field_states.set(TelemetryFieldIndex::DeviceState, FieldStatus::Invalid);
            row.sample.fault_mask = 1;
        } else if (i == 3) {
            row.sample.device_state = DeviceState::Offline;
        } else if (i == 6) {
            row.sample.fault_mask = 2; // Gap before this bit, no observed rise.
        }
        QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
    }
    DeviceVisualState isolated = sample(8, 50, 38);
    isolated.sample.fault_mask = 63;
    QCOMPARE(repository->commit(isolated).status, ArchiveStatus::Committed);
    isolated.run_batch_id = secondBatch;
    isolated.sample.sample_seq = 9;
    isolated.sample.process_time_ms = UINT64_MAX;
    QCOMPARE(repository->commit(isolated).status, ArchiveStatus::Committed);
    const StatsSummary stats = repository->statistics({});
    QCOMPARE(stats.consumed_mg, 8u * 15);
    QCOMPARE(stats.fault_events, 0u);
    QCOMPARE(stats.observed_ms, 5u); // Only 6 -> 7, using real time.
    QCOMPARE(stats.printing_ms, 5u);

    for (int device : {39, 40}) {
        DeviceVisualState row = sample(1, 100, device);
        row.sample.process_time_ms = 0;
        QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
        row.sample.sample_seq = 2;
        row.sample.process_time_ms = high;
        QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
        row.sample.sample_seq = 3;
        row.sample.process_time_ms = 1; // Rollback must not underflow.
        QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
    }
    HistoryQueryFilter single;
    single.device_id = 39;
    QCOMPARE(repository->statistics(single).observed_ms, high);
    QCOMPARE(repository->statistics({}).observed_ms, UINT64_MAX);
    QCOMPARE(repository->statistics({}).printing_ms, UINT64_MAX);
}

static QStringList expectedCsv(const DeviceVisualState &row)
{
    const TelemetrySample &s = row.sample;
    const QByteArray batch(reinterpret_cast<const char *>(row.run_batch_id.data()), 16);
    using Field = TelemetryFieldIndex;
    const auto measurement = [&s](Field field, auto value) {
        return s.field_states.get(field) == FieldStatus::Valid ? QString::number(value) : QString();
    };
    return {
        QString::fromLatin1(batch.toHex()), QString::number(s.device_id), QString::number(s.sample_seq),
        QString::number(s.sample_real_utc_ms), QString::number(s.recv_real_utc_ms),
        QString::number(s.process_time_ms), QString::number(s.global_control_version),
        QString::number(s.device_version), QString::number(s.field_states.bits),
        measurement(Field::HotendTemperature, s.hotend_temperature_centi_c),
        measurement(Field::BedTemperature, s.bed_temperature_centi_c),
        measurement(Field::HeaterPower, s.heater_power_centi_pct),
        measurement(Field::FanSpeedCentiPct, s.fan_speed_centi_pct),
        measurement(Field::FeedRate, s.feed_rate_centi_mm_s),
        measurement(Field::MaterialFlow, s.material_flow_mg_per_min),
        measurement(Field::CurrentLayer, s.current_layer),
        measurement(Field::TotalLayers, s.total_layers),
        measurement(Field::Progress, s.progress_centi_pct),
        measurement(Field::RemainingTime, s.remaining_time_s),
        measurement(Field::RemainingFilament, s.filament_remaining_mg),
        measurement(Field::ConsumedDelta, s.filament_consumed_delta_mg),
        measurement(Field::JobId, s.job_id),
        measurement(Field::DeviceState, static_cast<int>(s.device_state)),
        measurement(Field::FaultMask, s.fault_mask),
        QString::number(static_cast<int>(row.source)), QString::number(row.data_stale),
        QString::number(row.offline), QString::number(row.active_fault_mask),
        QString::number(row.unacknowledged_count),
        QString::number(static_cast<int>(row.highest_unacknowledged)),
        QString::number(row.effective_rule_version)
    };
}

void DataTest::csvMatchesHistory()
{
    TestFiles files;
    auto repository = files.open();
    DeviceVisualState missing = sample(large, large);
    missing.source = SampleSource::Backfill;
    missing.offline = true;
    missing.data_stale = true;
    missing.sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
    missing.sample.job_id = 0;
    missing.sample.field_states.set(TelemetryFieldIndex::HotendTemperature, FieldStatus::Missing);
    missing.sample.field_states.set(TelemetryFieldIndex::HeaterPower, FieldStatus::Invalid);
    QCOMPARE(repository->commit(missing).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(sample(high, high)).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(sample(1, 99)).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(sample(2, high, 38)).status, ArchiveStatus::Committed);
    missing.run_batch_id = secondBatch;
    QCOMPARE(repository->commit(missing).status, ArchiveStatus::Committed);
    HistoryQueryFilter filter;
    filter.filter_batch = true;
    filter.run_batch_id = firstBatch;
    filter.device_id = 37;
    filter.from_utc_ms = high;
    filter.to_utc_ms = large;
    const auto rows = repository->history(filter);
    QCOMPARE(rows.size(), 2u);
    const QString target = files.directory.filePath("打印 数据.csv");
    QVERIFY(repository->exportHistory(filter, target.toStdString()));
    QFile csv(target);
    QVERIFY(csv.open(QIODevice::ReadOnly));
    const QByteArray bytes = csv.readAll();
    QVERIFY(bytes.startsWith("\xEF\xBB\xBF"));
    const QStringList lines = QString::fromUtf8(bytes.mid(3)).split("\r\n");
    QCOMPARE(lines.size(), static_cast<qsizetype>(rows.size()) + 2);
    QVERIFY(lines.last().isEmpty());
    QCOMPARE(lines.front(), QStringLiteral(
        "run_batch_id,device_id,sample_seq,sample_real_utc_ms,recv_real_utc_ms,process_time_ms,"
        "global_control_version,device_version,field_states,hotend_temperature_centi_c,"
        "bed_temperature_centi_c,heater_power_centi_pct,fan_speed_centi_pct,feed_rate_centi_mm_s,"
        "material_flow_mg_per_min,current_layer,total_layers,progress_centi_pct,remaining_time_s,"
        "filament_remaining_mg,filament_consumed_delta_mg,job_id,device_state,fault_mask,source,"
        "data_stale,offline,active_fault_mask,unacknowledged_count,highest_unacknowledged,"
        "effective_rule_version"));
    for (std::size_t i = 0; i < rows.size(); ++i) {
        QCOMPARE(lines[i + 1].split(','), expectedCsv(rows[i]));
    }
    QVERIFY(lines[2].split(',')[9].isEmpty());
    QVERIFY(lines[2].split(',')[11].isEmpty());
    QVERIFY(lines[2].split(',')[21].isEmpty());
    QVERIFY(!repository->exportHistory(filter, files.directory.path().toStdString()));
    for (const QString &suffix : QStringList {"", "-wal", "-shm", "-journal"}) {
        QVERIFY(!repository->exportHistory(filter, (files.database + suffix).toStdString()));
    }
    QCOMPARE(repository->history(filter).size(), 2u);
}

void DataTest::concurrentReadersAndWriter()
{
    TestFiles files;
    auto repository = files.open();
    const IDataReadRepository &view = *repository;
    QVERIFY(view.tasks({}).empty());
    {
        // Commit one terminal row in the very same SQLite statement as each
        // sample. A mixed snapshot in statistics() would violate this equality.
        Inspection inspection(files.database);
        QVERIFY(inspection.db.open());
        QSqlQuery query(inspection.db);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TRIGGER paired_task AFTER INSERT ON telemetry_samples BEGIN "
            "INSERT INTO task_terminals (run_batch_id,device_id,job_id,sample_seq,cmd_id,ended_utc_ms,state) "
            "VALUES (NEW.run_batch_id,NEW.device_id,NEW.sample_seq,NEW.sample_seq,'0',NEW.sample_real_utc_ms,%1); "
            "END").arg(static_cast<int>(TaskTerminalState::Completed))));
    }
    constexpr int writes = 320;
    constexpr int scans = 120;
    std::atomic<int> errors {0};
    std::latch start(3);
    std::latch readersStarted(2);
    std::thread writer([&] {
        start.arrive_and_wait();
        for (int i = 1; i <= writes; ++i) {
            DeviceVisualState row = sample(i, i);
            row.sample.process_time_ms = i * 500;
            if (repository->commit(row).status != ArchiveStatus::Committed) {
                ++errors;
            }
            if (i == 1) {
                readersStarted.wait();
            }
            if (i % 16 == 0) {
                AlarmRule rule;
                rule.rule_id = high;
                rule.rule_version = i;
                if (repository->saveRule(rule).status != ArchiveStatus::Committed) {
                    ++errors;
                }
            }
        }
    });
    const auto read = [&] {
        start.arrive_and_wait();
        std::size_t previous = 0;
        for (int i = 0; i < scans; ++i) {
            const auto rows = view.history({});
            if (i == 0) {
                readersStarted.count_down();
            }
            if (rows.size() < previous || rows.size() > writes) {
                ++errors;
            }
            for (std::size_t j = 0; j < rows.size(); ++j) {
                if (rows[j].sample.sample_seq != j + 1) {
                    ++errors;
                }
            }
            previous = rows.size();
            // Another write may have occurred since history(). Each statistics
            // result must still describe one internally consistent prefix.
            const StatsSummary stats = view.statistics({});
            const std::uint64_t count = stats.consumed_mg / 15;
            if (count < rows.size() || count > writes || stats.consumed_mg != 15 * count
                || stats.completed_jobs != count
                || stats.observed_ms != (count == 0 ? 0 : 500 * (count - 1))
                || stats.printing_ms != stats.observed_ms) {
                ++errors;
            }
        }
    };
    std::thread first(read);
    std::thread second(read);
    writer.join();
    first.join();
    second.join();
    QCOMPARE(errors.load(), 0);
    QCOMPARE(view.history({}).size(), static_cast<std::size_t>(writes));
    QCOMPARE(view.statistics({}).consumed_mg, 15u * writes);
    QCOMPARE(view.statistics({}).completed_jobs, static_cast<std::uint64_t>(writes));
    const auto rules = view.rules();
    QCOMPARE(rules.size(), 1u);
    QCOMPARE(rules.front().rule_version, static_cast<std::uint32_t>(writes));
    std::thread closer([&] { repository->close(); });
    repository->close();
    closer.join();
    QCOMPARE(repository->commit(sample(321, 321)).status, ArchiveStatus::Failed);
    repository = files.open();
    QCOMPARE(repository->history({}).size(), static_cast<std::size_t>(writes));
    qInfo() << "1 writer: 320 samples + 20 rule saves, 2 readers x 120 history + statistics,"
               " 0 errors, close and reopen verified";
}

void DataTest::closeDuringWrites()
{
    TestFiles files;
    auto repository = files.open();
    QCOMPARE(repository->commit(sample(1, 1)).status, ArchiveStatus::Committed);

    // Race close() with admissions. Whatever the scheduling, every successful
    // receipt must match a durable row and every refused call must report closed.
    constexpr std::size_t count = 8;
    std::array<PersistReceipt, count> receipts;
    std::latch started(count);
    std::vector<std::thread> writers;
    for (std::size_t i = 0; i < count; ++i) {
        writers.emplace_back([&, i] {
            const auto row = sample(i + 2, i + 2);
            started.count_down();
            receipts[i] = repository->commit(row);
        });
    }
    started.wait();
    repository->close();
    for (auto &writer : writers) {
        writer.join();
    }
    repository = files.open();
    const auto rows = repository->history({});
    std::size_t expected = 1;
    for (std::size_t i = 0; i < count; ++i) {
        if (receipts[i].status == ArchiveStatus::Committed) {
            QVERIFY(expected < rows.size());
            QCOMPARE(rows[expected].sample.sample_seq, i + 2);
            ++expected;
        } else {
            QCOMPARE(receipts[i].status, ArchiveStatus::Failed);
            QVERIFY(receipts[i].detail.find("closed") != std::string::npos);
        }
    }
    QCOMPARE(rows.size(), expected);
}

void DataTest::visibleWriteFailures()
{
    TestFiles files;
    QVERIFY(files.directory.isValid());
    CommandDispatchRecord command;
    command.request_id = large;
    command.run_batch_id = secondBatch;
    command.request.cmd_id = high;
    command.status_detail = "等待发送";
    const QStringList before = QSqlDatabase::connectionNames();
    auto invalid = createDataRepository(files.directory.path().toStdString());
    const PersistReceipt unopened = invalid->commit(command);
    QCOMPARE(unopened.status, ArchiveStatus::Failed);
    QCOMPARE(unopened.request_id, large);
    QVERIFY(!unopened.detail.empty());
    // The failed initialization must reach both queues and release the
    // registered connection even while the repository is still alive.
    try {
        invalid->history({});
        QFAIL("Read succeeded after SQLite initialization failed");
    } catch (const std::runtime_error &error) {
        QCOMPARE(std::string(error.what()), "fdm_data read failed: " + unopened.detail);
    }
    QCOMPARE(QSqlDatabase::connectionNames(), before);
    QCOMPARE(invalid->saveRule(AlarmRule {}).status, ArchiveStatus::Failed);
    QCOMPARE(invalid->commit(sample(1, 1)).status, ArchiveStatus::Failed);
    invalid->close();

    auto repository = files.open();
    QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
    const auto original = sample(1, high);
    QCOMPARE(repository->commit(original).status, ArchiveStatus::Committed);
    Inspection inspection(files.database);
    QVERIFY(inspection.db.open());
    QSqlQuery query(inspection.db);
    QVERIFY(query.exec("CREATE TRIGGER reject_command BEFORE UPDATE ON commands "
                       "BEGIN SELECT RAISE(ABORT, 'command rejected in test'); END"));
    QVERIFY(query.exec("CREATE TRIGGER reject_conflict BEFORE INSERT ON telemetry_conflicts "
                       "BEGIN SELECT RAISE(ABORT, 'conflict rejected in test'); END"));
    command.lifecycle = CommandLifecycle::SentPending;
    const PersistReceipt refused = repository->commit(command);
    QCOMPARE(refused.status, ArchiveStatus::Failed);
    QCOMPARE(refused.request_id, large);
    QVERIFY(refused.detail.find("command rejected in test") != std::string::npos);
    repository->close();
    repository = files.open();
    const auto commands = repository->commands({});
    QCOMPARE(commands.size(), 1u);
    QCOMPARE(commands[0].lifecycle, CommandLifecycle::NotSent);
    QCOMPARE(commands[0].archive_status, ArchiveStatus::Committed);
    QCOMPARE(commands[0].status_detail, std::string("等待发送"));

    DeviceVisualState conflict = original;
    conflict.source = SampleSource::Backfill;
    conflict.sample.device_version++;
    const PersistReceipt lostEvidence = repository->commit(conflict);
    QCOMPARE(lostEvidence.status, ArchiveStatus::Failed);
    QVERIFY(lostEvidence.detail.find("conflict rejected in test") != std::string::npos);
    const auto rows = repository->history({});
    QCOMPARE(rows.size(), 1u);
    checkState(rows.front(), original);
    QCOMPARE(repository->commit(sample(2, large)).status, ArchiveStatus::Committed);
}

static void expectReadFailures(const IDataReadRepository &view)
{
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, view.history({}));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, view.alarms({}));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, view.rules());
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, view.commands({}));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, view.tasks({}));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, view.statistics({}));
}

void DataTest::readFailuresAndEmptyDatabase()
{
    TestFiles files;
    auto repository = files.open();
    QVERIFY(repository->history({}).empty());
    QVERIFY(repository->alarms({}).empty());
    QVERIFY(repository->rules().empty());
    QVERIFY(repository->commands({}).empty());
    QVERIFY(repository->tasks({}).empty());
    const auto empty = repository->statistics({});
    QCOMPARE(empty.observed_ms, 0u);
    QCOMPARE(empty.completed_jobs, 0u);
    QVERIFY(empty.top_faults.empty());

    const std::string target = files.directory.filePath("empty.csv").toStdString();
    QVERIFY(repository->exportHistory({}, target));
    repository->close();
    expectReadFailures(*repository);
    QVERIFY(!repository->exportHistory({}, target));
    QCOMPARE(repository->commit(sample(1, 1)).status, ArchiveStatus::Failed);

    auto invalid = createDataRepository(files.directory.path().toStdString());
    expectReadFailures(*invalid);
    QVERIFY(!invalid->exportHistory({}, target));
    QCOMPARE(invalid->saveRule(AlarmRule {}).status, ArchiveStatus::Failed);

    repository = files.open();
    QVERIFY(repository->rules().empty());
    Inspection inspection(files.database);
    QVERIFY(inspection.db.open());
    QSqlQuery query(inspection.db);
    QVERIFY(query.exec("ALTER TABLE rules RENAME TO unavailable_rules"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, repository->rules());
}

void DataTest::corruptRows_data()
{
    QTest::addColumn<QString>("table");
    QTest::addColumn<QString>("column");
    QTest::addColumn<QString>("expression");
    const auto bad = [](const char *name, const char *table, const char *column, const char *value) {
        QTest::newRow(name) << QString(table) << QString(column) << QString(value);
    };
    bad("bad-digest", "commands", "param_digest", "'zz' || param_digest");
    bad("invalid-digest-digit", "commands", "param_digest", "'g' || substr(param_digest, 2)");
    bad("short-digest", "commands", "param_digest", "'ff'");
    bad("bad-params", "commands", "params", "'abxz'");
    bad("odd-params", "commands", "params", "'abc'");
    bad("non-numeric", "commands", "cmd_id", "'not-a-number'");
    bad("too-large-u64", "commands", "request_id", "'18446744073709551616'");
    bad("enum-wrap", "commands", "target_scope", "257");
    bad("enum-min", "commands", "cmd_type", "0");
    bad("negative-u32", "alarms", "reminder_count", "-1");
    bad("not-bool", "alarms", "acknowledged", "2");
    bad("too-large-i64", "rules", "threshold_value", "9223372036854775808");
    bad("too-large-u32", "rules", "rule_version", "4294967296");
    bad("enum-count", "rules", "field", "15");
    bad("bad-batch", "telemetry_samples", "run_batch_id", "'xz' || run_batch_id");
    bad("invalid-batch-digit", "telemetry_samples", "run_batch_id", "'_' || substr(run_batch_id, 2)");
    bad("negative-u64", "telemetry_samples", "sample_seq", "'-1'");
    bad("not-canonical", "telemetry_samples", "process_time_ms", "'01'");
    bad("not-integer", "telemetry_samples", "device_version", "3.5");
    bad("too-large-u16", "telemetry_samples", "progress_centi_pct", "65536");
    bad("too-small-i32", "telemetry_samples", "bed_temperature_centi_c", "-2147483649");
    bad("bad-source", "telemetry_samples", "source", "99");
    bad("bad-state", "task_terminals", "state", "37");
    bad("bad-job", "task_terminals", "job_id", "' '");
}

void DataTest::corruptRows()
{
    QFETCH(QString, table);
    QFETCH(QString, column);
    QFETCH(QString, expression);
    TestFiles files;
    auto repository = files.open();
    CommandDispatchRecord command;
    command.request.cmd_id = high;
    QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(sample(1, 10)).status, ArchiveStatus::Committed);
    QCOMPARE(repository->commit(AlarmRecord {}).status, ArchiveStatus::Committed);
    QCOMPARE(repository->saveRule(AlarmRule {}).status, ArchiveStatus::Committed);
    const TaskTerminalRecord task {firstBatch, 37, large, 1, 7, 10, TaskTerminalState::Completed};
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);

    Inspection inspection(files.database);
    QVERIFY(inspection.db.open());
    QSqlQuery query(inspection.db);
    QVERIFY(query.exec("UPDATE " + table + " SET " + column + " = " + expression));
    QCOMPARE(query.numRowsAffected(), 1);
    try {
        if (table == "commands") {
            repository->commands({});
        } else if (table == "alarms") {
            repository->alarms({});
        } else if (table == "rules") {
            repository->rules();
        } else if (table == "task_terminals") {
            repository->tasks({});
        } else {
            repository->history({});
        }
        QFAIL("Corrupt row did not raise a read error");
    } catch (const std::runtime_error &error) {
        QVERIFY2(QString::fromUtf8(error.what()).contains(column), error.what());
    }
    if (table == "telemetry_samples" || table == "task_terminals") {
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, repository->statistics({}));
        if (table == "telemetry_samples") {
            const QString target = files.directory.filePath("bad.csv");
            QVERIFY(!repository->exportHistory({}, target.toStdString()));
            QVERIFY(!QFile::exists(target));
        }
    }
}

void DataTest::acknowledgementIsMonotonic()
{
    TestFiles files;
    auto repository = files.open();
    AlarmRecord alarm;
    alarm.run_batch_id = firstBatch;
    alarm.event_id = high;
    alarm.device_id = 37;
    alarm.raised_utc_ms = 100;
    AlarmRecord stale = alarm;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    alarm.acknowledged = true;
    QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
    stale.phase = AlarmPhase::RecoveredPhysical;
    stale.ended_utc_ms = 200;
    QCOMPARE(repository->commit(stale).status, ArchiveStatus::Committed);
    repository->close();
    repository = files.open();
    const auto events = repository->alarms({});
    QCOMPARE(events.size(), 1u);
    QVERIFY(events.front().acknowledged);
    QCOMPARE(events.front().phase, AlarmPhase::RecoveredPhysical);
    QCOMPARE(events.front().ended_utc_ms, 200u);
}

void DataTest::canceledTaskWins()
{
    TestFiles files;
    auto repository = files.open();
    const TaskTerminalRecord canceled {firstBatch, 37, high, 11, large, 500, TaskTerminalState::Canceled};
    QCOMPARE(repository->commit(canceled).status, ArchiveStatus::Committed);
    const TaskTerminalRecord late {firstBatch, 37, high, 12, 0, 600, TaskTerminalState::Completed};
    QCOMPARE(repository->commit(late).status, ArchiveStatus::Committed);
    repository->close();
    repository = files.open();
    const auto rows = repository->tasks({});
    QCOMPARE(rows.size(), 1u);
    QCOMPARE(rows[0].state, TaskTerminalState::Canceled);
    QCOMPARE(rows[0].sample_seq, canceled.sample_seq);
    QCOMPARE(rows[0].cmd_id, canceled.cmd_id);
    QCOMPARE(rows[0].ended_utc_ms, canceled.ended_utc_ms);
    const auto stats = repository->statistics({});
    QCOMPARE(stats.completed_jobs, 0u);
    QCOMPARE(stats.canceled_jobs, 1u);
}

void DataTest::atomicCommandArchive()
{
    TestFiles files;
    auto repository = files.open();
    QVERIFY(repository->commands({}).empty());
    {
        // Reject any intermediate Pending write, even if a second statement would fix it.
        Inspection inspection(files.database);
        QVERIFY(inspection.db.open());
        QSqlQuery query(inspection.db);
        for (const QString &op : QStringList {"INSERT", "UPDATE"}) {
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TRIGGER require_committed_%1 BEFORE %1 ON commands "
                "WHEN NEW.archive_status <> %2 BEGIN SELECT RAISE(ABORT, 'not committed'); END")
                .arg(op).arg(static_cast<int>(ArchiveStatus::Committed))));
        }
    }
    const std::array<CommandLifecycle, 4> states {
        CommandLifecycle::SentPending, CommandLifecycle::Concluded,
        CommandLifecycle::Concluded, CommandLifecycle::UnknownStopped
    };
    for (std::size_t i = 0; i < states.size(); ++i) {
        CommandDispatchRecord command;
        command.request_id = high + i;
        command.request.cmd_id = large + i;
        command.run_batch_id = firstBatch;
        command.lifecycle = CommandLifecycle::SentPending;
        QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
        if (i != 0) {
            command.lifecycle = states[i];
            command.archive_status = ArchiveStatus::Failed;
            command.status_detail = i == 2 ? "对账结论" : "终态";
            if (states[i] == CommandLifecycle::Concluded) {
                command.exec_status = CommandExecStatus::Executed;
                command.has_evidence = true;
                command.evidence.cmd_id = command.request.cmd_id;
                command.evidence.exec_status = command.exec_status;
            }
            QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
        }
    }
    repository->close();
    repository = files.open();
    const auto commands = repository->commands({});
    QCOMPARE(commands.size(), states.size());
    for (std::size_t i = 0; i < commands.size(); ++i) {
        QCOMPARE(commands[i].archive_status, ArchiveStatus::Committed);
        QCOMPARE(commands[i].lifecycle, states[i]);
        QCOMPARE(commands[i].request_id, high + i);
    }
    QCOMPARE(commands[2].status_detail, std::string("对账结论"));
    HistoryQueryFilter pending;
    pending.only_pending_commands = true;
    const auto open = repository->commands(pending);
    QCOMPARE(open.size(), 1u);
    QCOMPARE(open[0].archive_status, ArchiveStatus::Committed);
}

void DataTest::backfillDuration_data()
{
    QTest::addColumn<bool>("offline");
    QTest::addColumn<bool>("stale");
    QTest::addColumn<int>("observed");
    QTest::addColumn<int>("printing");
    QTest::newRow("online") << false << false << 500 << 400;
    QTest::newRow("offline") << true << false << 200 << 100;
    QTest::newRow("unknown") << false << true << 200 << 100;
}

void DataTest::backfillDuration()
{
    QFETCH(bool, offline);
    QFETCH(bool, stale);
    QFETCH(int, observed);
    QFETCH(int, printing);
    TestFiles files;
    auto repository = files.open();
    // If 3 and 4 lack online evidence, only [1,2) and [5,6) are observed.
    for (int i = 1; i <= 6; ++i) {
        DeviceVisualState row = sample(i, i * 10);
        row.sample.process_time_ms = i * 100;
        if (i == 3 || i == 4) {
            row.source = SampleSource::Backfill;
            row.offline = offline;
            row.data_stale = stale;
        }
        if (i == 5) {
            row.sample.device_state = DeviceState::Idle;
        }
        QCOMPARE(repository->commit(row).status, ArchiveStatus::Committed);
    }
    const StatsSummary stats = repository->statistics({});
    QCOMPARE(stats.observed_ms, static_cast<std::uint64_t>(observed));
    QCOMPARE(stats.printing_ms, static_cast<std::uint64_t>(printing));
    QCOMPARE(stats.consumed_mg, 90u);
}

void DataTest::snapshotOnlineEvidence()
{
    TestFiles files;
    auto repository = files.open();
    for (const auto source : {SampleSource::Live, SampleSource::Backfill}) {
        const std::uint32_t device = source == SampleSource::Live ? 1 : 2;
        DeviceVisualState first = sample(1, 100, device);
        first.source = SampleSource::Snapshot;
        first.data_stale = true;
        first.sample.process_time_ms = 100;
        DeviceVisualState next = sample(2, 200, device);
        next.sample.process_time_ms = 200;
        QCOMPARE(repository->commit(first).status, ArchiveStatus::Committed);
        QCOMPARE(repository->commit(next).status, ArchiveStatus::Committed);
        HistoryQueryFilter filter;
        filter.device_id = device;
        QCOMPARE(repository->statistics(filter).observed_ms, 0u);
        DeviceVisualState confirmed = first;
        confirmed.source = source;
        confirmed.data_stale = false;
        confirmed.sample.recv_real_utc_ms++;
        const auto result = repository->commit(confirmed);
        QCOMPARE(result.status, ArchiveStatus::Committed);
        QVERIFY(result.detail.empty());
        const auto rows = repository->history(filter);
        QCOMPARE(rows.size(), 2u);
        QVERIFY(!rows[0].data_stale && !rows[0].offline);
        QCOMPARE(rows[0].source, SampleSource::Snapshot);
        QCOMPARE(rows[0].sample, first.sample);
        const auto stats = repository->statistics(filter);
        QCOMPARE(stats.observed_ms, 100u);
        QCOMPARE(stats.printing_ms, 100u);
        QCOMPARE(stats.consumed_mg, 30u);
    }

    // Even a matching, fresh backfill cannot replace a live row or contradict
    // an explicit outage. The online upgrade applies only to unknown evidence.
    for (const auto source : {SampleSource::Live, SampleSource::Snapshot}) {
        const std::uint32_t device = source == SampleSource::Live ? 3 : 4;
        DeviceVisualState original = sample(1, 100, device);
        original.source = source;
        original.data_stale = true;
        original.offline = source == SampleSource::Snapshot;
        QCOMPARE(repository->commit(original).status, ArchiveStatus::Committed);
        DeviceVisualState later = original;
        later.source = SampleSource::Backfill;
        later.offline = false;
        later.data_stale = false;
        QCOMPARE(repository->commit(later).status, ArchiveStatus::Committed);
        HistoryQueryFilter filter;
        filter.device_id = device;
        const auto rows = repository->history(filter);
        QCOMPARE(rows.size(), 1u);
        checkState(rows[0], original);
    }
}

void DataTest::writesDuringExport()
{
    TestFiles files;
    auto repository = files.open();
    QCOMPARE(repository->commit(sample(1, 1)).status, ArchiveStatus::Committed);
    Inspection inspection(files.database);
    QVERIFY(inspection.db.open());
    QSqlQuery probe(inspection.db);
    // Populate a long export in one fixture statement. table_info omits the
    // generated time column, so each clone differs only by its sequence.
    QVERIFY(probe.exec("PRAGMA table_info(telemetry_samples)"));
    QStringList columns;
    QStringList values;
    while (probe.next()) {
        const QString column = probe.value(1).toString();
        columns << column;
        values << (column == "sample_seq" ? "CAST(n AS TEXT)" : column);
    }
    constexpr int seed = 20000;
    const QString populate = QStringLiteral(
        "WITH RECURSIVE seq(n) AS (VALUES(2) UNION ALL SELECT n+1 FROM seq WHERE n < %1) "
        "INSERT INTO telemetry_samples (%2) SELECT %3 FROM telemetry_samples CROSS JOIN seq "
        "WHERE sample_seq='1'").arg(seed).arg(columns.join(','), values.join(','));
    QVERIFY2(probe.exec(populate), qPrintable(probe.lastError().text()));
    QCOMPARE(probe.numRowsAffected(), seed - 1);

    const QString target = files.directory.filePath("长导出.csv");
    std::latch started(1);
    auto exporting = std::async(std::launch::async, [&] {
        started.count_down();
        return repository->exportHistory({}, target.toStdString());
    });
    started.wait();
    int visibleBeforePublish = seed;
    int committed = 0;
    for (int i = 1; i <= 128 && !QFile::exists(target); ++i) {
        const auto receipt = repository->commit(sample(seed + i, seed + i));
        QVERIFY2(receipt.status == ArchiveStatus::Committed, receipt.detail.c_str());
        ++committed;
        QVERIFY(probe.exec("SELECT COUNT(*) FROM telemetry_samples"));
        QVERIFY(probe.next());
        const int visible = probe.value(0).toInt();
        probe.finish();
        QCOMPARE(visible, seed + committed);
        if (!QFile::exists(target)) {
            visibleBeforePublish = visible;
        }
    }
    QVERIFY(exporting.get());
    QFile csv(target);
    QVERIFY(csv.open(QIODevice::ReadOnly));
    const qsizetype exported = csv.readAll().count('\n') - 1;
    QVERIFY(exported >= seed);
    // Subtract writes included in the CSV snapshot. Only commits after that
    // snapshot AND independently visible before QSaveFile publishes count.
    qInfo() << "WAL export rows" << exported << "visible before publish" << visibleBeforePublish
            << "overlapping commits" << visibleBeforePublish - exported;
    QVERIFY(visibleBeforePublish - exported >= 2);
    QCOMPARE(repository->history({}).size(), static_cast<std::size_t>(seed + committed));
    QVERIFY(probe.exec("PRAGMA wal_checkpoint(TRUNCATE)"));
    QVERIFY(probe.next());
    QCOMPARE(probe.value(0).toInt(), 0);
}

void DataTest::readAfterWrite_data()
{
    QTest::addColumn<bool>("memory");
    QTest::newRow("file-wal") << false;
    QTest::newRow("memory") << true;
}

void DataTest::readAfterWrite()
{
    QFETCH(bool, memory);
    TestFiles files;
    const QStringList before = QSqlDatabase::connectionNames();
    auto repository = memory ? createDataRepository(":memory:") : files.open();
    const IDataReadRepository &view = *repository;
    QVERIFY(view.history({}).empty());
    QCOMPARE(QSqlDatabase::connectionNames().size(), before.size() + (memory ? 1 : 2));

    DeviceVisualState first = sample(1, 100);
    first.sample.process_time_ms = 100;
    QCOMPARE(repository->commit(first).status, ArchiveStatus::Committed);
    const auto rows = view.history({});
    QCOMPARE(rows.size(), 1u);
    checkState(rows.front(), first);
    DeviceVisualState next = sample(2, 200);
    next.sample.process_time_ms = 200;
    QCOMPARE(repository->commit(next).status, ArchiveStatus::Committed);
    QCOMPARE(view.statistics({}).printing_ms, 100u);
    QCOMPARE(repository->commit(next).status, ArchiveStatus::Committed);
    next.sample.device_version++;
    QCOMPARE(repository->commit(next).detail, std::string("conflict"));
    QCOMPARE(view.statistics({}).consumed_mg, 30u);

    AlarmRule rule;
    rule.rule_id = high;
    for (std::uint32_t version : {1u, 2u}) {
        rule.rule_version = version;
        QCOMPARE(repository->saveRule(rule).status, ArchiveStatus::Committed);
        const auto rules = view.rules();
        QCOMPARE(rules.size(), 1u);
        QCOMPARE(rules.front().rule_version, version);
    }
    AlarmRecord alarm;
    alarm.run_batch_id = firstBatch;
    alarm.event_id = high;
    alarm.rule_id = rule.rule_id;
    for (bool acknowledge : {false, true}) {
        alarm.acknowledged = acknowledge;
        QCOMPARE(repository->commit(alarm).status, ArchiveStatus::Committed);
        const auto alarms = view.alarms({});
        QCOMPARE(alarms.size(), 1u);
        QCOMPARE(alarms.front().acknowledged, acknowledge);
    }

    CommandDispatchRecord command;
    command.run_batch_id = firstBatch;
    command.request.cmd_id = large;
    command.lifecycle = CommandLifecycle::SentPending;
    HistoryQueryFilter pending;
    pending.only_pending_commands = true;
    QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
    QCOMPARE(view.commands(pending).size(), 1u);
    command.lifecycle = CommandLifecycle::Concluded;
    QCOMPARE(repository->commit(command).status, ArchiveStatus::Committed);
    QVERIFY(view.commands(pending).empty());
    const TaskTerminalRecord task {firstBatch, 37, high, 2, large, 200, TaskTerminalState::Completed};
    QCOMPARE(repository->commit(task).status, ArchiveStatus::Committed);
    QCOMPARE(view.tasks({}).size(), 1u);
    QCOMPARE(view.statistics({}).completed_jobs, 1u);

    const QString path = files.directory.filePath("写后立即导出.csv");
    QVERIFY(view.exportHistory({}, path.toStdString()));
    QFile csv(path);
    QVERIFY(csv.open(QIODevice::ReadOnly));
    QCOMPARE(csv.readAll().count('\n'), 3);
    repository->close();
    QCOMPARE(QSqlDatabase::connectionNames(), before);
    expectReadFailures(view);
    QVERIFY(!view.exportHistory({}, path.toStdString()));
    QCOMPARE(repository->saveRule(rule).status, ArchiveStatus::Failed);
}

void DataTest::closeBothQueues_data()
{
    QTest::addColumn<bool>("invalid");
    QTest::newRow("file-wal") << false;
    QTest::newRow("open-error") << true;
}

void DataTest::closeBothQueues()
{
    QFETCH(bool, invalid);
    TestFiles files;
    const QStringList before = QSqlDatabase::connectionNames();
    const auto path = (invalid ? files.directory.path() : files.database).toStdString();
    auto repository = createDataRepository(path);
    if (!invalid) {
        QCOMPARE(repository->commit(sample(1, 1)).status, ArchiveStatus::Committed);
        QVERIFY(QFile::exists(files.database + "-wal"));
        QVERIFY(QFile::exists(files.database + "-shm"));
    }
    constexpr int pairs = 6;
    std::latch ready(2 * pairs);
    std::atomic<int> errors {0};
    std::atomic<int> committed {0};
    std::vector<std::thread> callers;
    for (int i = 0; i < pairs; ++i) {
        callers.emplace_back([&, i] {
            ready.count_down();
            try {
                const auto receipt = repository->commit(sample(i + 2, i + 2));
                if (receipt.status == ArchiveStatus::Committed && !invalid) {
                    ++committed;
                } else if (receipt.status != ArchiveStatus::Failed || receipt.detail.empty()
                           || (!invalid && receipt.detail.find("closed") == std::string::npos)) {
                    ++errors;
                }
            } catch (...) {
                ++errors;
            }
        });
        callers.emplace_back([&, i] {
            ready.count_down();
            try {
                const bool found = i % 2 == 0 ? !repository->history({}).empty()
                                              : repository->statistics({}).consumed_mg >= 15;
                if (invalid || !found) {
                    ++errors;
                }
            } catch (const std::runtime_error &error) {
                const std::string message = error.what();
                if (message.empty() || (!invalid && message.find("closed") == std::string::npos)) {
                    ++errors;
                }
            } catch (...) {
                ++errors;
            }
        });
    }
    ready.wait();
    std::thread otherCloser([&] { repository->close(); });
    repository->close();
    otherCloser.join();
    for (auto &caller : callers) {
        caller.join();
    }
    QCOMPARE(errors.load(), 0);
    QCOMPARE(QSqlDatabase::connectionNames(), before);
    expectReadFailures(*repository);
    QCOMPARE(repository->commit(sample(20, 20)).status, ArchiveStatus::Failed);
    if (!invalid) {
        // The last writable connection must finish WAL cleanup before reopening.
        QVERIFY(!QFile::exists(files.database + "-wal"));
        QVERIFY(!QFile::exists(files.database + "-shm"));
        repository = files.open();
        QCOMPARE(repository->history({}).size(), static_cast<std::size_t>(1 + committed.load()));
    } else {
        // Close immediately, even if the writer has not published its open error yet.
        repository = createDataRepository(path);
        repository->close();
        QCOMPARE(QSqlDatabase::connectionNames(), before);
    }
}

QTEST_GUILESS_MAIN(DataTest)
#include "test_data.moc"

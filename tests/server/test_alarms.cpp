#include "harness.h"

#include "alarms.h"

#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <stdexcept>
#include <thread>

namespace fdm::server::test {

static AlarmRule hotRule()
{
    AlarmRule rule;
    rule.rule_id = 1;
    rule.rule_version = 4;
    return rule;
}

void ServerTests::shortExcursion_data()
{
    QTest::addColumn<int>("speed");
    QTest::newRow("1x") << 100;
    QTest::newRow("10x") << 1000;
}

void ServerTests::shortExcursion()
{
    QFETCH(int, speed);
    Fixture f;
    QVERIFY(f.connectBoth());
    QVERIFY(f.ctrl.beat({1, 2}, speed));
    QTRY_COMPARE(f.health().speed_multiplier_centi, static_cast<unsigned>(speed));
    std::vector<TelemetrySample> block;
    for (int t = 0; t <= 10; ++t) {
        const bool hot = t >= 3 && t < 7;
        auto sample = reading(t + 1, t * 1000, hot ? 27000 : 26000);
        sample.fault_mask = hot ? faultMask(FaultBit::HotendOverTemperature) : 0;
        block.push_back(sample);
        if (speed == 100 || t == 10) {
            QVERIFY(f.data.live(block));
            block.clear();
        }
    }
    QTRY_COMPARE(f.repo.history().size(), 13u);
    const auto events = f.repo.alarms();
    QCOMPARE(events.size(), 2u);
    QCOMPARE(events[0].last_reminded_process_ms, 3000u);
    QCOMPARE(events[1].last_reminded_process_ms, 6000u);
    for (const auto &event : events) {
        QCOMPARE(event.phase, Phase::RecoveredPhysical);
        QVERIFY(!event.acknowledged);
        QVERIFY(event.ended_utc_ms >= event.raised_utc_ms);
    }
    {
        std::lock_guard guard(f.repo.lock);
        QCOMPARE(f.repo.changes.size(), 4u);
        QCOMPARE(f.repo.changes[0].phase, Phase::Active);
        QCOMPARE(f.repo.changes[1].phase, Phase::Active);
    }
    QTRY_COMPARE(f.view().sample.sample_seq, 11u);
    QCOMPARE(f.view().unacknowledged_count, 2u);
    QCOMPARE(f.view().highest_unacknowledged, AlarmSeverity::Critical);
    QCOMPARE(f.view().active_fault_mask, 0u);
    QCOMPARE(f.controller->acknowledge(batchA, events[1].event_id).status, ArchiveStatus::Committed);
    QTRY_COMPARE(f.view().unacknowledged_count, 1u);
    QCOMPARE(f.view().highest_unacknowledged, AlarmSeverity::Warning);
    QVERIFY(f.repo.alarms()[1].acknowledged);
}

void ServerTests::suppression_data()
{
    QTest::addColumn<int>("speed");
    QTest::addColumn<int>("last");
    QTest::newRow("1x-43") << 100 << 43;
    QTest::newRow("10x-43") << 1000 << 43;
    QTest::newRow("1x-boundary") << 100 << 33;
    QTest::newRow("10x-boundary") << 1000 << 33;
}

void ServerTests::suppression()
{
    QFETCH(int, speed);
    QFETCH(int, last);
    Fixture f;
    f.repo.limits = {hotRule()};
    QVERIFY(f.connectBoth());
    QVERIFY(f.ctrl.beat({1, 2}, speed));
    QTRY_COMPARE(f.health().speed_multiplier_centi, static_cast<unsigned>(speed));
    QVERIFY(f.data.live({reading(1, 3000, 28000), reading(2, 4000), reading(3, 13000, 28000),
                         reading(4, 14000), reading(5, last * 1000, 28000), reading(6, 45000),
                         reading(1, 13000, 28000, 2)}));
    QTRY_COMPARE(f.repo.alarms().size(), 4u);
    const auto events = f.repo.alarms();
    QCOMPARE(events[0].reminder_count, 1u);
    QCOMPARE(events[1].reminder_count, 0u);
    QCOMPARE(events[2].reminder_count, 1u);
    QCOMPARE(events[2].last_reminded_process_ms, static_cast<unsigned>(last * 1000));
    QCOMPARE(events[3].reminder_count, 1u);
    QCOMPARE(events[3].device_id, 2u);
    QTRY_COMPARE(f.view().unacknowledged_count, 3u);
}

void ServerTests::realReminderRestart()
{
    AlarmBook book;
    const auto link = initialRules(fleet()).back();
    QCOMPARE(link.clock, AlarmClock::Real);
    book.install(link);
    book.select(batchA, 100000);
    DeviceVisualState state;
    state.sample.device_id = 1;
    state.run_batch_id = batchA;
    for (unsigned ms : {5000u, 15000u, 35000u}) {
        state.offline = true;
        book.communication(state, ms, 100000 + ms);
        state.offline = false;
        book.communication(state, ms + 1, 100001 + ms);
    }
    const auto changes = book.takeChanges();
    QCOMPARE(changes.size(), 6u);
    QCOMPARE(changes[0].reminder_count, 1u);
    QCOMPARE(changes[2].reminder_count, 0u);
    QCOMPARE(changes[4].reminder_count, 1u);
    QCOMPARE(changes[4].last_reminded_real_utc_ms, 135000u);
    AlarmBook restarted;
    restarted.install(link);
    restarted.restore({changes.back()});
    restarted.select(batchA, 136000);
    state.offline = true;
    restarted.communication(state, 5000, 141000);
    const auto restored = restarted.takeChanges();
    QCOMPARE(restored.size(), 2u);
    QVERIFY(restored.front().remind_anchor_unknown_after_restart);
    QCOMPARE(restored.back().event_id, 4u);
    QCOMPARE(restored.back().last_reminded_real_utc_ms, 141000u);
}

void ServerTests::ruleBoundaryAndMissing()
{
    Fixture f;
    auto rule = hotRule();
    f.repo.limits = initialRules(f.config);
    f.repo.limits[0] = rule;
    f.repo.limits[2].rate_threshold_per_s = 10000;
    QVERIFY(f.connectBoth());
    auto hot = reading(1, 1000, 28000);
    hot.fault_mask = faultMask(FaultBit::HotendOverTemperature);
    QVERIFY(f.data.live({hot}));
    QTRY_COMPARE(f.repo.alarms().size(), 1u);
    QCOMPARE(f.controller->acknowledge(batchA, 1).status, ArchiveStatus::Committed);
    QTRY_COMPARE(f.view().unacknowledged_count, 0u);
    QCOMPARE(f.view().active_fault_mask, hot.fault_mask);
    QCOMPARE(f.repo.alarms().front().phase, Phase::Active);
    rule.threshold_value = 30000;
    rule.severity = AlarmSeverity::Critical;
    QCOMPARE(f.controller->updateRule(rule).status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.alarms().front().phase, Phase::Active);
    QVERIFY(f.data.live({reading(2, 2000, 28000)}));
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::InvalidatedByRuleChange);
    const auto ended = f.repo.alarms().front();
    QCOMPARE(ended.rule_version, 4u);
    QCOMPARE(ended.effective_threshold, 26500);
    QCOMPARE(ended.severity, AlarmSeverity::Warning);
    QTRY_COMPARE(f.view().effective_rule_version, 5u);

    f.repo.failSave = true;
    rule.threshold_value = 40000;
    QCOMPARE(f.controller->updateRule(rule).status, ArchiveStatus::Failed);
    QVERIFY(f.data.live({reading(3, 3000, 32000)}));
    QTRY_COMPARE(f.repo.alarms().size(), 2u);
    QCOMPARE(f.repo.alarms()[1].effective_threshold, 30000);
    auto missing = reading(4, 4000);
    missing.field_states.set(TelemetryFieldIndex::HotendTemperature, FieldStatus::Missing);
    QVERIFY(f.data.live({missing, reading(5, 5000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 5u);
    QCOMPARE(f.repo.alarms()[1].phase, Phase::Active);
    QVERIFY(f.data.live({reading(6, 6000)}));
    QTRY_COMPARE(f.repo.alarms()[1].phase, Phase::RecoveredPhysical);

    Fixture windows;
    auto duration = hotRule();
    duration.rule_id = 2;
    duration.kind = AlarmRuleKind::Sustained;
    auto slope = hotRule();
    slope.rule_id = 3;
    slope.kind = AlarmRuleKind::RateOfChange;
    windows.repo.limits = initialRules(windows.config);
    windows.repo.limits[0].threshold_value = 50000;
    windows.repo.limits[1] = duration;
    windows.repo.limits[2] = slope;
    QVERIFY(windows.connectBoth());
    QVERIFY(windows.data.live({reading(1, 0, 27000), reading(2, 2500, 27000)}));
    QTRY_COMPARE(windows.view().sample.sample_seq, 2u);
    QCOMPARE(windows.controller->updateRule(duration).status, ArchiveStatus::Committed);
    QCOMPARE(windows.controller->updateRule(slope).status, ArchiveStatus::Committed);
    QVERIFY(windows.data.live({reading(3, 3000, 30000), missing, reading(5, 5000, 33000),
                               reading(6, 7000, 33000)}));
    QTRY_COMPARE(windows.view().sample.sample_seq, 6u);
    QVERIFY(windows.repo.alarms().empty());
    QVERIFY(windows.data.live({reading(7, 8000, 35000)}));
    QTRY_COMPARE(windows.repo.alarms().size(), 2u);
    QCOMPARE(windows.repo.alarms()[1].effective_threshold, 1500);
}

void ServerTests::failedAcknowledgement()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QVERIFY(f.data.live({reading(1, 1000, 28000)}));
    QTRY_COMPARE(f.view().unacknowledged_count, 1u);
    f.repo.failAck = true;
    QCOMPARE(f.controller->acknowledge(batchA, 1).status, ArchiveStatus::Failed);
    QTRY_VERIFY(f.health().storage_degraded);
    QVERIFY(f.data.live({reading(2, 2000)}));
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::RecoveredPhysical);
    QVERIFY(!f.repo.alarms().front().acknowledged);
    QTRY_COMPARE(f.view().sample.sample_seq, 2u);
    QCOMPARE(f.view().unacknowledged_count, 1u);
    f.repo.failAck = false;
    QCOMPARE(f.controller->acknowledge(batchA, 1).status, ArchiveStatus::Committed);
    QTRY_COMPARE(f.view().unacknowledged_count, 0u);
    QVERIFY(f.repo.alarms().front().acknowledged);
}

void ServerTests::lowMaterialAndCompletion()
{
    Fixture f;
    f.config.devices[0].low_filament_threshold_mg = 375001;
    QVERIFY(f.connectBoth());
    auto row = reading(1, 500);
    row.filament_remaining_mg = 375001;
    row.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    row.job_id = 41;
    QVERIFY(f.data.live({row}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    QVERIFY(f.repo.alarms().empty());
    row.sample_seq = 2;
    row.process_time_ms = 1000;
    row.filament_remaining_mg = 375000;
    row.job_id = 42;
    QVERIFY(f.data.live({row}));
    QTRY_COMPARE(f.repo.alarms().size(), 1u);
    QVERIFY(f.repo.tasks().empty());
    QCOMPARE(f.repo.alarms().front().effective_threshold, 375001);
    const auto rule = f.repo.rules().back();
    QCOMPARE(rule.field, TelemetryFieldIndex::RemainingFilament);
    QVERIFY(rule.trigger_below);
    row.sample_seq = 3;
    row.process_time_ms = 1500;
    row.progress_centi_pct = 10000;
    row.remaining_time_s = 0;
    QVERIFY(f.data.live({row, row}));
    QTRY_COMPARE(f.repo.tasks().size(), 1u);
    const auto task = f.repo.tasks().front();
    QCOMPARE(task.state, TaskTerminalState::Completed);
    QCOMPARE(task.job_id, 42u);
    QCOMPARE(task.sample_seq, 3u);
}

void ServerTests::editLowMaterial()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    auto rule = f.repo.rules().at(4);
    QCOMPARE(rule.field, TelemetryFieldIndex::RemainingFilament);
    rule.threshold_value = 100;
    QCOMPARE(f.controller->updateRule(rule).status, ArchiveStatus::Committed);
    auto row = reading(1, 500);
    row.filament_remaining_mg = 100;
    QVERIFY(f.data.live({row}));
    QTRY_COMPARE(f.repo.history().size(), 3u);
    QVERIFY(f.repo.alarms().empty()); // Equality never trips a below rule.
    row.sample_seq = 2;
    row.process_time_ms = 1000;
    row.filament_remaining_mg = 0;
    QVERIFY(f.data.live({row}));
    QTRY_COMPARE(f.repo.alarms().size(), 1u);
    QCOMPARE(f.repo.alarms().front().effective_threshold, 100);
    QCOMPARE(f.repo.alarms().front().rule_version, 2u);
    rule.threshold_value = 0;
    QCOMPARE(f.controller->updateRule(rule).status, ArchiveStatus::Committed);
    row.sample_seq = 3;
    row.process_time_ms = 1500;
    QVERIFY(f.data.live({row}));
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::InvalidatedByRuleChange);
}

void ServerTests::deviceRuleVersions()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    auto immediate = f.repo.rules().at(0);
    auto sustained = f.repo.rules().at(1);
    QCOMPARE(immediate.rule_version, 1u);
    QCOMPARE(sustained.rule_version, 1u);
    QVERIFY(f.data.live({reading(1, 0, 28000)}));
    QTRY_COMPARE(f.repo.alarms().size(), 1u);
    QCOMPARE(f.repo.alarms().front().rule_id, 1u);

    immediate.device_id = 1;
    immediate.threshold_value = 30000;
    auto incompatible = immediate;
    incompatible.trigger_below = true;
    QCOMPARE(f.controller->updateRule(incompatible).status, ArchiveStatus::Failed);
    QCOMPARE(f.controller->updateRule(immediate).status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.rules().back().rule_version, 2u);
    QVERIFY(f.data.live({reading(2, 2500, 28000)}));
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::InvalidatedByRuleChange);

    sustained.device_id = 1;
    sustained.threshold_value = 30000;
    QCOMPARE(f.controller->updateRule(sustained).status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.rules().back().rule_version, 2u);
    QVERIFY(f.data.live({reading(3, 3000, 31000)}));
    QTRY_COMPARE(f.repo.history().size(), 5u);
    for (const auto &event : f.repo.alarms()) {
        QVERIFY(event.rule_id != 2); // Cannot inherit the fleet timer started at 0.
    }
    QVERIFY(f.data.live({reading(4, 6000, 31000)}));
    QTRY_COMPARE(f.repo.history().size(), 6u);
    const auto last = f.repo.alarms().back();
    QCOMPARE(last.rule_id, 2u);
    QCOMPARE(last.rule_version, 2u);
    QCOMPARE(last.phase, Phase::Active);
}

void ServerTests::concurrentRuleVersions()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    auto fleet = f.repo.rules().front();
    auto local = fleet;
    local.device_id = 1;
    f.repo.blockRule = true;
    PersistReceipt a, b;
    std::jthread first([&] { a = f.controller->updateRule(fleet); });
    QVERIFY(f.repo.writeEntered.tryAcquire(1, 2000));
    QSemaphore entered, finished;
    std::jthread second([&] {
        entered.release();
        b = f.controller->updateRule(local);
        finished.release();
    });
    QVERIFY(entered.tryAcquire(1, 1000));
    const bool early = finished.tryAcquire(1, 100);
    f.repo.allowWrite.release();
    first.join();
    second.join();
    QVERIFY(!early);
    QCOMPARE(a.status, ArchiveStatus::Committed);
    QCOMPARE(b.status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.rules().front().rule_version, 2u);
    QCOMPARE(f.repo.rules().back().rule_version, 3u);
    QCOMPARE(f.controller->updateRule(fleet).status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.rules().front().rule_version, 4u);
    QCOMPARE(f.controller->updateRule(local).status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.rules().back().rule_version, 5u);
    f.controller->close();
    f.repo.limits.back().rule_version = UINT32_MAX;
    QVERIFY(f.start());
    QCOMPARE(f.controller->updateRule(fleet).status, ArchiveStatus::Failed);
    QCOMPARE(f.repo.rules().front().rule_version, 4u);
}

void ServerTests::configuredDeviceRule()
{
    Fixture f;
    f.config.devices.resize(1);
    f.config.devices[0].device_id = 37;
    f.config.devices[0].low_filament_threshold_mg = 410000;
    QVERIFY(f.start());
    QCOMPARE(f.repo.rules().size(), 7u);
    auto local = f.repo.rules().back();
    QCOMPARE(local.rule_id, 5u);
    QCOMPARE(local.device_id, 37u);
    QCOMPARE(local.rule_version, 2u);
    local.threshold_value = 420000;
    QCOMPARE(f.controller->updateRule(local).status, ArchiveStatus::Committed);
    QCOMPARE(f.repo.rules().back().rule_version, 3u);
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({37}, 100, 0, 1200000));
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({37}));
    auto sample = reading(1, 100, 23000, 37);
    sample.filament_remaining_mg = 415000;
    QVERIFY(f.data.live({sample}));
    QTRY_COMPARE(f.repo.history().size(), 2u);
    const auto events = f.repo.alarms();
    QCOMPARE(events.size(), 1u);
    QCOMPARE(events.front().rule_id, 5u);
    QCOMPARE(events.front().device_id, 37u);
    QCOMPARE(events.front().rule_version, 3u);
    QCOMPARE(events.front().effective_threshold, 420000);
    QCOMPARE(events.front().phase, Phase::Active);
    f.controller->close();
    const int saves = f.repo.saves;
    QVERIFY(f.start());
    QCOMPARE(f.repo.saves.load(), saves);
    const auto rules = f.repo.rules();
    QCOMPARE(rules.size(), 7u);
    QCOMPARE(rules.back().rule_id, 5u);
    QCOMPARE(rules.back().device_id, 37u);
    QCOMPARE(rules.back().rule_version, 3u);
    QCOMPARE(rules.back().threshold_value, 420000);
    QVERIFY(!f.health().storage_degraded);
}

void ServerTests::configuredRuleVersions()
{
    Fixture f;
    f.repo.limits = initialRules(f.config);
    f.repo.limits[4].rule_version = 8;
    auto saved = f.repo.limits[4];
    saved.device_id = 37;
    saved.rule_version = 12;
    f.repo.limits.push_back(saved);
    for (auto &device : f.config.devices) {
        device.hotend_limit_centi_c = 29000;
        device.bed_limit_centi_c = 11000;
        device.low_filament_threshold_mg = 410000;
    }
    QVERIFY(f.start());
    const auto rules = f.repo.rules();
    QCOMPARE(rules.size(), 15u);
    for (std::size_t index = 7; index < rules.size(); ++index) {
        const auto &rule = rules[index];
        const auto id = rule.rule_id;
        QVERIFY(id == 1 || id == 2 || id == 4 || id == 5);
        QCOMPARE(rule.rule_version, (id == 5 ? 12u : 1u) + rule.device_id);
    }

    Fixture overflow;
    overflow.repo.limits = initialRules(overflow.config);
    overflow.repo.limits[4].rule_version = UINT32_MAX;
    overflow.config.devices[0].low_filament_threshold_mg = 410000;
    QVERIFY(overflow.start());
    QTRY_VERIFY(overflow.health().storage_degraded);
    QCOMPARE(overflow.repo.saves.load(), 0);
}

void ServerTests::conflictingRuleEdits()
{
    Fixture f;
    f.repo.limits = initialRules(f.config);
    auto first = f.repo.limits[4];
    auto other = first;
    other.rule_id = 77;
    f.repo.limits.push_back(other); // Both IDs have a matching fleet definition.
    QVERIFY(f.start());
    first.device_id = other.device_id = 1;
    auto orphan = first;
    orphan.rule_id = 3705;
    QCOMPARE(f.controller->updateRule(orphan).status, ArchiveStatus::Failed);
    f.repo.blockRule = true;
    PersistReceipt a, b;
    std::jthread writer([&] { a = f.controller->updateRule(first); });
    QVERIFY(f.repo.writeEntered.tryAcquire(1, 2000));
    QSemaphore entered, finished;
    std::jthread contender([&] {
        entered.release();
        b = f.controller->updateRule(other);
        finished.release();
    });
    QVERIFY(entered.tryAcquire(1, 1000));
    const bool early = finished.tryAcquire(1, 100);
    f.repo.allowWrite.release();
    writer.join();
    contender.join();
    QVERIFY(!early);
    QCOMPARE(a.status, ArchiveStatus::Committed);
    QCOMPARE(b.status, ArchiveStatus::Failed);
    QCOMPARE(f.controller->updateRule(other).status, ArchiveStatus::Failed);
    QCOMPARE(f.repo.saves.load(), 1);
    QCOMPARE(f.repo.rules().back().rule_id, 5u);
    QCOMPARE(f.repo.rules().back().device_id, 1u);
}

// The standalone server target has no data component. Use a file-backed
// SQLite rule store so a new controller cannot read the old object's cache.
class SqliteRules final : public Repository {
    QString path_;

    template<class Action>
    auto query(Action action) const
    {
        const auto name = QUuid::createUuid().toString();
        const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(name); });
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path_);
        if (!db.open()) {
            throw std::runtime_error("Cannot open test rule database");
        }
        QSqlQuery sql(db);
        if (!sql.exec("CREATE TABLE IF NOT EXISTS rules (id INTEGER, device INTEGER, "
                      "version INTEGER, threshold INTEGER, PRIMARY KEY(id, device))")) {
            throw std::runtime_error("Cannot create test rule table");
        }
        return action(sql);
    }

public:
    explicit SqliteRules(const QString &path) : path_(path) {}

    PersistReceipt saveRule(const AlarmRule &rule) override
    {
        if (blockRule.exchange(false)) {
            writeEntered.release();
            if (!allowWrite.tryAcquire(1, 8000)) {
                return {ArchiveStatus::Failed, 0, "Test barrier timed out"};
            }
        }
        return query([&](QSqlQuery &sql) -> PersistReceipt {
            sql.prepare("INSERT OR REPLACE INTO rules VALUES (?, ?, ?, ?)");
            sql.addBindValue(qint64(rule.rule_id));
            sql.addBindValue(rule.device_id);
            sql.addBindValue(rule.rule_version);
            sql.addBindValue(qint64(rule.threshold_value));
            return {sql.exec() ? ArchiveStatus::Committed : ArchiveStatus::Failed, 0, {}};
        });
    }

    std::vector<AlarmRule> rules() const override
    {
        return query([](QSqlQuery &sql) {
            if (!sql.exec("SELECT id, device, version, threshold FROM rules ORDER BY device, id")) {
                throw std::runtime_error("Cannot read test rule table");
            }
            // This test changes only the threshold of a built-in rule.
            const auto defaults = initialRules(FleetInitConfig{});
            std::vector<AlarmRule> result;
            while (sql.next()) {
                auto rule = defaults.at(sql.value(0).toUInt() - 1);
                rule.device_id = sql.value(1).toUInt();
                rule.rule_version = sql.value(2).toUInt();
                rule.threshold_value = sql.value(3).toLongLong();
                result.push_back(rule);
            }
            return result;
        });
    }
};

void ServerTests::restartDuringRuleUpdate()
{
    Fixture f;
    f.config.devices.resize(1);
    f.config.devices.front().device_id = 37;
    f.options.instance = "exit-0";
    // Stop a real child first. Subsequent launches use the in-process wire
    // peer so the test can supply the exact low-material sample.
    f.options.launch = [&f, launch = parseOptions({"test"}).launch](
                           const QString &program, const QStringList &args, qint64 *pid) {
        if (++f.launches == 1) {
            return launch(program, args, pid);
        }
        *pid = QCoreApplication::applicationPid();
        return true;
    };
    const auto path = f.directory.filePath("rules.sqlite");
    auto repo = std::make_unique<SqliteRules>(path);
    auto controller = makeController(*repo, f.options);
    controller->observeHealth([&](const auto &state) {
        std::lock_guard guard(f.lock);
        f.healthState = state;
    });
    QVERIFY(controller->startSimulator(f.config));
    QTRY_VERIFY(f.health().ctrl_handshake_ready);
    const auto defaults = repo->rules();
    QCOMPARE(defaults.size(), 6u);
    auto local = defaults[4];
    QCOMPARE(local.rule_id, 5u);
    QCOMPARE(local.device_id, 0u);
    QCOMPARE(local.rule_version, 1u);
    controller->stopSimulator();
    QTRY_VERIFY(f.health().simulator_state == State::Stopped && !f.health().ctrl_handshake_ready);

    local.device_id = 37;
    local.threshold_value = 420000;
    repo->blockRule = true;
    PersistReceipt receipt;
    std::jthread edit([&] { receipt = controller->updateRule(local); });
    QVERIFY(repo->writeEntered.tryAcquire(1, 2000));
    f.config.devices.front().low_filament_threshold_mg = 410000;
    QSemaphore returned;
    bool started = false;
    std::jthread restart([&] {
        started = controller->startSimulator(f.config);
        returned.release();
    });
    const bool prompt = returned.tryAcquire(1, 1500);
    repo->allowWrite.release();
    restart.join();
    edit.join();
    QVERIFY(prompt);
    QVERIFY(!started);
    QCOMPARE(f.launches.load(), 1);
    QTRY_VERIFY(f.health().status_summary.find("存在未完成的规则更新，请稍后再启动") != std::string::npos);
    QCOMPARE(receipt.status, ArchiveStatus::Committed);
    QCOMPARE(repo->rules().back().threshold_value, 420000);
    QCOMPARE(repo->rules().back().rule_version, 2u);

    for (unsigned gen = 1; gen <= 2; ++gen) {
        if (gen == 2) {
            controller.reset();
            repo = std::make_unique<SqliteRules>(path);
            controller = makeController(*repo, f.options);
        }
        QVERIFY(controller->startSimulator(f.config));
        const auto saved = repo->rules();
        QCOMPARE(saved.size(), 7u);
        QCOMPARE(saved.back().rule_id, 5u);
        QCOMPARE(saved.back().device_id, 37u);
        QCOMPARE(saved.back().threshold_value, 420000);
        QCOMPARE(saved.back().rule_version, 2u);
        QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, gen));
        QVERIFY(f.ctrl.hello());
        QVERIFY(f.ctrl.beat({37}, 100, 0, 1200000));
        QVERIFY(f.ctrl.hello());
        QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, gen));
        QVERIFY(f.data.hello());
        QVERIFY(f.data.snapshot({37}));
        auto sample = reading(1, 500, 23000, 37);
        sample.filament_remaining_mg = 415000;
        QVERIFY(f.data.live({sample}));
        QTRY_COMPARE(repo->alarms().size(), 1u);
        const auto event = repo->alarms().front();
        QCOMPARE(event.effective_threshold, 420000);
        QCOMPARE(event.rule_version, 2u);
        controller->close();
    }
}

} // namespace fdm::server::test

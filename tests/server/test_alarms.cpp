#include "harness.h"

#include "alarms.h"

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

} // namespace fdm::server::test

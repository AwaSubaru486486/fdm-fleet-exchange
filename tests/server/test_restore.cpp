#include "harness.h"

#include "alarms.h"

namespace fdm::server::test {

static AlarmRecord oldLinkEvent()
{
    AlarmRecord event;
    event.run_batch_id = batchA;
    event.device_id = 1;
    event.event_id = 84;
    event.rule_id = 6;
    event.rule_version = 1;
    event.phase = Phase::RecoveredPhysical;
    event.clock = AlarmClock::Real;
    event.has_remind_anchor = true;
    event.last_reminded_real_utc_ms = 9000;
    event.reminder_count = 1;
    return event;
}

void ServerTests::restoreIsolation_data()
{
    QTest::addColumn<int>("failure");
    QTest::newRow("rules") << 1;
    QTest::newRow("alarms") << 2;
    QTest::newRow("pending") << 3;
    QTest::newRow("all-commands") << 4;
    QTest::newRow("tasks") << 5;
    QTest::newRow("history") << 6;
}

void ServerTests::restoreIsolation()
{
    QFETCH(int, failure);
    Fixture f;
    f.repo.failReadAt = failure;
    f.repo.events.push_back(oldLinkEvent());
    CommandDispatchRecord command;
    command.run_batch_id = batchB;
    command.request = insertJob(55);
    command.request.cmd_id = 99;
    command.lifecycle = Life::SentPending;
    f.repo.records.push_back(command);
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(f.health().ctrl_handshake_ready);
    QVERIFY(f.health().storage_degraded);
    QVERIFY(!f.health().can_dispatch_command);
    QCOMPARE(f.controller->dispatch(7, insertJob()).request.cmd_id, 0u);
    QCOMPARE(f.controller->acknowledge(batchA, 84).status, ArchiveStatus::Failed);
    QCOMPARE(f.controller->updateRule(initialRules(f.config).front()).status, ArchiveStatus::Failed);
    auto row = reading(1, 3000, 30000);
    row.job_id = 11;
    row.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    row.progress_centi_pct = 10000;
    QVERIFY(f.data.live({row}));
    QVERIFY(f.data.backfill({reading(4, 0)}));
    QVERIFY(f.data.hello());
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    QCOMPARE(f.view().unacknowledged_count, 0u);
    f.controller->close();
    QCOMPARE(f.repo.writes.load(), 0);
    QVERIFY(f.outcomes().empty());
    QCOMPARE(f.repo.records.front().lifecycle, Life::SentPending);
}

void ServerTests::bootstrapRecovery_data()
{
    QTest::addColumn<int>("stoppedAt");
    QTest::newRow("second") << 2;
    QTest::newRow("middle") << 4;
}

void ServerTests::bootstrapRecovery()
{
    QFETCH(int, stoppedAt);
    Fixture f;
    f.config.devices[0].low_filament_threshold_mg = 410000;
    const auto expected = initialRules(f.config);
    f.repo.failSaveAt = stoppedAt;
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(f.health().storage_degraded);
    QVERIFY(!f.health().can_dispatch_command);
    QCOMPARE(f.repo.saves.load(), stoppedAt);
    QCOMPARE(f.repo.rules().size(), static_cast<std::size_t>(stoppedAt - 1));
    QVERIFY(f.data.live({reading(1, 500, 30000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    QCOMPARE(f.view().effective_rule_version, 0u);
    f.controller->close();
    QVERIFY(f.repo.events.empty());

    // An earlier, already persisted rule was edited before the next start.
    f.repo.limits.front().threshold_value = 31500;
    f.repo.limits.front().rule_version = 12;
    f.repo.failSaveAt = 0;
    QVERIFY(f.start());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    QTRY_VERIFY(f.health().can_dispatch_command);
    QCOMPARE(f.repo.rules().size(), expected.size());
    QCOMPARE(f.repo.rules().front().threshold_value, 31500);
    QCOMPARE(f.repo.rules().front().rule_version, 12u);
    QCOMPARE(f.repo.rules().back().device_id, 1u);
    QCOMPARE(f.repo.rules().back().threshold_value, 410000);
    const int count = f.repo.saves.load();
    QCOMPARE(count, static_cast<int>(expected.size()) + 1);
    f.controller->close();
    QVERIFY(f.start());
    QCOMPARE(f.repo.saves.load(), count);
    QVERIFY(!f.health().storage_degraded);
    QCOMPARE(f.repo.rules().front().rule_version, 12u);
}

void ServerTests::ruleStructureConflict()
{
    Fixture f;
    auto low = initialRules(f.config).at(4);
    low.trigger_below = false;
    f.repo.limits.push_back(low);
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(f.health().storage_degraded);
    QVERIFY(f.health().status_summary.find("结构冲突") != std::string::npos);
    QCOMPARE(f.repo.saves.load(), 0);
    QCOMPARE(f.repo.rules().size(), 1u);
    QVERIFY(!f.repo.rules().front().trigger_below);
    QVERIFY(!f.health().can_dispatch_command);
}

void ServerTests::storedRuleConflict_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("legacy-3705") << 0;
    QTest::newRow("override-structure") << 1;
    QTest::newRow("duplicate-no-missing") << 2;
    QTest::newRow("conflict-with-planned") << 3;
}

void ServerTests::storedRuleConflict()
{
    QFETCH(int, mode);
    Fixture f;
    f.config.devices[0].device_id = 37;
    f.repo.limits = initialRules(f.config);
    auto local = f.repo.limits[4];
    local.device_id = 37;
    local.threshold_value = 410000;
    local.rule_version = 2;
    if (mode == 0) {
        local.rule_id = 3705;
        local.rule_version = 1;
        f.repo.events.push_back(oldLinkEvent()); // No restore-time rewrite on conflict.
    } else if (mode == 1) {
        local.trigger_below = false;
    } else {
        auto other = f.repo.limits[4];
        other.rule_id = 77;
        f.repo.limits.push_back(other);
        if (mode == 2) {
            f.repo.limits.push_back(local);
        }
        local.rule_id = 77;
    }
    f.repo.limits.push_back(local);
    const auto count = f.repo.limits.size();
    f.config.devices[0].low_filament_threshold_mg = 410000;
    f.create();
    if (mode != 3) {
        QVERIFY(f.health().storage_degraded);
    }
    QVERIFY(f.controller->startSimulator(f.config));
    QTRY_VERIFY(f.health().storage_degraded);
    QVERIFY(f.health().status_summary.find("冲突") != std::string::npos);
    if (mode == 0) {
        QVERIFY(f.health().status_summary.find("3705") != std::string::npos);
    }
    QVERIFY(!f.health().can_dispatch_command);
    QCOMPARE(f.controller->updateRule(f.repo.rules()[4]).status, ArchiveStatus::Failed);
    f.controller->close();
    QCOMPARE(f.repo.writes.load(), 0);
    QCOMPARE(f.repo.limits.size(), count);
    QCOMPARE(f.repo.limits.back().rule_id, local.rule_id);
    QCOMPARE(f.repo.limits.back().rule_version, local.rule_version);
    QCOMPARE(f.repo.limits.back().threshold_value, local.threshold_value);
    if (mode == 0) {
        QVERIFY(!f.repo.events.front().remind_anchor_unknown_after_restart);
    }
}

void ServerTests::acknowledgementBeforeHello()
{
    Fixture f;
    f.repo.events.push_back(oldLinkEvent());
    f.create();
    QCOMPARE(f.controller->acknowledge(batchA, 84).status, ArchiveStatus::Committed);
    QVERIFY(f.repo.alarms().front().acknowledged);
    QVERIFY(f.controller->startSimulator(f.config));
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat());
    QVERIFY(f.ctrl.hello());
    f.controller->close();
    QVERIFY(f.repo.alarms().front().acknowledged);
    QVERIFY(f.start());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    f.controller->close();
    const auto saved = f.repo.alarms().front();
    QVERIFY(saved.acknowledged);
    QVERIFY(saved.remind_anchor_unknown_after_restart);
    QCOMPARE(saved.phase, Phase::RecoveredPhysical);
    QCOMPARE(f.repo.changes.size(), 2u);
    QVERIFY(!f.repo.changes[0].acknowledged && f.repo.changes[1].acknowledged);
}

void ServerTests::exclusiveRestore()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QVERIFY(f.data.live({reading(1, 0, 28000)}));
    QTRY_COMPARE(f.repo.history().size(), 3u);
    const auto event = f.repo.alarms().front();
    QCOMPARE(event.phase, Phase::Active);
    const auto first = f.controller->dispatch(1, insertJob());
    QCOMPARE(first.lifecycle, Life::SentPending);
    const int writes = f.repo.writes;
    const int reads = f.repo.fullReads;

    ConsoleHealthState blocked;
    auto duplicate = makeController(f.repo, f.options);
    duplicate->observeHealth([&](const auto &state) { blocked = state; });
    QVERIFY(blocked.storage_degraded && !blocked.can_dispatch_command);
    QVERIFY(blocked.status_summary.find("同实例主控已运行，请关闭旧窗口或重开") != std::string::npos);
    QVERIFY(!duplicate->startSimulator(f.config));
    QCOMPARE(duplicate->dispatch(2, insertJob()).request.cmd_id, 0u);
    QCOMPARE(duplicate->updateRule(f.repo.rules().front()).status, ArchiveStatus::Failed);
    QCOMPARE(f.repo.writes.load(), writes);
    QCOMPARE(f.repo.fullReads.load(), reads);
    QVERIFY(f.data.live({reading(2, 500, 23000)}));
    QTRY_COMPARE(f.repo.history().size(), 4u);
    QCOMPARE(f.repo.alarms().front().phase, Phase::RecoveredPhysical);
    f.controller->close();
    const int drained = f.repo.writes;
    QVERIFY(!duplicate->startSimulator(f.config)); // No late takeover from a stale controller.
    QCOMPARE(duplicate->acknowledge(batchA, event.event_id).status, ArchiveStatus::Failed);
    duplicate->close();
    QCOMPARE(f.repo.writes.load(), drained);
    QCOMPARE(f.repo.alarms().front().phase, Phase::RecoveredPhysical);
    QVERIFY(!f.repo.alarms().front().acknowledged);

    f.create();
    QCOMPARE(f.controller->acknowledge(batchA, event.event_id).status, ArchiveStatus::Committed);
    QVERIFY(f.controller->startSimulator(f.config));
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    const auto next = f.controller->dispatch(3, insertJob());
    QCOMPARE(next.lifecycle, Life::SentPending);
    QCOMPARE(next.request.cmd_id, first.request.cmd_id + 1);
    CommandParams params;
    QVERIFY(decodeCommandParams(next.request.cmd_type, next.request.params, &params));
    QCOMPARE(std::get<InsertJobCommandParams>(params).job_id, 2u);
    QCOMPARE(f.repo.fullReads.load(), reads + 1);
}

} // namespace fdm::server::test

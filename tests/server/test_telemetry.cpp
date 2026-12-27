#include "harness.h"

#include "heartbeat_history.h"

#include <set>

namespace fdm::server::test {

static TelemetrySample finished(std::uint64_t seq, std::uint64_t job = 37)
{
    auto row = reading(seq, seq * 100);
    row.job_id = job;
    row.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    row.progress_centi_pct = 10000;
    row.remaining_time_s = 0;
    return row;
}

static bool snapshotWith(Wire &data, const TelemetrySample &first)
{
    FreshSnapshotPayload body;
    body.chunk = {{4}, 0, 1};
    for (const auto &sample : {first, reading(0, 0, 23000, 2)}) {
        body.items.push_back({{sample.device_id, DeviceState::Idle, 1, sample.sample_seq, 0, true},
                              sample, sample.sample_seq + 1});
    }
    return data.send({MsgType::FreshSnapshot, body});
}

void ServerTests::completionSources_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("backfill-only") << 1;
    QTest::newRow("snapshot-only") << 2;
    QTest::newRow("snapshot-and-backfill") << 3;
    QTest::newRow("conflicting-backfill") << 4;
    QTest::newRow("nonvalid-progress-or-remaining") << 5;
    QTest::newRow("pending-conflict-after-ctrl-loss") << 6;
    QTest::newRow("pending-conflict-ctrl-online") << 7;
}

void ServerTests::completionSources()
{
    QFETCH(int, mode);
    Fixture f;
    QVERIFY(f.start());
    const bool pendingConflict = mode == 6 || mode == 7;
    if (pendingConflict) {
        QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
        QVERIFY(f.ctrl.hello());
        QVERIFY(f.ctrl.beat({1}, 100, 6, 1200600));
        QVERIFY(f.ctrl.beat({2}, 100, 0, 1200000));
        QVERIFY(f.ctrl.hello());
    }
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    const auto row = finished(7);
    if (mode == 2 || mode == 3) {
        QVERIFY(snapshotWith(f.data, row));
    } else if (mode == 4 || pendingConflict) {
        QVERIFY(snapshotWith(f.data, reading(7, 700)));
    }
    if (pendingConflict) {
        QVERIFY(f.data.hello());
        QTRY_COMPARE(f.repo.history().size(), 1u);
        QCOMPARE(f.repo.history().front().sample.device_id, 2u); // Device 1 is waiting for a beat.
        if (mode == 6) {
            f.ctrl.socket.abort();
            QTRY_VERIFY(!f.health().ctrl_handshake_ready);
            QVERIFY(f.health().data_handshake_ready);
        }
    }
    if (mode == 1 || mode == 3 || mode == 4 || pendingConflict) {
        QVERIFY(f.data.backfill({row}));
    }
    if (mode == 5) {
        auto progress = finished(8);
        auto remaining = finished(9);
        progress.field_states.set(TelemetryFieldIndex::Progress, FieldStatus::Missing);
        remaining.field_states.set(TelemetryFieldIndex::RemainingTime, FieldStatus::Invalid);
        QVERIFY(f.data.backfill({progress, remaining}));
    }
    QVERIFY(f.data.hello());
    if (pendingConflict) {
        // Neither conflict resolution nor the first write may wait for close or the 2.5s timer.
        QTRY_VERIFY_WITH_TIMEOUT(f.repo.conflicts.load() == 1 || !f.repo.tasks().empty(), 1000);
        QVERIFY(f.repo.tasks().empty());
        QCOMPARE(f.repo.conflicts.load(), 1);
        const auto saved = f.repo.history().back();
        QCOMPARE(saved.source, SampleSource::Snapshot);
        QVERIFY(samplesHaveSameSourceFacts(saved.sample, reading(7, 700)));
        QVERIFY(!saved.offline && saved.data_stale);
    }
    f.controller->close();
    QCOMPARE(f.repo.conflicts.load(), mode == 4 || pendingConflict ? 1 : 0);
    const auto jobs = f.repo.tasks();
    if (mode >= 4) {
        QVERIFY(jobs.empty());
        f.create();
        f.controller->close();
        QVERIFY(f.repo.tasks().empty());
        if (pendingConflict) {
            QCOMPARE(f.repo.conflicts.load(), 1);
            QCOMPARE(f.repo.history().size(), 2u);
            QCOMPARE(f.repo.history().back().source, SampleSource::Snapshot);
            QVERIFY(samplesHaveSameSourceFacts(f.repo.history().back().sample, reading(7, 700)));
        }
        return;
    }
    QCOMPARE(jobs.size(), 1u);
    QCOMPARE(jobs.front().state, TaskTerminalState::Completed);
    QCOMPARE(jobs.front().job_id, 37u);
    QCOMPARE(jobs.front().sample_seq, 7u);
    QCOMPARE(jobs.front().ended_utc_ms, row.sample_real_utc_ms);
    QCOMPARE(f.repo.history().front().source, mode == 1 ? SampleSource::Backfill : SampleSource::Snapshot);
    QVERIFY(f.repo.alarms().empty());
}

void ServerTests::completionRecovery()
{
    Fixture f;
    DeviceVisualState state;
    state.run_batch_id = batchA;
    state.source = SampleSource::Backfill;
    state.sample = finished(7);
    f.repo.rows.push_back(state);
    state.sample = finished(8, 38);
    f.repo.rows.push_back(state);
    f.repo.jobs.push_back({batchA, 1, 38, 0, 8, 9000, TaskTerminalState::Canceled});
    f.create();
    f.controller->close();
    QCOMPARE(f.repo.tasks().size(), 2u);
    QCOMPARE(f.repo.tasks()[0].state, TaskTerminalState::Canceled);
    QCOMPARE(f.repo.tasks()[1].job_id, 37u);
    QCOMPARE(f.repo.tasks()[1].state, TaskTerminalState::Completed);
    f.create();
    f.controller->close();
    QCOMPARE(f.repo.tasks().size(), 2u);
}

void ServerTests::backfillCoverage()
{
    Fixture f;
    f.config.heartbeat_interval_ms = 100;
    f.config.offline_timeout_ms = 450;
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(!f.view().offline && !f.view().data_stale);
    QVERIFY(f.ctrl.beat({1}, 100, 1, 1200100));
    f.data.socket.abort();
    QTRY_VERIFY(f.view().data_stale);
    QVERIFY(f.ctrl.beat({1}, 100, 5, 1200500));
    QVERIFY(f.ctrl.hello());
    QTRY_VERIFY_WITH_TIMEOUT(f.view().offline, 2500);
    QVERIFY(f.ctrl.beat({1}, 100, 11, 1201500));
    QTRY_VERIFY(!f.view().offline);
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(f.data.hello());
    // Sequence 7 predates timeout. Even the last sequence reported on
    // reconnection (11) was sampled in the outage, like sequence 9.
    QVERIFY(f.data.backfill({reading(3, 300, 32000), reading(7, 700),
                             reading(9, 1200), reading(11, 1400)}));
    QTRY_COMPARE(f.repo.history().size(), 6u);
    const auto rows = f.repo.history();
    QCOMPARE(rows[2].source, SampleSource::Backfill);
    QVERIFY(!rows[2].offline && !rows[2].data_stale);
    QVERIFY(!rows[3].offline && rows[3].data_stale);
    QVERIFY(rows[4].offline && rows[4].data_stale);
    QVERIFY(rows[5].offline && rows[5].data_stale);
    QVERIFY(f.view().data_stale);
    QCOMPARE(f.view().sample.sample_seq, 0u);
    for (const auto &event : f.repo.alarms()) {
        QCOMPARE(event.clock, AlarmClock::Real);
    }
    f.controller->close();
    QVERIFY(f.start());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 100, 22, 1203000));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 3));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.backfill({reading(18, 2100), reading(22, 2900)}));
    QTRY_COMPARE(f.repo.history().size(), 8u);
    const auto reopened = f.repo.history();
    for (const auto i : {6, 7}) {
        QCOMPARE(reopened[i].source, SampleSource::Backfill);
        QVERIFY(!reopened[i].offline && reopened[i].data_stale);
    }
}

void ServerTests::dataBeforeHeartbeat()
{
    Fixture f;
    f.config.devices.resize(1);
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QTRY_COMPARE(f.view().run_batch_id, batchA);
    QVERIFY(!f.view().offline && f.view().data_stale);
    QVERIFY(f.data.snapshot({1}));
    QTRY_VERIFY(f.view().sample.recv_real_utc_ms > 0);
    QVERIFY(!f.view().offline && f.view().data_stale);
    QVERIFY(f.data.live({reading(1, 100, 28000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    const auto received1 = f.view().sample.recv_real_utc_ms;
    QVERIFY(!f.view().offline && f.view().data_stale);
    QTRY_COMPARE_WITH_TIMEOUT(f.repo.alarms().size(), 1u, 1000);
    QCOMPARE(f.repo.alarms().front().clock, AlarmClock::Process);
    QCOMPARE(f.controller->acknowledge(batchA, 1).status, ArchiveStatus::Committed);
    QTRY_COMPARE(f.view().unacknowledged_count, 0u);
    QVERIFY(!f.view().offline && f.view().data_stale);
    QVERIFY(f.data.live({reading(2, 200, 28000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 2u);
    const auto received2 = f.view().sample.recv_real_utc_ms;
    QVERIFY(f.repo.history().empty());

    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    HeartbeatBatchPayload inactive;
    inactive.items.push_back({1, DeviceState::Offline, 1, 2, 0, false});
    QVERIFY(f.ctrl.send({MsgType::HeartbeatBatch, inactive}));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.repo.history().empty());
    QVERIFY(!f.view().offline && f.view().data_stale);
    QVERIFY(f.ctrl.beat({1}, 100, 0, 1200000));
    QVERIFY(f.ctrl.hello());
    QTRY_VERIFY(!f.view().offline && !f.view().data_stale);
    QTRY_COMPARE(f.repo.history().size(), 1u); // Only sequence 0 is covered.
    QCOMPARE(f.repo.history().front().source, SampleSource::Snapshot);
    QVERIFY(f.ctrl.beat({1}, 100, 2, 1200250));
    QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 3u, 1000);
    const auto rows = f.repo.history();
    for (const auto i : {1, 2}) {
        QCOMPARE(rows[i].source, SampleSource::Live);
        QCOMPARE(rows[i].sample.sample_seq, static_cast<std::uint64_t>(i));
        QCOMPARE(rows[i].sample.recv_real_utc_ms, i == 1 ? received1 : received2);
        QVERIFY(!rows[i].offline && !rows[i].data_stale);
    }
    QCOMPARE(f.repo.alarms().size(), 1u);
}

void ServerTests::heartbeatBeforeData()
{
    Fixture f;
    f.config.devices.resize(1);
    QVERIFY(f.start());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 100, 0, 1200000));
    QVERIFY(f.ctrl.hello());
    QTRY_VERIFY(!f.view().offline && f.view().data_stale);
    for (unsigned gen = 1; gen <= 2; ++gen) {
        QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, gen));
        QVERIFY(f.data.hello());
        QVERIFY(f.data.snapshot({1}, gen - 1));
        QTRY_VERIFY(!f.view().offline && !f.view().data_stale);
        QVERIFY(f.data.live({reading(gen, 0)})); // Same facts as the next reconnect snapshot.
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), gen + 1, 1000);
        const auto row = f.repo.history().back();
        QCOMPARE(row.source, SampleSource::Live);
        QCOMPARE(row.sample.sample_seq, gen);
        QVERIFY(!row.offline && !row.data_stale);
        f.data.socket.abort();
        QTRY_VERIFY(f.view().data_stale && !f.view().offline);
    }
}

void ServerTests::lateLiveAfterFirstBeat()
{
    Fixture f;
    f.config.devices.resize(1);
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({1}));
    QVERIFY(f.data.hello());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 100, 1, 1200750));
    QVERIFY(f.ctrl.hello()); // The first beat precedes delivery of the older sample.
    QVERIFY(f.data.live({reading(1, 500, 28000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    const auto displayed = f.view();
    QVERIFY(!displayed.offline && !displayed.data_stale);
    QCOMPARE(displayed.unacknowledged_count, 1u);
    QVERIFY(f.data.live({reading(2, 1000), reading(3, 1500)}));
    QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 4u, 1000);
    const auto rows = f.repo.history();
    QCOMPARE(rows[1].sample.recv_real_utc_ms, displayed.sample.recv_real_utc_ms);
    for (unsigned i = 1; i <= 3; ++i) {
        QCOMPARE(rows[i].sample.sample_seq, i);
        QCOMPARE(rows[i].source, SampleSource::Live);
        QVERIFY(!rows[i].offline);
        QCOMPARE(rows[i].data_stale, i == 1);
    }
    // Only intervals whose left endpoint has online evidence count.
    const auto observed = [&](unsigned i) -> std::uint64_t {
        return rows[i].offline || rows[i].data_stale ? 0
            : rows[i + 1].sample.process_time_ms - rows[i].sample.process_time_ms;
    };
    QCOMPARE(observed(1), 0u);
    QCOMPARE(observed(2), 500u);
}

void ServerTests::firstBeatBoundary()
{
    HeartbeatHistory history;
    QVERIFY(!history.beforeFirstBeat(reading(1, 500)));
    history.beat(2, 1200750);
    for (unsigned i = 0; i < 130; ++i) {
        history.timeout(500);
        history.beat(4 + 2 * i, 1201750 + 1000 * i);
    }
    QVERIFY(history.beforeFirstBeat(reading(1, 1000)));
    QVERIFY(history.beforeFirstBeat(reading(2, 749)));
    QVERIFY(!history.beforeFirstBeat(reading(2, 750)));
    QVERIFY(!history.beforeFirstBeat(reading(3, 1000)));
    HeartbeatHistory undated;
    undated.beat(1, 0);
    QVERIFY(undated.beforeFirstBeat(reading(1, 500)));
    QVERIFY(!undated.beforeFirstBeat(reading(2, 1000)));
}

void ServerTests::firstHeartbeatTimeout()
{
    Fixture f;
    f.config.devices.resize(1);
    f.config.heartbeat_interval_ms = 100;
    f.config.offline_timeout_ms = 450;
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({1}));
    QVERIFY(f.data.live({reading(1, 100)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    QVERIFY(!f.view().offline && f.view().data_stale);
    QVERIFY(f.repo.history().empty());
    QTRY_VERIFY_WITH_TIMEOUT(f.view().offline, 2000);
    QTRY_COMPARE(f.repo.alarms().size(), 1u);
    QCOMPARE(f.repo.alarms().front().clock, AlarmClock::Real);
    QTRY_COMPARE(f.repo.history().size(), 2u);
    const auto before = f.repo.history().back();
    QVERIFY(!before.offline && before.data_stale);
    QVERIFY(f.data.live({reading(2, 1200)}));
    QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 3u, 1000);
    QVERIFY(f.repo.history().back().offline);
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 100, 2, 1201300));
    QTRY_VERIFY(!f.view().offline && !f.view().data_stale);
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::RecoveredPhysical);
}

void ServerTests::firstHeartbeatAfterRestart()
{
    Fixture f;
    f.config.devices.resize(1);
    QVERIFY(f.start());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 100, 0, 1200000));
    QVERIFY(f.ctrl.hello());
    f.controller->close();
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({1}));
    QVERIFY(f.data.live({reading(1, 100), reading(2, 200)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 2u);
    QVERIFY(!f.view().offline && f.view().data_stale);
    QVERIFY(f.repo.history().empty());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 100, 2, 1200300));
    QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 3u, 1000);
    for (const auto &row : f.repo.history()) {
        QVERIFY(!row.offline && row.data_stale);
    }
    QTRY_VERIFY(!f.view().offline && !f.view().data_stale);
}

void ServerTests::firstHeartbeatDrain_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("close") << 0;
    QTest::newRow("deadline") << 1;
    QTest::newRow("ctrl-loss") << 2;
    QTest::newRow("conflicting-backfill") << 3;
    QTest::newRow("capacity") << 4;
    QTest::newRow("conflicting-live-after-first-beat") << 5;
}

void ServerTests::firstHeartbeatDrain()
{
    QFETCH(int, mode);
    Fixture f;
    f.config.devices.resize(1);
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(f.data.snapshot({1}));
    QVERIFY(f.data.live({reading(1, 100)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    QVERIFY(f.repo.history().empty());
    if (mode == 1) {
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 2u, 4000);
        QVERIFY(elapsed.elapsed() >= 2450);
    } else if (mode == 2) {
        QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
        QVERIFY(f.ctrl.hello());
        f.ctrl.socket.abort();
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 2u, 1000);
    } else if (mode == 3) {
        QVERIFY(f.data.backfill({finished(1)}));
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.conflicts.load(), 1, 1000);
        QCOMPARE(f.repo.history().front().source, SampleSource::Live);
        QVERIFY(f.repo.tasks().empty());
    } else if (mode == 4) {
        for (unsigned first = 2; first < 514; first += 32) {
            std::vector<TelemetrySample> rows;
            for (unsigned n = first; n < first + 32; ++n) {
                rows.push_back(reading(n, n * 100));
            }
            QVERIFY(f.data.live(rows));
        }
        QVERIFY(f.data.hello());
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 2u, 1500);
        QCOMPARE(f.repo.history().back().source, SampleSource::Live);
        QVERIFY(elapsed.elapsed() < 2500);
    } else if (mode == 5) {
        // The first heartbeat does not release sequence 2. Its earlier facts
        // must precede even a steady-state Live write that is due immediately.
        QVERIFY(f.data.backfill({reading(2, 200)}));
        QVERIFY(f.data.hello());
        QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
        QVERIFY(f.ctrl.hello());
        QVERIFY(f.ctrl.beat({1}, 100, 0, 1200000));
        QVERIFY(f.ctrl.hello());
        QTRY_COMPARE(f.repo.history().size(), 1u);
        QVERIFY(f.data.live({finished(2)}));
        QTRY_VERIFY_WITH_TIMEOUT(f.repo.conflicts.load() == 1 || !f.repo.tasks().empty(), 1000);
        QVERIFY(f.repo.tasks().empty());
        QCOMPARE(f.repo.conflicts.load(), 1);
        QCOMPARE(f.repo.history().back().source, SampleSource::Backfill);
        QVERIFY(samplesHaveSameSourceFacts(f.repo.history().back().sample, reading(2, 200)));
        f.controller->close();
        QCOMPARE(f.repo.history().size(), 3u);
        QVERIFY(f.repo.tasks().empty());
        return;
    }
    f.controller->close();
    const auto rows = f.repo.history();
    QCOMPARE(rows.size(), mode == 4 ? 514u : 2u);
    for (const auto &row : rows) {
        QVERIFY(!row.offline && row.data_stale);
        QCOMPARE(row.source, row.sample.sample_seq ? SampleSource::Live : SampleSource::Snapshot);
    }
    QVERIFY(f.repo.tasks().empty());
}

void ServerTests::pendingHistory()
{
    Fixture f;
    QVERIFY(f.start());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1}, 1000, 80, 1208000));
    QVERIFY(f.ctrl.beat({2}, 1000, 0, 1200000));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    const int before = f.repo.writes;
    const auto first = static_cast<std::uint64_t>(QDateTime::currentMSecsSinceEpoch());
    const auto snapshot = finished(96);
    QVERIFY(snapshotWith(f.data, snapshot));
    std::vector<TelemetrySample> rows;
    for (unsigned seq = 81; seq < 96; ++seq) {
        rows.push_back(reading(seq, seq * 100, 32000));
    }
    QVERIFY(f.data.backfill(rows));
    QVERIFY(f.data.backfill({snapshot})); // Same facts must retain the snapshot's first receipt.
    QVERIFY(f.data.hello());
    const auto received = static_cast<std::uint64_t>(QDateTime::currentMSecsSinceEpoch());
    QTRY_COMPARE(f.view().sample.sample_seq, 96u);
    QVERIFY(!f.view().offline && !f.view().data_stale);
    const auto displayed = f.view().sample.recv_real_utc_ms;
    QTRY_COMPARE(f.repo.history().size(), 1u); // Only device 2 has coverage of its snapshot.
    QCOMPARE(f.repo.history().front().sample.device_id, 2u);
    QVERIFY(f.repo.tasks().empty());
    QTest::qWait(30);
    QVERIFY(f.ctrl.beat({1}, 1000, 100, 1210000));
    QVERIFY(f.ctrl.hello());
    QTRY_COMPARE(f.repo.history().size(), 17u);
    QTRY_COMPARE(f.repo.tasks().size(), 1u);
    QCOMPARE(f.repo.tasks().front().job_id, 37u);
    QCOMPARE(f.view().sample.sample_seq, 96u);
    f.controller->close();
    QCOMPARE(f.repo.writes.load() - before, 18); // 17 visual rows and one terminal.
    QVERIFY(f.repo.alarms().empty());
    std::set<std::uint64_t> sequences;
    for (const auto &row : f.repo.history()) {
        if (row.sample.device_id != 1) {
            continue;
        }
        const auto seq = row.sample.sample_seq;
        QVERIFY(seq >= 81 && seq <= 96 && sequences.insert(seq).second);
        QVERIFY(!row.offline && !row.data_stale);
        QVERIFY(row.sample.recv_real_utc_ms >= first && row.sample.recv_real_utc_ms <= received);
        QCOMPARE(row.source, seq == 96 ? SampleSource::Snapshot : SampleSource::Backfill);
        if (seq == 96) {
            QCOMPARE(row.sample.recv_real_utc_ms, displayed);
        }
        QVERIFY(samplesHaveSameSourceFacts(row.sample, seq == 96 ? snapshot : rows[seq - 81]));
    }
    QCOMPARE(sequences.size(), 16u);
}

void ServerTests::snapshotDuringOutage()
{
    Fixture f;
    f.config.heartbeat_interval_ms = 100;
    f.config.offline_timeout_ms = 450;
    QVERIFY(f.connectBoth());
    QTRY_COMPARE(f.repo.history().size(), 2u);
    f.data.socket.abort();
    QVERIFY(f.ctrl.beat({1}, 100, 5, 1200500));
    QVERIFY(f.ctrl.hello());
    QTRY_VERIFY(f.view().data_stale && !f.view().offline);
    QTRY_VERIFY_WITH_TIMEOUT(f.view().offline, 2500);
    QVERIFY(f.ctrl.beat({1}, 100, 11, 1201500));
    QTRY_VERIFY(!f.view().offline);
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(f.data.hello());
    QVERIFY(snapshotWith(f.data, reading(11, 1400)));
    QTRY_COMPARE(f.view().sample.sample_seq, 11u);
    QVERIFY(!f.view().offline && !f.view().data_stale);
    QTRY_COMPARE(f.repo.history().size(), 3u);
    const auto row = f.repo.history().back();
    QCOMPARE(row.source, SampleSource::Snapshot);
    QCOMPARE(row.sample.sample_seq, 11u);
    QVERIFY(row.offline && row.data_stale);
}

void ServerTests::pendingHistoryDrain_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("close") << 0;
    QTest::newRow("deadline") << 1;
    QTest::newRow("offline") << 2;
    QTest::newRow("capacity") << 3;
    QTest::newRow("ctrl-disconnect") << 4;
}

void ServerTests::pendingHistoryDrain()
{
    QFETCH(int, mode);
    Fixture f;
    if (mode == 2) {
        f.config.heartbeat_interval_ms = 100;
        f.config.offline_timeout_ms = 450;
    }
    QVERIFY(f.connectBoth());
    QTRY_COMPARE(f.repo.history().size(), 2u);
    QVERIFY(f.ctrl.beat({1, 2}, 1000, 80, 1208000));
    QVERIFY(f.ctrl.hello());
    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(f.data.backfill({reading(81, 8100)}));
    QVERIFY(f.data.hello());
    QCOMPARE(f.repo.history().size(), 2u);
    if (mode == 1) {
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 3u, 4000);
        QVERIFY(elapsed.elapsed() >= 2450);
        QVERIFY(f.ctrl.beat({1}, 1000, 100, 1210000));
        QVERIFY(f.ctrl.hello());
    } else if (mode == 2) {
        QTRY_VERIFY_WITH_TIMEOUT(f.view().offline, 2000);
        QTRY_COMPARE(f.repo.history().size(), 3u);
        QVERIFY(elapsed.elapsed() < 2500);
    } else if (mode == 3) {
        for (unsigned first = 82; first < 594; first += 32) {
            std::vector<TelemetrySample> rows;
            for (unsigned seq = first; seq < first + 32; ++seq) {
                rows.push_back(reading(seq, seq * 100));
            }
            QVERIFY(f.data.backfill(rows));
        }
        QVERIFY(f.data.hello());
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 3u, 1500);
        QVERIFY(elapsed.elapsed() < 2500); // The oldest row was evicted, not discarded.
    } else if (mode == 4) {
        // Interleaved devices must drain in arrival order, not device-ID order.
        QVERIFY(f.data.backfill({reading(82, 8200, 23000, 2), reading(83, 8300)}));
        QVERIFY(f.data.hello());
        QCOMPARE(f.repo.history().size(), 2u);
        f.ctrl.socket.abort();
        QTRY_COMPARE_WITH_TIMEOUT(f.repo.history().size(), 5u, 1000);
        QVERIFY(f.health().data_handshake_ready);
    }
    f.controller->close();
    const auto rows = f.repo.history();
    QCOMPARE(rows.size(), mode == 3 ? 515u : mode == 4 ? 5u : 3u);
    QCOMPARE(rows[2].sample.sample_seq, 81u);
    if (mode == 4) {
        QCOMPARE(rows[3].sample.sample_seq, 82u);
        QCOMPARE(rows[4].sample.sample_seq, 83u);
    }
    for (std::size_t i = 2; i < rows.size(); ++i) {
        QCOMPARE(rows[i].source, SampleSource::Backfill);
        QVERIFY(!rows[i].offline && rows[i].data_stale);
    }
}

void ServerTests::futureGaps()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    auto gap = [&](std::uint64_t from, std::uint64_t to) {
        return f.data.send({MsgType::TelemetryGapNotice,
            TelemetryGapNoticePayload{batchA, 1, from, to, GapReason::QueueLimit, 1}});
    };
    QVERIFY(gap(2, 2));
    QVERIFY(f.data.live({reading(1, 500)}));
    QVERIFY(f.data.live({reading(3, 1500)}));
    QTRY_COMPARE(f.repo.history().size(), 4u);
    QCOMPARE(f.repo.history()[2].sample.sample_seq, 1u);
    QCOMPARE(f.repo.history()[3].sample.sample_seq, 3u);
    QVERIFY(gap(6, 7));
    QVERIFY(gap(8, 9));
    QVERIFY(gap(4, 5));
    QVERIFY(gap(1, 2)); // Expired and below the live boundary.
    QVERIFY(f.ctrl.beat({1}, 100, 3, 1201500));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.data.backfill({reading(2, 1000)}));
    QVERIFY(f.data.live({reading(6, 3000), reading(8, 4000), reading(10, 5000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 10u);
    QTRY_COMPARE(f.repo.history().size(), 6u);
    QCOMPARE(f.repo.history()[4].source, SampleSource::Backfill);
    QVERIFY(gap(12, 12));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({1, 2}, 10));
    QVERIFY(f.data.live({reading(11, 5500), reading(12, 6000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 12u);
}

} // namespace fdm::server::test

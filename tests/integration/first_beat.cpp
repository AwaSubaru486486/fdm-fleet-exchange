#include "control.h"

#include <algorithm>

namespace wave {

namespace {

void provisional(const Session &s)
{
    CHECK(!s.visuals.empty());
    for (const auto &v : s.visuals) {
        CHECK(!v.offline && v.data_stale);
    }
}

void waitForData(Controlled &c, std::uint64_t after)
{
    auto &s = c.s;
    CHECK(QTest::qWaitFor([&] {
        return !s.visuals.empty() && s.visuals.back().source == SampleSource::Live
            && s.visuals.back().sample.sample_seq > after;
    }));
    provisional(s);
    CHECK(s.health.data_handshake_ready && s.health.ctrl_handshake_ready);
    CHECK(s.process.alive() && s.process.pid == c.simulator.processId());
    CHECK(std::any_of(s.visuals.begin(), s.visuals.end(), [](const auto &v) {
        return v.source == SampleSource::Snapshot && v.sample.recv_real_utc_ms;
    }));
}

void checkFirstPair(const std::vector<DeviceVisualState> &rows, const Session &s, bool stale)
{
    for (const auto n : {1u, 2u}) {
        const auto row = findSample(rows, n);
        CHECK(row.source == SampleSource::Live && !row.offline && row.data_stale == stale);
        const auto first = std::find_if(s.visuals.begin(), s.visuals.end(), [=](const auto &v) {
            return v.source == SampleSource::Live && v.sample.sample_seq == n;
        });
        CHECK(first != s.visuals.end() && first->data_stale && !first->offline);
        CHECK(first->sample == row.sample);
    }
}

} // namespace

void dataFirst()
{
    Controlled c;
    auto &s = c.s;
    // 02 已生成首拍，暂缓转发 CTRL 上行，允许 DATA 的 n=1,2 先到达真实 03。
    c.wire.hold = Wire::Hold::CtrlAfterHello;
    c.begin();
    waitForData(c, 1);
    const auto f = s.filter();
    CHECK(s.repo->history(f).empty() && s.repo->alarms(f).empty());
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::HeartbeatBatch) >= 2; }));
    const auto report = c.wire.last(fromSim, MsgType::TelemetryBatch);
    const auto through = report.body<TelemetryBatchPayload>().samples.back().sample_seq;
    const auto released = c.wire.releaseCtrl();
    CHECK(report.ms <= released && through >= 2);
    CHECK(QTest::qWaitFor([&] {
        return !s.visuals.back().data_stale && s.repo->history(f).size() >= through + 1;
    }));
    checkFirstPair(s.repo->history(f), s, false);
    s.live([&](const auto &a) { return a.sample_seq >= through + 2; });
    c.stop();
    s.close();
    s.repo = createDataRepository(s.database.toStdString());
    checkFirstPair(s.repo->history(f), s, false);
    checkColdFlow(c, f);
    log("W2-B01 DATA_first live_through=%1 report_ms=%2 release_CTRL_ms=%3 provisional=stale "
        "before_release_rows=0 original_recv_utc_preserved=1", through, report.ms, released);
}

void silentFirst()
{
    Controlled c;
    auto &s = c.s;
    // 先放行 DATA。收到 n=1,2 后静默 37 号机，再交付 CTRL HELLO_ACK，
    // 让真实 02 从第一拍起就不报告这台机器。整个过程不替换任何帧。
    c.wire.hold = Wire::Hold::CtrlAck;
    c.begin();
    waitForData(c, 1);
    const auto f = s.filter();
    const auto hello = c.wire.packets.front();
    CHECK(hello.frame.header.msg_type == MsgType::HelloReq);
    CHECK(s.repo->history(f).empty());
    c.command("SILENCE 37 1");
    CHECK(!c.wire.count(fromSim, MsgType::HeartbeatBatch));
    c.wire.releaseCtrl();
    const auto timeout = s.config.offline_timeout_ms;
    CHECK(QTest::qWaitFor([&] { return s.visuals.back().offline; }, int(timeout + 1800)));
    const auto elapsed = c.wire.clock.elapsed() - hello.ms;
    CHECK(elapsed >= timeout && elapsed < timeout + 1500);
    const auto firstOffline = std::find_if(s.visuals.begin(), s.visuals.end(),
                                          [](const auto &v) { return v.offline; });
    CHECK(firstOffline != s.visuals.end());
    CHECK(std::all_of(s.visuals.begin(), firstOffline, [](const auto &v) { return v.data_stale; }));
    const auto empty = c.wire.count(fromSim, MsgType::HeartbeatBatch);
    CHECK(empty >= 4);
    for (const auto &p : c.wire.packets) {
        if (p.direction == fromSim && p.frame.header.msg_type == MsgType::HeartbeatBatch) {
            CHECK(p.body<HeartbeatBatchPayload>().items.empty());
        }
    }
    CHECK(QTest::qWaitFor([&] { return s.repo->alarms(f).size() == 1; }));
    const auto fault = s.repo->alarms(f).front();
    CHECK(fault.rule_id == 6 && fault.phase == AlarmPhase::Active && fault.clock == AlarmClock::Real);
    CHECK(fault.raised_utc_ms >= hello.utc + timeout);
    const auto before = s.repo->history(f);
    checkFirstPair(before, s, true);
    CHECK(before.front().source == SampleSource::Snapshot && before.front().data_stale && !before.front().offline);
    CHECK(s.repo->statistics(f).observed_ms == 0);

    // 超时后仅恢复 DATA 采集，先验证新的 Live 已离线，再恢复 CTRL。
    c.command("BREAK_CHANNEL ctrl 2200");
    c.command("SILENCE 37 0");
    CHECK(QTest::qWaitFor([&] {
        return !s.health.ctrl_handshake_ready && s.visuals.back().sample.sample_seq > before.back().sample.sample_seq;
    }));
    const auto late = s.visuals.back();
    CHECK(late.source == SampleSource::Live && late.offline && late.sample.sample_real_utc_ms >= hello.utc + timeout);
    CHECK(QTest::qWaitFor([&] { return s.health.ctrl_handshake_ready && !s.visuals.back().offline; }));
    const auto restored = c.wire.last(fromSim, MsgType::HeartbeatBatch).body<HeartbeatBatchPayload>();
    CHECK(restored.items.size() == 1 && restored.items[0].device_id == 37 && restored.items[0].alive_flag);
    c.stop();
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history(f);
    checkFirstPair(rows, s, true);
    CHECK(findSample(rows, late.sample.sample_seq).offline);
    const auto recovered = db->alarms(f);
    CHECK(recovered.size() == 1 && recovered.front().event_id == fault.event_id);
    CHECK(recovered.front().phase == AlarmPhase::RecoveredPhysical);
    db->close();
    log("W2-B01 silent_first empty_beats=%1 timeout_ms=%2 offline_after_ms=%3 "
        "pre_timeout_n=1,2 offline=0 stale=1 observed_ms=0 post_timeout_n=%4 offline=1 recovered=1",
        empty, timeout, elapsed, late.sample.sample_seq);
}

void restartFirst()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto f = s.filter();
    const auto pid = s.process.pid;
    const auto old = c.report(1).sample;
    const auto oldBeat = c.wire.last(fromSim, MsgType::HeartbeatBatch);
    c.command("BREAK_CHANNEL both 1700");
    CHECK(QTest::qWaitFor([&] { return !s.health.data_handshake_ready && !s.health.ctrl_handshake_ready; }));
    s.close();
    c.wire.hold = Wire::Hold::CtrlAck;
    s.open();
    CHECK(s.controller->startSimulator(s.config));
    waitForData(c, old.sample_seq);
    CHECK(s.health.active_batch_id == f.run_batch_id && s.process.pid == pid);
    CHECK(c.wire.last(fromSim, MsgType::HeartbeatBatch).ms == oldBeat.ms);
    const auto snap = c.wire.last(fromSim, MsgType::FreshSnapshot).body<FreshSnapshotPayload>();
    const auto snapshot = snap.items.at(0).latest_sample;
    const auto early = s.visuals.back().sample;
    CHECK(old.sample_seq < snapshot.sample_seq && snapshot.sample_seq < early.sample_seq);
    CHECK(c.wire.count(fromSim, MsgType::BackfillBatch) > 0);
    const auto prior = s.repo->history(f);
    CHECK(!prior.empty() && prior.back().sample == old);
    const auto released = c.wire.releaseCtrl();
    CHECK(QTest::qWaitFor([&] { return !s.visuals.back().data_stale && !s.visuals.back().offline; }));
    const auto first = std::find_if(c.wire.packets.begin(), c.wire.packets.end(), [&](const Packet &p) {
        return p.direction == fromSim && p.frame.header.msg_type == MsgType::HeartbeatBatch
            && p.frame.header.channel_gen > oldBeat.frame.header.channel_gen;
    });
    CHECK(first != c.wire.packets.end() && first->ms >= released);
    const auto beat = first->body<HeartbeatBatchPayload>();
    CHECK(beat.items.size() == 1 && beat.items[0].alive_flag && beat.items[0].device_id == 37);
    const auto through = beat.items[0].last_sample_seq;
    CHECK(through >= early.sample_seq && early.sample_real_utc_ms < beat.real_send_utc_ms);
    const auto fresh = s.live([&](const auto &a) { return a.sample_seq > through; });
    c.stop();
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history(f);
    CHECK(findSample(rows, old.sample_seq).sample == old);
    for (auto n = old.sample_seq + 1; n <= early.sample_seq; ++n) {
        const auto row = findSample(rows, n);
        CHECK(row.sample.sample_real_utc_ms < beat.real_send_utc_ms && !row.offline && row.data_stale);
        if (n == snapshot.sample_seq) {
            CHECK(row.source == SampleSource::Snapshot && samplesHaveSameSourceFacts(row.sample, snapshot));
        } else {
            CHECK(row.source == (n < snapshot.sample_seq ? SampleSource::Backfill : SampleSource::Live));
        }
    }
    CHECK(findSample(rows, early.sample_seq).sample == early);
    const auto later = findSample(rows, fresh.sample.sample_seq);
    CHECK(later.source == SampleSource::Live && !later.offline && !later.data_stale);
    auto window = f;
    window.from_utc_ms = old.sample_real_utc_ms + 1;
    window.to_utc_ms = early.sample_real_utc_ms;
    CHECK(db->statistics(window).observed_ms == 0);
    db->close();
    log("W2-B01 restart pid=%1 earlier_n=%2..%3 snapshot_n=%4 first_beat_n=%5 beat_minus_sample_ms=%6 "
        "offline=0 stale=1 observed_ms=0 later_online_n=%7", pid, old.sample_seq + 1, early.sample_seq,
        snapshot.sample_seq, through, beat.real_send_utc_ms - early.sample_real_utc_ms, later.sample.sample_seq);
}

} // namespace wave

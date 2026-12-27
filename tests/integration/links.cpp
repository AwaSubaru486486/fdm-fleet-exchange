#include "control.h"

#include <algorithm>

namespace wave {

void silence()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto filter = s.filter();
    const auto pid = s.process.pid;
    const auto launches = launchedProcesses();
    s.execute(intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000}));
    CHECK(QTest::qWaitFor([&] { return s.health.speed_multiplier_centi == 1000; }));
    const auto beat = c.wire.last(fromSim, MsgType::HeartbeatBatch);
    TypedMessage last;
    CHECK(decodeTypedMessage(MsgType::HeartbeatBatch, beat.frame.payload, &last));
    const auto &online = std::get<HeartbeatBatchPayload>(last.body).items;
    CHECK(online.size() == 1 && online[0].device_id == 37 && online[0].alive_flag);
    const auto n = online[0].last_sample_seq;
    s.live([n](const TelemetrySample &sample) { return sample.sample_seq == n; });
    const auto start = c.wire.packets.size();
    c.command("SILENCE 37 1");
    CHECK(!s.visuals.back().offline);
    CHECK(QTest::qWaitFor([&] { return s.visuals.back().offline; }, 7000));
    const auto elapsed = c.wire.clock.elapsed() - beat.ms;
    log("SILENCE last_beat_ms=%1 offline_after_ms=%2 n=%3 pid=%4", beat.ms, elapsed, n, pid);
    CHECK(elapsed >= 5000 && elapsed < 6500);
    CHECK(s.visuals.back().sample.sample_seq == n);
    CHECK(!s.visuals.back().active_fault_mask && !s.visuals.back().data_stale);
    CHECK(s.health.ctrl_handshake_ready && s.health.data_handshake_ready);
    CHECK(s.health.simulator_state == SimulatorProcessState::RunningVerified && !s.health.can_recover_simulator);
    CHECK(s.process.alive() && c.simulator.processId() == pid && s.health.active_batch_id == filter.run_batch_id);
    CHECK(c.wire.count(fromSim, MsgType::HelloReq) == 2);
    int empty = 0;
    for (size_t i = start; i < c.wire.packets.size(); ++i) {
        const auto &p = c.wire.packets[i];
        if (p.frame.header.msg_type != MsgType::HeartbeatBatch) {
            continue;
        }
        TypedMessage message;
        CHECK(decodeTypedMessage(MsgType::HeartbeatBatch, p.frame.payload, &message));
        const auto &items = std::get<HeartbeatBatchPayload>(message.body).items;
        CHECK(items.empty());
        ++empty;
    }
    CHECK(empty >= 4);
    c.command("SILENCE 37 0");
    const auto resumed = s.live([&](const TelemetrySample &a) { return a.sample_seq > n; });
    CHECK(!resumed.offline && resumed.run_batch_id == filter.run_batch_id);
    CHECK(QTest::qWaitFor([&] {
        const auto events = s.repo->alarms(filter);
        return events.size() == 1 && events[0].clock == AlarmClock::Real
            && events[0].phase == AlarmPhase::RecoveredPhysical;
    }));
    CHECK(launchedProcesses() == launches);
    log("SILENCE empty_beats=%1 resumed_n=%2 offline=0 extra_launches=0", empty, resumed.sample.sample_seq);
    const auto recovered = s.repo->alarms(filter).at(0);
    CHECK(!recovered.acknowledged && recovered.has_remind_anchor && recovered.last_reminded_real_utc_ms);
    c.command("BREAK_CHANNEL both 1600");
    CHECK(QTest::qWaitFor([&] { return !s.health.ctrl_handshake_ready && !s.health.data_handshake_ready; }));
    s.close();
    s.open();
    CHECK(!s.health.ctrl_handshake_ready && s.health.active_batch_id == BatchId{});
    const auto receipt = s.controller->acknowledge(filter.run_batch_id, recovered.event_id);
    CHECK(receipt.status == ArchiveStatus::Committed && c.wire.count(fromSim, MsgType::HelloReq) == 2);
    s.start();
    CHECK(s.health.active_batch_id == filter.run_batch_id && s.process.pid == pid);
    CHECK(s.repo->alarms(filter).at(0).acknowledged && s.visuals.back().unacknowledged_count == 0);
    c.stop();
    s.close();
    s.open();
    const auto saved = s.repo->alarms(filter);
    CHECK(saved.size() == 1 && saved.front().event_id == recovered.event_id && saved.front().acknowledged);
    CHECK(saved.front().remind_anchor_unknown_after_restart && saved.front().phase == AlarmPhase::RecoveredPhysical);
    CHECK(launchedProcesses() == launches);
    log("B03 event=%1 pre_HELLO_ack=Committed after_HELLO=1 second_reopen=1 badge=0", recovered.event_id);
}

void verifyReplay(Controlled &c, const DeviceVisualState &original,
                  const std::vector<DeviceVisualState> &before);

static std::vector<DeviceVisualState> checkBackfill(Controlled &c, const DeviceVisualState &original,
                                                    size_t since)
{
    auto &s = c.s;
    CHECK(QTest::qWaitFor([&] {
        return s.health.data_handshake_ready && !s.visuals.back().data_stale
            && c.wire.count(fromSim, MsgType::BackfillBatch) > 0;
    }, 6000));
    const auto snap = c.wire.last(fromSim, MsgType::FreshSnapshot);
    CHECK(c.wire.count(fromSim, MsgType::FreshSnapshot) == 2);
    const auto items = snap.body<FreshSnapshotPayload>().items;
    CHECK(items.size() == 1 && items[0].latest_sample.fault_mask == 0);
    const auto n = items[0].latest_sample.sample_seq;
    CHECK(items[0].live_start_seq == n + 1);
    const auto resumed = s.live([n](const TelemetrySample &a) { return a.sample_seq > n; });
    const auto filter = s.filter();
    CHECK(QTest::qWaitFor([&] {
        const auto rows = s.repo->history(filter);
        return !rows.empty() && rows.back().sample.sample_seq >= resumed.sample.sample_seq;
    }));
    const auto history = s.repo->history(filter);
    const auto stored = findSample(history, original.sample.sample_seq);
    CHECK(stored.source == SampleSource::Live && stored.sample == original.sample);
    CHECK(s.repo->alarms(filter).empty());
    bool fresh = false;
    for (size_t i = since; i < s.visuals.size(); ++i) {
        const auto &v = s.visuals[i];
        CHECK(v.source != SampleSource::Backfill && !v.active_fault_mask && !v.unacknowledged_count);
        if (!v.data_stale) {
            if (!fresh) {
                CHECK(v.source == SampleSource::Snapshot && v.sample.sample_seq == n);
                CHECK(v.sample == findSample(history, n).sample);
                fresh = true;
            } else {
                CHECK(v.sample.sample_seq >= n);
            }
        }
    }
    CHECK(fresh);
    log("DATA gen=%1 snapshot_n=%2 live_n=%3 alarms=0", snap.frame.header.channel_gen,
        n, resumed.sample.sample_seq);
    return history;
}

void halfOpen()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto speed = s.execute(intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000}));
    const auto original = c.report(speed.evidence.applied_global_control_version);
    const auto since = s.visuals.size();
    c.command("BREAK_CHANNEL data 3000");
    CHECK(QTest::qWaitFor([&] {
        return !s.health.data_handshake_ready && s.health.ctrl_handshake_ready && s.visuals.back().data_stale;
    }, 1500));
    CHECK(s.health.can_dispatch_command && !s.health.can_recover_simulator);
    // DATA 断开期间制造一次完整的超温和降温。历史能看到超温，实时观察者不应看到。
    const FaultCommandParams hot {FaultBit::HotendOverTemperature};
    s.execute(intent(CommandType::InjectFault, hot));
    const auto beats = c.wire.count(fromSim, MsgType::HeartbeatBatch);
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::HeartbeatBatch) > beats; }, 1600));
    s.execute(intent(CommandType::ClearFault, hot));
    CHECK(!s.health.data_handshake_ready && s.visuals.back().data_stale);
    const auto history = checkBackfill(c, original, since);

    const auto before = s.visuals.back().sample.sample_seq;
    c.command("BREAK_CHANNEL ctrl 1900");
    CHECK(QTest::qWaitFor([&] {
        return !s.health.ctrl_handshake_ready && s.health.data_handshake_ready;
    }, 1200));
    CHECK(!s.health.can_dispatch_command && !s.health.can_recover_simulator);
    const auto denied = s.controller->dispatch(2001, insertJob());
    CHECK(denied.lifecycle == CommandLifecycle::NotSent && !denied.request.cmd_id);
    s.live([&](const TelemetrySample &a) { return a.sample_seq > before; });
    CHECK(!s.health.ctrl_handshake_ready);
    CHECK(QTest::qWaitFor([&] { return s.health.can_dispatch_command && s.health.ctrl_handshake_ready; }));
    const auto job = s.execute(insertJob());
    CHECK(job.issued_ctrl_gen > speed.issued_ctrl_gen);
    const auto now = s.live([&](const TelemetrySample &a) { return a.job_id == jobId(job); });
    CHECK(now.run_batch_id == original.run_batch_id);
    log("CTRL NotSent=1 resumed_gen=%1 live_n=%2", job.issued_ctrl_gen, now.sample.sample_seq);

    verifyReplay(c, original, history);
}

void invalidNotices()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto initial = s.live([](const TelemetrySample &) { return true; });
    const auto since = s.visuals.size();
    const auto pid = s.process.pid;
    const ShutdownNoticePayload bad {static_cast<ShutdownReason>(99), 123};
    const ShutdownNoticePayload fault {ShutdownReason::Fault, 124};
    const ErrorNackPayload nack {static_cast<ErrorCode>(65535), static_cast<MsgType>(254), 125};
    const TypedMessage messages[] = {{MsgType::ShutdownNotice, bad},
                                     {MsgType::ShutdownNotice, fault}, {MsgType::ErrorNack, nack}};
    // 从刚收到的正常心跳起连续发三个反例。每次只认同代、原序号 +1 的真实 ACK。
    auto previous = c.wire.last(fromSim, MsgType::HeartbeatBatch);
    for (const auto &message : messages) {
        const auto &base = previous.frame.header;
        c.injectInvalid(base, message);
        const auto injected = c.wire.last(fromSim, message.type);
        const auto accepted = s.execute(intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{100}));
        const auto next = c.wire.last(fromSim, MsgType::CmdAck);
        CHECK(next.frame.header.channel_seq == base.channel_seq + 1);
        CHECK(next.frame.header.channel_gen == base.channel_gen);
        CHECK(next.body<CmdAckPayload>().evidence == accepted.evidence);
        CHECK(injected.frame.header.channel_seq == base.channel_seq + 90);
        CHECK(next.ms >= injected.ms && next.ms - injected.ms < 1000);
        log("B10 ctrl gen=%1 base=%2 invalid=%3 immediate_ack=%4 cmd=%5 delta_ms=%6",
            base.channel_gen, base.channel_seq, injected.frame.header.channel_seq,
            next.frame.header.channel_seq, accepted.request.cmd_id, next.ms - injected.ms);
        previous = next;
        CHECK(s.health.can_dispatch_command && s.health.data_handshake_ready);
        CHECK(s.health.simulator_state == SimulatorProcessState::RunningVerified);
        CHECK(s.process.alive() && c.simulator.processId() == pid && !s.health.can_recover_simulator);
        CHECK(c.wire.count(fromServer, MsgType::ErrorNack) == 0);
        CHECK(c.wire.count(fromServer, MsgType::ShutdownNotice) == 0);
    }
    const auto job = jobId(s.execute(insertJob()));
    const auto after = s.live([job](const TelemetrySample &a) { return a.job_id == job; });
    CHECK(after.sample.sample_seq > initial.sample.sample_seq && after.run_batch_id == initial.run_batch_id);
    CHECK(c.wire.count(fromSim, MsgType::HelloReq) == 2);
    CHECK(c.wire.count(fromSim, MsgType::ErrorNack) == 1);
    CHECK(c.wire.count(fromSim, MsgType::ShutdownNotice) == 2);
    CHECK(s.repo->alarms(s.filter()).empty());
    for (size_t i = since; i < s.visuals.size(); ++i) {
        CHECK(!s.visuals[i].offline && !s.visuals[i].data_stale);
    }
    log("P2-1 reason=99,Fault ErrorNack=65535/254 nack_replies=0 online=1 pid=%1 n=%2..%3 job=%4",
        pid, initial.sample.sample_seq, after.sample.sample_seq, job);
    c.stop();
    CHECK(c.wire.count(fromServer, MsgType::ErrorNack) == 0);
}

} // namespace wave

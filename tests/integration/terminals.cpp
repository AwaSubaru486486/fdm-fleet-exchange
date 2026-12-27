#include "control.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <future>

namespace wave {

static CmdRequestPayload shortJob()
{
    return intent(CommandType::InsertJob, InsertJobCommandParams{1, 1, 3, 200000});
}

static bool completed(const TelemetrySample &a, std::uint64_t job)
{
    return a.job_id == job && a.progress_centi_pct == 10000 && !a.remaining_time_s
        && a.field_states.get(TelemetryFieldIndex::JobId) == FieldStatus::Valid
        && a.field_states.get(TelemetryFieldIndex::Progress) == FieldStatus::Valid
        && a.field_states.get(TelemetryFieldIndex::RemainingTime) == FieldStatus::Valid;
}

void backfillCompletion()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto f = s.filter();
    const auto canceled = jobId(s.execute(insertJob()));
    const auto cancel = s.execute(intent(CommandType::CancelJob, CancelJobCommandParams{canceled}));
    const auto job = jobId(s.execute(shortJob()));
    const auto started = s.live([&](const auto &a) { return a.job_id == job && a.progress_centi_pct > 0; });
    CHECK(started.sample.device_state == DeviceState::Printing && started.sample.remaining_time_s);
    c.command("BREAK_CHANNEL data 3200");
    CHECK(QTest::qWaitFor([&] { return !s.health.data_handshake_ready && s.health.ctrl_handshake_ready; }));
    CHECK(s.repo->tasks(f).size() == 1);
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::BackfillBatch) > 0; }, 6000));
    const auto backfill = c.wire.last(fromSim, MsgType::BackfillBatch);
    const auto samples = backfill.body<BackfillBatchPayload>().samples;
    const auto match = [job](const auto &a) { return completed(a, job); };
    CHECK(std::count_if(samples.begin(), samples.end(), match) == 1);
    const auto done = *std::find_if(samples.begin(), samples.end(), match);
    const auto snapshot = c.wire.last(fromSim, MsgType::FreshSnapshot).body<FreshSnapshotPayload>();
    CHECK(done.sample_seq > started.sample.sample_seq && done.sample_seq < snapshot.items.at(0).latest_sample.sample_seq);
    CHECK(QTest::qWaitFor([&] { return s.repo->tasks(f).size() == 2; }));
    const auto first = findSample(s.repo->history(f), done.sample_seq);
    CHECK(first.source == SampleSource::Backfill && samplesHaveSameSourceFacts(first.sample, done));
    c.command("REPLAY_SAMPLE 37 " + QByteArray::number(done.sample_seq));
    CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::BackfillBatch) == 2; }));
    const auto replay = c.wire.last(fromSim, MsgType::BackfillBatch).body<BackfillBatchPayload>();
    CHECK(replay.samples.size() == 1 && replay.samples[0] == done);
    s.live([&](const auto &a) { return a.sample_seq >= snapshot.items[0].live_start_seq; });
    CHECK(std::none_of(s.visuals.begin(), s.visuals.end(), [&](const auto &v) {
        return v.source == SampleSource::Backfill || completed(v.sample, job) || v.unacknowledged_count;
    }));
    c.stop();
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    const auto tasks = db->tasks(f);
    CHECK(tasks.size() == 2 && tasks[0].job_id == canceled && tasks[0].state == TaskTerminalState::Canceled);
    CHECK(tasks[0].cmd_id == cancel.request.cmd_id && tasks[1].job_id == job);
    CHECK(tasks[1].state == TaskTerminalState::Completed && tasks[1].sample_seq == done.sample_seq);
    CHECK(tasks[1].ended_utc_ms == done.sample_real_utc_ms && !tasks[1].cmd_id);
    CHECK(findSample(db->history(f), done.sample_seq).sample == first.sample && db->alarms(f).empty());
    // 另从 04 公共写口尝试用迟到的完工终态覆盖已取消键，核对原取消命令与时间不变。
    auto late = tasks[1];
    late.job_id = canceled;
    CHECK(db->commit(late).status == ArchiveStatus::Committed);
    db->close();
    db = createDataRepository(s.database.toStdString());
    const auto kept = db->tasks(f);
    const auto stats = db->statistics(f);
    CHECK(kept.size() == 2 && kept[0].state == TaskTerminalState::Canceled);
    CHECK(kept[0].cmd_id == tasks[0].cmd_id && kept[0].ended_utc_ms == tasks[0].ended_utc_ms);
    CHECK(stats.completed_jobs == 1 && stats.canceled_jobs == 1);
    db->close();
    log("B06 break_after_n=%1 Backfill completed_n=%2 snapshot_n=%3 replay=1 reopened_completed=1 "
        "canceled_preserved=1 alarms=0", started.sample.sample_seq, done.sample_seq,
        snapshot.items[0].latest_sample.sample_seq);
}

static void stopAndClose(Controlled &c)
{
    auto &s = c.s;
    const auto start = c.wire.clock.elapsed();
    // 调用方连续停机和关闭。主线程只负责让真实 TCP 转发和进程通知继续前进。
    auto closed = std::async(std::launch::async, [controller = s.controller.get()] {
        controller->stopSimulator();
        controller->close();
    });
    CHECK(QTest::qWaitFor([&] {
        return closed.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready;
    }, 9000));
    closed.get();
    const auto elapsed = c.wire.clock.elapsed() - start;
    CHECK(elapsed < 9000 && !s.process.alive() && s.process.exitCode() == 0);
    CHECK(QTest::qWaitFor([&] { return c.simulator.state() == QProcess::NotRunning; }));
    CHECK(c.simulator.exitStatus() == QProcess::NormalExit && c.simulator.exitCode() == 0);
    CHECK(c.wire.good);
    for (const auto direction : {fromServer, fromSim}) {
        CHECK(c.wire.count(direction, MsgType::ShutdownNotice) == 1);
        const auto packet = c.wire.last(direction, MsgType::ShutdownNotice);
        CHECK(packet.frame.header.run_batch_id == s.health.active_batch_id);
        CHECK(packet.body<ShutdownNoticePayload>().reason == ShutdownReason::Normal);
    }
    QFile marker(s.marker);
    CHECK(marker.open(QIODevice::ReadOnly));
    CHECK(QJsonDocument::fromJson(marker.readAll()).object()["state"] == "stopped");
    log("R2-10 stopSimulator+close wait_Stopped=0 close_ms=%1 Normal=1 os_exit=0 marker=stopped", elapsed);
}

static void verifyTail(bool immediate)
{
    Controlled c;
    auto &s = c.s;
    s.config.default_speed_multiplier_centi = 1000;
    s.config.process_sample_interval_ms = 1000;
    c.start();
    const auto f = s.filter();
    const auto prior = c.report(1);
    const auto report = c.wire.last(fromSim, MsgType::TelemetryBatch);
    const auto beats = c.wire.count(fromSim, MsgType::HeartbeatBatch);
    const auto job = jobId(s.execute(shortJob()));
    // 10× 下三步用 300 ms。在下一个 1 s 周期到来前停机，线上应尚无这批遥测。
    QTest::qWait(320);
    CHECK(c.wire.last(fromSim, MsgType::TelemetryBatch).ms == report.ms);
    CHECK(s.repo->tasks(f).empty());
    if (immediate) {
        stopAndClose(c);
    } else {
        c.stop();
        log("R2-11 real_02 Normal=1 pid=%1 os_exit=0 state=Stopped recover=0", s.process.pid);
    }
    const auto stop = c.wire.last(fromServer, MsgType::ShutdownNotice);
    const auto tail = c.wire.last(fromSim, MsgType::TelemetryBatch);
    CHECK(stop.ms > report.ms && stop.ms - report.ms < 1000 && tail.ms >= stop.ms);
    CHECK(c.wire.count(fromSim, MsgType::HeartbeatBatch) == beats);
    CHECK(tail.frame.header.channel_seq == report.frame.header.channel_seq + 1);
    const auto samples = tail.body<TelemetryBatchPayload>().samples;
    CHECK(!samples.empty() && samples.front().sample_seq == prior.sample.sample_seq + 1);
    CHECK(std::count_if(samples.begin(), samples.end(), [job](const auto &a) { return completed(a, job); }) == 1);
    CHECK(s.repo->tasks(f).size() == 1);
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history(f);
    auto sequence = prior.sample.sample_seq;
    for (const auto &a : samples) {
        CHECK(a.sample_seq == ++sequence);
        const auto stored = findSample(rows, a.sample_seq);
        CHECK(stored.source == SampleSource::Live && samplesHaveSameSourceFacts(stored.sample, a));
    }
    const auto tasks = db->tasks(f);
    CHECK(tasks.size() == 1 && tasks[0].job_id == job && tasks[0].state == TaskTerminalState::Completed);
    const auto terminal = findSample(rows, tasks[0].sample_seq);
    CHECK(completed(terminal.sample, job) && terminal.sample.sample_real_utc_ms <= stop.utc);
    CHECK(rows.back().sample.sample_seq == samples.back().sample_seq && db->statistics(f).completed_jobs == 1);
    db->close();
    log("%1 prior_n=%2 stop_after_report_ms=%3 drained_n=%4..%5 completed_n=%6 "
        "reopen_all_equal=1 completed_jobs=1 exit=0", immediate ? "R2-10" : "B11",
        prior.sample.sample_seq, stop.ms - report.ms, samples.front().sample_seq,
        samples.back().sample_seq, terminal.sample.sample_seq);
}

void shutdownTail()
{
    verifyTail(false);
}

void immediateClose()
{
    verifyTail(true);
}

void lowFilament()
{
    Session s;
    s.config.process_sample_interval_ms = 1000;
    auto &device = s.config.devices[0];
    // 37 号机首秒空转，第二秒流量 6534 mg/min，第一步实际扣 108 mg。
    // 第三步正是正常任务的完工边界，但所剩余料不够走完这一步。
    device.initial_filament_mg = 300;
    device.low_filament_threshold_mg = 192;
    s.start();
    const auto f = s.filter();
    const auto idle = s.live([](const auto &) { return true; });
    CHECK(idle.sample.sample_seq == 1 && idle.sample.filament_remaining_mg == 300);
    const auto job = jobId(s.execute(shortJob()));
    const auto equal = s.live([&](const auto &a) { return a.job_id == job; });
    CHECK(equal.sample.filament_remaining_mg == device.low_filament_threshold_mg);
    CHECK(equal.sample.device_state == DeviceState::Printing && !equal.sample.fault_mask);
    CHECK(!equal.unacknowledged_count && s.repo->alarms(f).empty());
    const auto below = s.live([&](const auto &a) { return a.sample_seq == equal.sample.sample_seq + 1; });
    CHECK(below.sample.filament_remaining_mg > 0 && below.sample.filament_remaining_mg < device.low_filament_threshold_mg);
    CHECK(below.sample.device_state == DeviceState::Printing && !below.sample.fault_mask);
    CHECK(below.sample.progress_centi_pct > equal.sample.progress_centi_pct && below.unacknowledged_count == 1);
    CHECK(QTest::qWaitFor([&] { return s.repo->alarms(f).size() == 1; }));
    const auto alarm = s.repo->alarms(f).at(0);
    CHECK(alarm.device_id == 37 && alarm.rule_id == 5 && alarm.rule_version == 2);
    CHECK(alarm.effective_threshold == 192 && alarm.phase == AlarmPhase::Active);
    const auto empty = s.live([](const auto &a) { return !a.filament_remaining_mg; });
    const auto &a = empty.sample;
    CHECK(a.device_state == DeviceState::Fault && a.fault_mask == faultMask(FaultBit::FilamentRunout));
    CHECK(a.filament_consumed_delta_mg == below.sample.filament_remaining_mg);
    CHECK(a.progress_centi_pct > below.sample.progress_centi_pct && a.progress_centi_pct < 10000);
    CHECK(a.job_id == job && a.remaining_time_s > 0 && !a.feed_rate_centi_mm_s && !a.material_flow_mg_per_min);
    const auto later = s.live([&](const auto &b) { return b.sample_seq > a.sample_seq; });
    CHECK(later.sample.job_id == job && later.sample.progress_centi_pct == a.progress_centi_pct);
    CHECK(later.sample.filament_consumed_delta_mg == 0 && later.sample.device_state == DeviceState::Fault);
    s.stop();
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->history(f);
    for (const auto &row : rows) {
        CHECK(row.sample.progress_centi_pct < 10000);
    }
    CHECK(findSample(rows, a.sample_seq).sample == a && db->tasks(f).empty());
    const auto stats = db->statistics(f);
    CHECK(!stats.completed_jobs && stats.consumed_mg == 300);
    db->close();
    log("B08 equal_mg=%1 Printing alerts=0 below_mg=%2 Printing alerts=1 empty_mg=0 "
        "consumed_mg=300 Fault progress=%3 eta_s=%4 completed=0", equal.sample.filament_remaining_mg,
        below.sample.filament_remaining_mg, a.progress_centi_pct, a.remaining_time_s);
}

} // namespace wave

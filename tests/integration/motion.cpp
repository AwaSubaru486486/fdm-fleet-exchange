#include "control.h"

namespace wave {

void checkStatisticsAndCsv(Session &s, const HistoryQueryFilter &filter);

static DeviceVisualState cadence(Session &s, std::uint32_t speed, std::uint32_t version)
{
    CHECK(QTest::qWaitFor([&] { return s.health.speed_multiplier_centi == speed; }));
    auto prior = s.live([&](const TelemetrySample &a) { return a.global_control_version == version; });
    for (int i = 0; i < 2; ++i) {
        const auto &a = prior.sample;
        const auto next = s.live([&](const TelemetrySample &b) {
            return b.global_control_version == version && b.recv_real_utc_ms > a.recv_real_utc_ms + 400;
        });
        const auto &b = next.sample;
        const auto real = b.recv_real_utc_ms - a.recv_real_utc_ms;
        const auto process = b.process_time_ms - a.process_time_ms;
        log("cadence x%1 n=%2..%3 receive_ms=%4 process_ms=%5", speed / 100, a.sample_seq,
            b.sample_seq, real, process);
        CHECK(real >= 750 && real <= 1250);
        CHECK(process == (b.sample_seq - a.sample_seq) * s.config.process_sample_interval_ms);
        CHECK(speed == 100 ? (process >= 500 && process <= 1500)
                           : (process >= 8500 && process <= 11500));
        prior = next;
    }
    return prior;
}

static void exerciseFault(Session &s, FaultBit fault, std::uint64_t job)
{
    const auto before = s.visuals.back().sample;
    CHECK(before.feed_rate_centi_mm_s && before.material_flow_mg_per_min);
    const auto bit = faultMask(fault);
    const auto injected = s.execute(intent(CommandType::InjectFault, FaultCommandParams{fault}));
    CHECK(injected.evidence.fault_mask == bit);
    const auto failed = s.live([&](const TelemetrySample &a) {
        return a.device_version == injected.evidence.applied_device_version;
    });
    const auto &a = failed.sample;
    printSample("fault", failed);
    CHECK(a.job_id == job && a.device_state == DeviceState::Fault && a.fault_mask == bit);
    CHECK(failed.active_fault_mask == bit && !a.feed_rate_centi_mm_s && !a.material_flow_mg_per_min);
    CHECK(a.filament_consumed_delta_mg == 0);
    if (fault == FaultBit::HotendOverTemperature) {
        CHECK(a.hotend_temperature_centi_c > 26500);
    }
    if (fault == FaultBit::HeaterFailure) {
        CHECK(a.heater_power_centi_pct == 10000);
        CHECK(a.hotend_temperature_centi_c < before.hotend_temperature_centi_c);
    }
    const auto cleared = s.execute(intent(CommandType::ClearFault, FaultCommandParams{fault}));
    CHECK(!cleared.evidence.fault_mask);
    const auto restored = s.live([&](const TelemetrySample &b) {
        return b.device_version == cleared.evidence.applied_device_version
            && b.hotend_temperature_centi_c >= 20000 && b.hotend_temperature_centi_c < 26500;
    });
    const auto &b = restored.sample;
    printSample("restored", restored);
    CHECK(b.job_id == job && b.device_state == DeviceState::Printing);
    CHECK(!b.fault_mask && !restored.active_fault_mask);
    CHECK(b.feed_rate_centi_mm_s && b.material_flow_mg_per_min && b.filament_consumed_delta_mg);
    CHECK(b.progress_centi_pct > a.progress_centi_pct && b.filament_remaining_mg < a.filament_remaining_mg);
}

void motionAndExport()
{
    Controlled c;
    auto &s = c.s;
    c.start();
    const auto filter = s.filter();
    const auto start = s.execute(insertJob());
    const auto job = jobId(start);
    s.live([&](const TelemetrySample &a) { return a.job_id == job; });
    const auto original = cadence(s, 100, start.evidence.applied_global_control_version);
    const auto fast = s.execute(intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000}));
    cadence(s, 1000, fast.evidence.applied_global_control_version);
    for (const auto fault : {FaultBit::HotendOverTemperature, FaultBit::FilamentRunout,
                             FaultBit::HeaterFailure, FaultBit::MotorStall}) {
        exerciseFault(s, fault, job);
    }

    const auto cancel = s.execute(intent(CommandType::CancelJob, CancelJobCommandParams{job}));
    const auto canceled = s.repo->tasks(filter);
    CHECK(canceled.size() == 1 && canceled[0].state == TaskTerminalState::Canceled);
    CHECK(canceled[0].job_id == job && canceled[0].cmd_id == cancel.request.cmd_id);
    const auto second = jobId(s.execute(insertJob(2)));
    CHECK(second > job);
    CHECK(QTest::qWaitFor([&] { return s.repo->tasks(filter).size() == 2; }, 6000));
    const auto tasks = s.repo->tasks(filter);
    CHECK(tasks.size() == 2);
    const auto &done = tasks.front().job_id == second ? tasks.front() : tasks.back();
    CHECK(done.state == TaskTerminalState::Completed && done.job_id == second && !done.cmd_id);
    const auto last = findSample(s.repo->history(filter), done.sample_seq);
    CHECK(last.sample.progress_centi_pct == 10000 && last.sample.remaining_time_s == 0);
    CHECK(last.sample.job_id == second && last.sample.current_layer == 2);
    log("tasks Canceled job=%1 cmd=%2 Completed job=%3 n=%4", job, cancel.request.cmd_id,
        second, done.sample_seq);
    const auto slow = s.execute(intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{100}));
    cadence(s, 100, slow.evidence.applied_global_control_version);
    c.stop();
    s.close();
    s.repo = createDataRepository(s.database.toStdString());
    CHECK(findSample(s.repo->history(filter), original.sample.sample_seq).sample == original.sample);
    checkColdFlow(c, filter);
    checkStatisticsAndCsv(s, filter);
}

} // namespace wave

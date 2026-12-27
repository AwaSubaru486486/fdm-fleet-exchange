#include "control.h"

#include <algorithm>

namespace wave {

void recovery()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    const auto old = s.filter();
    const auto pid = s.process.pid;
    const auto creation = s.process.creation;
    s.execute(intent(CommandType::InjectFault, FaultCommandParams{FaultBit::HotendOverTemperature}));
    const auto live = s.live([](const TelemetrySample &a) {
        return a.hotend_temperature_centi_c > 26500 && a.fault_mask == 1;
    });
    CHECK(QTest::qWaitFor([&] {
        const auto rows = s.repo->history(old);
        return !rows.empty() && rows.back().sample.sample_seq >= live.sample.sample_seq;
    }));
    const auto events = s.repo->alarms(old);
    const auto hot = std::find_if(events.begin(), events.end(), [](const auto &r) {
        return r.rule_id == 1 && r.phase == AlarmPhase::Active && !r.acknowledged;
    });
    CHECK(hot != events.end());

    // 保留未决意图，直到原模拟器已证实退出且另一身份完成握手。
    c.command("DROP_ACK 2");
    const auto pending = s.send(intent(CommandType::InjectFault, FaultCommandParams{FaultBit::MotorStall}));
    CHECK(pending.request.cmd_id == 2);
    s.live([](const auto &a) { return (a.fault_mask & faultMask(FaultBit::MotorStall)) != 0; });
    auto unconfirmed = old;
    unconfirmed.only_pending_commands = true;
    CHECK(s.repo->commands(unconfirmed).size() == 1);

    c.command("BREAK_CHANNEL both 12000");
    CHECK(QTest::qWaitFor([&] {
        return !s.health.ctrl_handshake_ready && !s.health.data_handshake_ready
            && s.health.simulator_state == SimulatorProcessState::LinkLostUnverified;
    }));
    CHECK(s.process.alive() && !s.health.can_recover_simulator && !s.controller->recoverSimulator());
    QElapsedTimer duplicateTimer;
    duplicateTimer.start();
    QProcess duplicate;
    duplicate.start(argument("--simulator-path"), c.args);
    CHECK(duplicate.waitForStarted(3000) && duplicate.waitForFinished(3000));
    CHECK(duplicate.exitStatus() == QProcess::NormalExit && duplicate.exitCode() == 42);
    CHECK(s.process.alive() && c.simulator.processId() == pid);
    log("LinkLostUnverified old_pid=%1 recover=denied duplicate_exit=42 elapsed_ms=%2",
        pid, duplicateTimer.elapsed());

    QElapsedTimer crash;
    crash.start();
    c.command("CRASH_NOW");
    CHECK(QTest::qWaitFor([&] {
        return s.health.simulator_state == SimulatorProcessState::CrashedExited
            && s.health.can_recover_simulator && c.simulator.state() == QProcess::NotRunning;
    }, 5000));
    CHECK(!s.process.alive() && s.process.exitCode() == 70 && c.simulator.exitCode() == 70);
    CHECK(!s.health.can_dispatch_command);
    CHECK(s.repo->commands(unconfirmed).size() == 1);
    log("CrashedExited pid=%1 exit=70 recover=allowed detected_ms=%2", pid, crash.elapsed());
    CHECK(s.controller->recoverSimulator());
    CHECK(!s.controller->recoverSimulator());
    s.waitReady();
    CHECK(s.process.pid != pid && s.process.creation != creation);
    CHECK(s.health.active_batch_id != old.run_batch_id && !s.health.can_recover_simulator);
    const auto current = s.live([](const TelemetrySample &a) { return a.device_state == DeviceState::Idle; });
    CHECK(!current.unacknowledged_count && !current.active_fault_mask);
    const auto archived = s.repo->alarms(old);
    const auto frozen = std::find_if(archived.begin(), archived.end(), [&](const auto &r) {
        return r.event_id == hot->event_id && r.run_batch_id == old.run_batch_id;
    });
    CHECK(frozen != archived.end() && frozen->phase == AlarmPhase::BatchEndedRecoveryUnknown);
    CHECK(frozen->ended_utc_ms && !frozen->acknowledged);
    CHECK(std::none_of(archived.begin(), archived.end(), [](const auto &r) {
        return r.phase == AlarmPhase::Active;
    }));
    CHECK(findSample(s.repo->history(old), live.sample.sample_seq).sample == live.sample);
    log("recovery old=%1 new=%2 new_pid=%3 old_n=%4 event=%5 BatchEndedRecoveryUnknown",
        batchHex(old.run_batch_id), batchHex(current.run_batch_id), s.process.pid,
        live.sample.sample_seq, frozen->event_id);
    s.stop();
    s.close();
    auto reopened = createDataRepository(s.database.toStdString());
    const auto records = reopened->commands(old);
    CHECK(records.size() == 2 && reopened->commands(unconfirmed).empty());
    const auto &last = records.back();
    CHECK(last.request.cmd_id == 2 && last.request.param_digest == pending.request.param_digest);
    CHECK(last.lifecycle == CommandLifecycle::UnknownStopped && !last.has_evidence);
    CHECK(last.archive_status == ArchiveStatus::Committed && last.exec_status == CommandExecStatus::Unknown);
    reopened->close();
    log("B04/B05 verified exit before new identity, reopen old cmd=2 UnknownStopped archive=Committed");
}

} // namespace wave

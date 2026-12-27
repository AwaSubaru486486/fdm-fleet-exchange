#include "session.h"

#include <algorithm>

namespace wave {

static std::vector<AlarmRecord> alarms(Session &s, std::uint64_t rule)
{
    auto rows = s.repo->alarms(s.filter());
    std::erase_if(rows, [rule](const AlarmRecord &r) { return r.rule_id != rule; });
    return rows;
}

static AlarmRecord event(Session &s, std::uint64_t rule, size_t count, AlarmPhase phase)
{
    std::vector<AlarmRecord> rows;
    CHECK(QTest::qWaitFor([&] {
        rows = alarms(s, rule);
        return rows.size() == count && rows.back().phase == phase;
    }));
    const auto &r = rows.back();
    CHECK(r.run_batch_id == s.health.active_batch_id && r.device_id == 37);
    log("alarm rule=%1 v=%2 id=%3 count=%4 phase=%5 acknowledged=%6 reminders=%7 anchor_ms=%8",
        rule, r.rule_version, r.event_id, count, int(r.phase), int(r.acknowledged),
        r.reminder_count, r.last_reminded_process_ms);
    return r;
}

static AlarmRule ruleById(Session &s, std::uint64_t id)
{
    const auto rules = s.repo->rules();
    const auto it = std::find_if(rules.begin(), rules.end(),
                                 [id](const AlarmRule &rule) { return rule.rule_id == id; });
    CHECK(it != rules.end());
    return *it;
}

static AlarmRule changeLimit(Session &s, std::uint64_t id, std::int64_t threshold)
{
    auto rule = ruleById(s, id);
    rule.threshold_value = threshold;
    CHECK(s.controller->updateRule(rule).status == ArchiveStatus::Committed);
    const auto saved = ruleById(s, id);
    CHECK(saved.threshold_value == threshold && saved.rule_version == rule.rule_version + 1);
    log("updateRule id=%1 version=%2 threshold=%3 below=%4 committed=1", id,
        saved.rule_version, threshold, int(saved.trigger_below));
    return saved;
}

static DeviceVisualState overheat(Session &s, bool on)
{
    const auto cmd = on ? CommandType::InjectFault : CommandType::ClearFault;
    const auto receipt = s.execute(intent(cmd, FaultCommandParams{FaultBit::HotendOverTemperature}));
    const auto v = s.live([&](const TelemetrySample &a) {
        return a.device_version == receipt.evidence.applied_device_version
            && (a.hotend_temperature_centi_c > 26500) == on;
    });
    CHECK(v.active_fault_mask == (on ? faultMask(FaultBit::HotendOverTemperature) : 0));
    return v;
}

void alarmsAndRules()
{
    Session s;
    // 固定场景隔离越限规则，使徽标能严格比较 1 → 1 → 0。
    s.config.initial_rules = {30000, 100000, 12000};
    s.start();
    const auto active = overheat(s, true);
    const auto raised = event(s, 1, 1, AlarmPhase::Active);
    CHECK(raised.reminder_count == 1 && raised.has_remind_anchor && !raised.acknowledged);
    CHECK(active.unacknowledged_count == 1 && raised.effective_threshold == 26500);
    const auto clear = overheat(s, false);
    const auto recovered = event(s, 1, 1, AlarmPhase::RecoveredPhysical);
    CHECK(recovered.event_id == raised.event_id && recovered.ended_utc_ms && !recovered.acknowledged);
    CHECK(clear.unacknowledged_count == 1 && !clear.active_fault_mask);
    CHECK(s.controller->acknowledge(raised.run_batch_id, raised.event_id).status == ArchiveStatus::Committed);
    CHECK(QTest::qWaitFor([&] { return s.visuals.back().unacknowledged_count == 0; }));
    CHECK(event(s, 1, 1, AlarmPhase::RecoveredPhysical).acknowledged);
    log("badge recovered=1 active_fault_mask=0 after_ack=0");

    const auto second = overheat(s, true);
    const auto suppressed = event(s, 1, 2, AlarmPhase::Active);
    const auto elapsed = second.sample.process_time_ms - raised.last_reminded_process_ms;
    CHECK(elapsed < 12000 && suppressed.event_id > raised.event_id);
    CHECK(!suppressed.reminder_count && !suppressed.has_remind_anchor);
    const auto hot = changeLimit(s, 1, 30000);
    const auto invalid = event(s, 1, 2, AlarmPhase::InvalidatedByRuleChange);
    CHECK(invalid.event_id == suppressed.event_id && invalid.effective_threshold == 26500);
    CHECK(invalid.rule_version < hot.rule_version && invalid.ended_utc_ms);
    CHECK(QTest::qWaitFor([&] { return s.visuals.back().effective_rule_version == hot.rule_version; }));
    const auto stillHot = s.visuals.back();
    CHECK(stillHot.active_fault_mask && stillHot.sample.hotend_temperature_centi_c == 28500);
    CHECK(stillHot.unacknowledged_count == 1);
    overheat(s, false);
    changeLimit(s, 1, 26500);

    const auto low = changeLimit(s, 5, 2000000);
    CHECK(low.field == TelemetryFieldIndex::RemainingFilament && low.trigger_below);
    const auto prior = s.visuals.back().sample.sample_seq;
    const auto equal = s.live([&](const TelemetrySample &a) { return a.sample_seq > prior; });
    CHECK(equal.sample.filament_remaining_mg == low.threshold_value && alarms(s, 5).empty());
    const auto job = jobId(s.execute(insertJob()));
    const auto below = s.live([&](const TelemetrySample &a) {
        return a.job_id == job && a.filament_remaining_mg < low.threshold_value;
    });
    const auto shortage = event(s, 5, 1, AlarmPhase::Active);
    CHECK(shortage.effective_threshold == low.threshold_value && shortage.rule_version == low.rule_version);
    log("low_mg equal=%1 no_alarm=1 below=%2 raised=1", equal.sample.filament_remaining_mg,
        below.sample.filament_remaining_mg);
    s.live([&](const TelemetrySample &a) {
        return a.process_time_ms >= raised.last_reminded_process_ms + 12000;
    });
    overheat(s, true);
    const auto again = event(s, 1, 3, AlarmPhase::Active);
    CHECK(again.reminder_count == 1 && again.has_remind_anchor);
    CHECK(again.last_reminded_process_ms >= raised.last_reminded_process_ms + 12000);
    CHECK(again.rule_version == hot.rule_version + 1 && again.effective_threshold == 26500);
    log("suppression window_ms=12000 inside_ms=%1 outside_ms=%2 events=3 reminders=1,0,1",
        elapsed, again.last_reminded_process_ms - raised.last_reminded_process_ms);
    s.stop();
}

void resume()
{
    Session s;
    s.start();
    const auto filter = s.filter();
    const auto pid = s.process.pid;
    const auto creation = s.process.creation;
    const auto saved = changeLimit(s, 1, 27000);
    const auto insert = s.execute(insertJob());
    const auto oldJob = jobId(insert);
    const auto before = overheat(s, true);
    const auto old = event(s, 1, 1, AlarmPhase::Active);
    const auto priorCommands = s.repo->commands(filter);
    CHECK(old.effective_threshold == 27000 && old.rule_version == saved.rule_version);
    CHECK(priorCommands.size() == 2 && before.sample.job_id == oldJob);
    s.close();
    CHECK(s.process.alive());
    log("closed 03+04 pid=%1 alive=1 batch=%2 job=%3 n=%4 event=%5", pid,
        batchHex(filter.run_batch_id), oldJob, before.sample.sample_seq, old.event_id);
    s.start();
    CHECK(s.process.pid == pid && s.process.creation == creation && s.process.alive());
    CHECK(s.health.active_batch_id == filter.run_batch_id);
    const auto restored = ruleById(s, 1);
    CHECK(restored.rule_version == saved.rule_version && restored.threshold_value == 27000);
    const auto current = event(s, 1, 1, AlarmPhase::Active);
    CHECK(current.event_id == old.event_id && current.raised_utc_ms == old.raised_utc_ms);
    CHECK(!current.acknowledged && s.visuals.back().unacknowledged_count > 0);
    CHECK(current.last_reminded_process_ms == old.last_reminded_process_ms);
    CHECK(findSample(s.repo->history(filter), before.sample.sample_seq).sample == before.sample);
    const auto orders = s.repo->commands(filter);
    CHECK(orders.size() == 2 && orders.back().evidence == priorCommands.back().evidence);
    overheat(s, false);
    event(s, 1, 1, AlarmPhase::RecoveredPhysical);
    const auto cancel = s.execute(intent(CommandType::CancelJob, CancelJobCommandParams{oldJob}));
    const auto next = s.execute(insertJob());
    CHECK(cancel.request.cmd_id > priorCommands.back().request.cmd_id);
    CHECK(cancel.issued_ctrl_gen > priorCommands.back().issued_ctrl_gen);
    CHECK(next.request.cmd_id > cancel.request.cmd_id && jobId(next) > oldJob);
    overheat(s, true);
    const auto fresh = event(s, 1, 2, AlarmPhase::Active);
    CHECK(fresh.event_id > old.event_id);
    const auto all = s.repo->commands(filter);
    CHECK(all.size() == 6 && all[2].request.cmd_id > priorCommands.back().request.cmd_id);
    log("resume same_pid=%1 batch=%2 threshold=%3 old_n=%4 cmd=%5..%6 job=%7..%8 event=%9..%10",
        pid, batchHex(filter.run_batch_id), restored.threshold_value, before.sample.sample_seq,
        priorCommands.back().request.cmd_id, next.request.cmd_id, oldJob, jobId(next),
        old.event_id, fresh.event_id);
    s.stop();
}

void firstOverrides()
{
    Session s;
    s.config.process_sample_interval_ms = 1000;
    s.config.initial_rules = {3000, 100000, 12000};
    s.start();
    const auto f = s.filter();
    const auto first = overheat(s, true).sample;
    const auto active = event(s, 1, 1, AlarmPhase::Active);
    CHECK(active.rule_version == 1 && active.effective_threshold == 26500);
    const auto hotAt = [&](unsigned elapsed) {
        const auto point = s.live([&](const auto &a) {
            return a.process_time_ms >= first.process_time_ms + elapsed;
        }).sample;
        CHECK(point.process_time_ms == first.process_time_ms + elapsed);
        CHECK(point.hotend_temperature_centi_c == 28500 && point.fault_mask == first.fault_mask);
        CHECK(QTest::qWaitFor([&] {
            const auto rows = s.repo->history(f);
            return !rows.empty() && rows.back().sample.sample_seq == point.sample_seq;
        }));
        return point;
    };
    hotAt(1000);
    CHECK(alarms(s, 2).empty());
    for (const auto id : {1, 2}) {
        auto rule = ruleById(s, id);
        CHECK(!rule.device_id && rule.rule_version == 1 && rule.threshold_value == 26500);
        CHECK(id == 1 || (rule.kind == AlarmRuleKind::Sustained && rule.duration_ms == 3000));
        rule.device_id = 37;
        rule.threshold_value = id == 1 ? 30000 : 27500;
        CHECK(s.controller->updateRule(rule).status == ArchiveStatus::Committed);
        const auto saved = s.repo->rules();
        for (const auto device : {0u, 37u}) {
            CHECK(std::count_if(saved.begin(), saved.end(), [&](const AlarmRule &r) {
                return r.rule_id == rule.rule_id && r.device_id == device
                    && r.rule_version == (device ? 2u : 1u)
                    && r.threshold_value == (device ? rule.threshold_value : 26500);
            }) == 1);
        }
    }
    const auto start = hotAt(2000);
    const auto invalid = event(s, 1, 1, AlarmPhase::InvalidatedByRuleChange);
    CHECK(invalid.event_id == active.event_id && invalid.rule_version == 1);
    CHECK(invalid.ended_utc_ms && invalid.effective_threshold == 26500);
    // 全场计时已满 3 s 时，新窗口才过 1 s。两个版本的阈值一直都被越过。
    for (const auto elapsed : {3000, 4000}) {
        hotAt(elapsed);
        CHECK(alarms(s, 2).empty());
    }
    const auto end = hotAt(5000);
    const auto raised = event(s, 2, 1, AlarmPhase::Active);
    CHECK(raised.rule_version == 2 && raised.effective_threshold == 27500);
    CHECK(raised.has_remind_anchor && raised.last_reminded_process_ms == end.process_time_ms);
    CHECK(raised.last_reminded_process_ms == start.process_time_ms + 3000);
    s.stop();
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    const auto rows = db->alarms(f);
    CHECK(rows.size() == 2 && rows[0].event_id == active.event_id);
    CHECK(rows[0].phase == AlarmPhase::InvalidatedByRuleChange && rows[1].rule_version == 2);
    db->close();
    log("R2-04 device=37 hot=28500 fleet=v1 override=v2 limit=26500->30000 "
        "event=%1 InvalidatedByRuleChange=1 RecoveredPhysical=0 sustained_limit=27500 "
        "fleet_start_ms=%2 override_start_ms=%3 raised_ms=%4 new_window_ms=3000",
        active.event_id, first.process_time_ms, start.process_time_ms, end.process_time_ms);
}

} // namespace wave

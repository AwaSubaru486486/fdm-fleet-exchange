#include "alarms.h"

#include <algorithm>
#include <utility>

namespace fdm::server {

using Field = TelemetryFieldIndex;
using Kind = AlarmRuleKind;

std::vector<AlarmRule> initialRules(const FleetInitConfig &config)
{
    const FleetDeviceConfig base;
    const InitialRules &initial = config.initial_rules;
    AlarmRule hot;
    hot.rule_id = 1;
    hot.rule_version = 1;
    hot.threshold_value = base.hotend_limit_centi_c;
    hot.duration_ms = initial.overtemp_duration_ms;
    hot.rate_threshold_per_s = initial.temp_rate_limit_centi_c_per_s;
    hot.suppression_window_ms = initial.suppression_window_ms;
    AlarmRule sustained = hot;
    sustained.rule_id = 2;
    sustained.kind = Kind::Sustained;
    sustained.severity = AlarmSeverity::Critical;
    AlarmRule rise = hot;
    rise.rule_id = 3;
    rise.kind = Kind::RateOfChange;
    AlarmRule bed = hot;
    bed.rule_id = 4;
    bed.field = Field::BedTemperature;
    bed.threshold_value = base.bed_limit_centi_c;
    AlarmRule low = hot;
    low.rule_id = 5;
    low.field = Field::RemainingFilament;
    low.threshold_value = base.low_filament_threshold_mg;
    low.trigger_below = true;
    low.severity = AlarmSeverity::Info;
    AlarmRule link = hot;
    link.rule_id = 6;
    link.field = Field::DeviceState;
    link.clock = AlarmClock::Real;
    link.threshold_value = config.offline_timeout_ms;
    std::vector<AlarmRule> result {hot, sustained, rise, bed, low, link};

    // Device overrides retain their fleet ID. These are the versions for
    // an empty database. Planning also accounts for persisted edits.
    std::map<std::uint64_t, std::uint32_t> versions;
    for (const auto &rule : result) {
        versions[rule.rule_id] = rule.rule_version;
    }
    for (const auto &device : config.devices) {
        for (AlarmRule rule : {hot, sustained, bed, low}) {
            std::int64_t limit = device.hotend_limit_centi_c;
            if (rule.field == Field::BedTemperature) {
                limit = device.bed_limit_centi_c;
            } else if (rule.field == Field::RemainingFilament) {
                limit = device.low_filament_threshold_mg;
            }
            if (limit != rule.threshold_value) {
                rule.device_id = device.device_id;
                rule.rule_version = ++versions[rule.rule_id];
                rule.threshold_value = limit;
                result.push_back(rule);
            }
        }
    }
    return result;
}

static std::int64_t fieldValue(const TelemetrySample &sample, Field field)
{
    switch (field) {
    case Field::HotendTemperature: return sample.hotend_temperature_centi_c;
    case Field::BedTemperature: return sample.bed_temperature_centi_c;
    case Field::HeaterPower: return sample.heater_power_centi_pct;
    case Field::FanSpeedCentiPct: return sample.fan_speed_centi_pct;
    case Field::FeedRate: return sample.feed_rate_centi_mm_s;
    case Field::MaterialFlow: return sample.material_flow_mg_per_min;
    case Field::CurrentLayer: return sample.current_layer;
    case Field::TotalLayers: return sample.total_layers;
    case Field::Progress: return sample.progress_centi_pct;
    case Field::RemainingTime: return sample.remaining_time_s;
    case Field::RemainingFilament: return sample.filament_remaining_mg;
    case Field::ConsumedDelta: return sample.filament_consumed_delta_mg;
    default: return 0;
    }
}

void AlarmBook::restore(const std::vector<AlarmRecord> &events)
{
    for (auto record : events) {
        const BatchId &batch = record.run_batch_id;
        high_[batch] = std::max(high_[batch], record.event_id);
        const Key key {batch, record.device_id, record.rule_id};
        if (record.clock == AlarmClock::Real && record.has_remind_anchor) {
            // UTC may have jumped while the console was down. Do not compare
            // elapsed values from separate QElapsedTimer lifetimes.
            anchors_[key].lost = true;
            if (!record.remind_anchor_unknown_after_restart) {
                record.remind_anchor_unknown_after_restart = true;
                changes_.push_back(record);
            }
        } else if (record.has_remind_anchor) {
            Anchor &anchor = anchors_[key];
            anchor.known = true;
            anchor.time = std::max(anchor.time, record.last_reminded_process_ms);
        }
        if (!record.acknowledged || record.phase == AlarmPhase::Active) {
            events_[{batch, record.event_id}] = record;
        }
    }
}

void AlarmBook::select(const BatchId &batch, std::uint64_t utc)
{
    batch_ = batch;
    active_.clear();
    windows_.clear();
    counts_.clear();
    for (auto &[id, record] : events_) {
        if (record.run_batch_id != batch) {
            if (record.phase == AlarmPhase::Active) {
                end(record, AlarmPhase::BatchEndedRecoveryUnknown, utc);
            }
            continue;
        }
        if (record.phase == AlarmPhase::Active) {
            const Key key {batch, record.device_id, record.rule_id};
            active_[key] = record.event_id;
            windows_[key].interrupted = true;
        }
        if (!record.acknowledged) {
            badge(record, true);
        }
    }
    std::erase_if(anchors_, [&](const auto &entry) { return std::get<0>(entry.first) != batch; });
}

static bool compatible(const AlarmRule &saved, const AlarmRule &expected)
{
    return saved.field == expected.field && saved.kind == expected.kind
        && saved.trigger_below == expected.trigger_below && saved.clock == expected.clock;
}

static bool nextVersion(const RuleMap &rules, AlarmRule &rule)
{
    std::uint32_t highest = 0;
    for (auto it = rules.lower_bound({rule.rule_id, 0});
         it != rules.end() && it->first.first == rule.rule_id; ++it) {
        highest = std::max(highest, it->second.rule_version);
    }
    if (highest == UINT32_MAX) {
        return false;
    }
    rule.rule_version = highest + 1;
    return true;
}

static std::string overrideConflict(const RuleMap &rules, const AlarmRule *edit = nullptr)
{
    using Target = std::tuple<std::uint32_t, Field, Kind, AlarmClock>;
    std::map<Target, std::uint64_t> owners;
    auto check = [&](const AlarmRule &rule) -> std::string {
        if (!rule.device_id) {
            return {};
        }
        const auto base = rules.find({rule.rule_id, 0});
        const Target target {rule.device_id, rule.field, rule.kind, rule.clock};
        const auto [owner, inserted] = owners.emplace(target, rule.rule_id);
        if (base != rules.end() && compatible(base->second, rule)
            && (inserted || owner->second == rule.rule_id)) {
            return {};
        }
        const auto prefix = "逐机规则冲突，设备 " + std::to_string(rule.device_id)
            + " 的规则 " + std::to_string(rule.rule_id);
        if (base == rules.end()) {
            return prefix + " 缺少同编号全场规则";
        }
        if (!compatible(base->second, rule)) {
            return prefix + " 与全场规则结构冲突";
        }
        return prefix + " 与规则 " + std::to_string(owner->second) + " 重复覆盖同一指标";
    };
    for (const auto &[key, rule] : rules) {
        if (auto error = check(rule); !error.empty()) {
            return error;
        }
    }
    return edit ? check(*edit) : std::string{};
}

std::string AlarmBook::loadRules(const std::vector<AlarmRule> &saved,
                                 const std::vector<AlarmRule> &required)
{
    RuleMap checked;
    for (const auto &rule : saved) {
        if (!checked.emplace(RuleKey{rule.rule_id, rule.device_id}, rule).second) {
            return "规则冲突，存储中存在重复的规则与设备编号";
        }
    }
    if (auto error = overrideConflict(checked); !error.empty()) {
        return error;
    }
    for (const auto &rule : required) {
        const auto it = checked.find({rule.rule_id, rule.device_id});
        if (it == checked.end() || !compatible(it->second, rule)) {
            return "初始规则回读不完整或结构冲突";
        }
    }
    rules_ = std::move(checked);
    return {};
}

std::string AlarmBook::planRules(const std::vector<AlarmRule> &expected,
                                 std::vector<AlarmRule> &missing) const
{
    RuleMap planned = rules_;
    for (auto rule : expected) {
        const RuleKey key {rule.rule_id, rule.device_id};
        const auto saved = planned.find(key);
        if (saved != planned.end()) {
            if (!compatible(saved->second, rule)) {
                return "初始规则结构冲突，已保留原规则";
            }
            continue;
        }
        if (rule.device_id && !nextVersion(planned, rule)) {
            return "逐机规则版本已耗尽，无法补齐";
        }
        planned.emplace(key, rule);
        missing.push_back(rule);
    }
    // Validate the union before the first write, even on a complete database.
    return overrideConflict(planned);
}

void AlarmBook::install(const AlarmRule &rule)
{
    rules_[{rule.rule_id, rule.device_id}] = rule;
}

bool AlarmBook::prepare(AlarmRule &rule) const
{
    if (!rule.rule_id || rule.clock != AlarmClock::Process || rule.field >= Field::JobId
        || rule.kind < Kind::OverLimit || rule.kind > Kind::RateOfChange
        || rule.severity > AlarmSeverity::Critical
        || (rule.kind == Kind::Sustained && !rule.duration_ms)
        || (rule.kind == Kind::RateOfChange && !rule.rate_threshold_per_s)) {
        return false;
    }
    const auto old = rules_.find({rule.rule_id, rule.device_id});
    if (old != rules_.end() && !compatible(old->second, rule)) {
        return false;
    }
    if (rule.device_id && !overrideConflict(rules_, &rule).empty()) {
        return false;
    }
    return nextVersion(rules_, rule);
}

bool AlarmBook::applies(const AlarmRule &rule, std::uint32_t device) const
{
    if (rule.device_id) {
        return rule.device_id == device;
    }
    for (const auto &[id, other] : rules_) {
        if (other.device_id == device && other.field == rule.field && other.kind == rule.kind
            && other.clock == rule.clock) {
            return false;
        }
    }
    return true;
}

void AlarmBook::interrupt(std::uint32_t device)
{
    for (auto &[key, window] : windows_) {
        if (std::get<1>(key) == device) {
            window.previous = false;
            window.timing = false;
            window.interrupted = true;
        }
    }
}

void AlarmBook::sample(DeviceVisualState &state)
{
    state.effective_rule_version = 0;
    for (const auto &[id, rule] : rules_) {
        if (rule.clock != AlarmClock::Process || rule.field >= Field::JobId) {
            continue;
        }
        const Key key {batch_, state.sample.device_id, rule.rule_id};
        if (applies(rule, state.sample.device_id)) {
            state.effective_rule_version = std::max(state.effective_rule_version, rule.rule_version);
            evaluate(state, rule);
        } else if (!rule.device_id && active_.contains(key)
                   && !rules_.contains({rule.rule_id, state.sample.device_id})) {
            end(events_.at({batch_, active_.at(key)}), AlarmPhase::InvalidatedByRuleChange,
                state.sample.recv_real_utc_ms);
            active_.erase(key);
        }
    }
    summarize(state);
}

void AlarmBook::evaluate(DeviceVisualState &state, const AlarmRule &rule)
{
    const auto &s = state.sample;
    const Key key {batch_, s.device_id, rule.rule_id};
    Window &window = windows_[key];
    if (s.field_states.get(rule.field) != FieldStatus::Valid) {
        window.previous = false;
        window.timing = false;
        window.interrupted = true;
        return;
    }
    if (window.version != rule.rule_version) {
        const bool interrupted = window.interrupted;
        window = {};
        window.version = rule.rule_version;
        window.interrupted = interrupted;
    }
    const auto time = s.process_time_ms;
    const auto value = fieldValue(s, rule.field);
    const bool outside = rule.trigger_below ? value < rule.threshold_value : value > rule.threshold_value;
    bool trigger = outside;
    bool clear = !outside && !window.interrupted;
    if (rule.kind == Kind::Sustained) {
        if (outside && !window.timing) {
            window.since = time;
        }
        window.timing = outside;
        trigger = outside && time >= window.since && time - window.since >= rule.duration_ms;
    } else if (rule.kind == Kind::RateOfChange) {
        trigger = clear = false;
        if (window.previous && time > window.time) {
            const long double rate = (value - window.value) * 1000.0L / (time - window.time);
            trigger = rule.rate_threshold_per_s > 0 ? rate > rule.rate_threshold_per_s
                                                   : rate < rule.rate_threshold_per_s;
            clear = !trigger;
        }
    }
    window.previous = true;
    window.interrupted = false;
    window.time = time;
    window.value = value;
    transition(key, rule, trigger, clear, time, s.recv_real_utc_ms);
}

void AlarmBook::communication(DeviceVisualState &state, std::uint64_t elapsed, std::uint64_t utc)
{
    for (const auto &[id, rule] : rules_) {
        if (rule.clock == AlarmClock::Real && applies(rule, state.sample.device_id)) {
            const Key key {batch_, state.sample.device_id, rule.rule_id};
            transition(key, rule, state.offline, !state.offline, elapsed, utc);
        }
    }
    summarize(state);
}

void AlarmBook::transition(const Key &key, const AlarmRule &rule, bool trigger, bool clear,
                           std::uint64_t time, std::uint64_t utc)
{
    const auto open = active_.find(key);
    if (open != active_.end()) {
        AlarmRecord &record = events_.at({batch_, open->second});
        if (clear) {
            const bool changed = record.rule_version != rule.rule_version
                && windows_[key].confirmedVersion != rule.rule_version;
            end(record, changed ? AlarmPhase::InvalidatedByRuleChange
                                : AlarmPhase::RecoveredPhysical, utc);
            active_.erase(open);
            if (record.acknowledged) {
                events_.erase({batch_, record.event_id});
            }
        } else if (trigger) {
            windows_[key].confirmedVersion = rule.rule_version;
        }
        return;
    }
    if (!trigger || exhausted()) {
        return;
    }

    AlarmRecord record;
    record.run_batch_id = batch_;
    record.event_id = ++high_[batch_];
    record.device_id = std::get<1>(key);
    record.rule_id = rule.rule_id;
    record.rule_version = rule.rule_version;
    record.raised_utc_ms = utc;
    record.severity = rule.severity;
    record.effective_threshold = rule.kind == Kind::RateOfChange
        ? rule.rate_threshold_per_s : rule.threshold_value;
    record.clock = rule.clock;
    Anchor &anchor = anchors_[key];
    record.remind_anchor_unknown_after_restart = anchor.lost;
    if (!anchor.known || (time >= anchor.time && time - anchor.time >= rule.suppression_window_ms)) {
        // Only an actual reminder advances the half-open suppression window.
        anchor = {true, false, time};
        record.reminder_count = 1;
        record.has_remind_anchor = true;
        if (rule.clock == AlarmClock::Process) {
            record.last_reminded_process_ms = time;
        } else {
            record.last_reminded_real_utc_ms = utc;
        }
    }
    events_[{batch_, record.event_id}] = record;
    active_[key] = record.event_id;
    badge(record, true);
    changes_.push_back(record);
}

void AlarmBook::end(AlarmRecord &record, AlarmPhase phase, std::uint64_t utc)
{
    record.phase = phase;
    record.ended_utc_ms = utc;
    // If a confirmation is in flight, finishAck will archive the ending
    // together with the actual confirmation result, in the correct order.
    if (!acknowledging_.contains({record.run_batch_id, record.event_id})) {
        changes_.push_back(record);
    }
}

bool AlarmBook::exhausted() const
{
    const auto it = high_.find(batch_);
    return it != high_.end() && it->second == UINT64_MAX;
}

void AlarmBook::badge(const AlarmRecord &record, bool add)
{
    auto &counts = counts_[record.device_id];
    auto &count = counts.at(static_cast<unsigned>(record.severity));
    if (add) {
        ++count;
    } else if (count) {
        --count;
    }
}

void AlarmBook::summarize(DeviceVisualState &state) const
{
    state.unacknowledged_count = 0;
    state.highest_unacknowledged = AlarmSeverity::Info;
    const auto it = counts_.find(state.sample.device_id);
    if (it != counts_.end()) {
        for (unsigned i = 0; i < it->second.size(); ++i) {
            if (it->second[i]) {
                state.unacknowledged_count += it->second[i];
                state.highest_unacknowledged = static_cast<AlarmSeverity>(i);
            }
        }
    }
}

bool AlarmBook::beginAck(const BatchId &batch, std::uint64_t event, AlarmRecord &record)
{
    const auto it = events_.find({batch, event});
    if (it == events_.end() || it->second.acknowledged
        || !acknowledging_.insert(it->first).second) {
        return false;
    }
    record = it->second;
    record.acknowledged = true;
    return true;
}

void AlarmBook::finishAck(const AlarmRecord &submitted, bool committed)
{
    const EventKey key {submitted.run_batch_id, submitted.event_id};
    acknowledging_.erase(key);
    auto &record = events_.at(key);
    record.acknowledged = committed;
    if (committed && record.run_batch_id == batch_) {
        badge(record, false);
    }
    if (record.phase != submitted.phase) {
        changes_.push_back(record);
    }
    if (committed && record.phase != AlarmPhase::Active) {
        events_.erase(key);
    }
}

std::vector<AlarmRecord> AlarmBook::takeChanges()
{
    return std::exchange(changes_, {});
}

} // namespace fdm::server

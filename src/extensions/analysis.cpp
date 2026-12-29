#include "analysis.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace fdm::extensions {
using namespace common;
using Field = TelemetryFieldIndex;

bool valid(const TelemetrySample &sample, Field field)
{
    return sample.field_states.get(field) == FieldStatus::Valid;
}

bool offline(const DeviceVisualState &point)
{
    return point.offline || (valid(point.sample, Field::DeviceState)
                             && point.sample.device_state == DeviceState::Offline);
}

bool fresh(const DeviceVisualState &point)
{
    return !point.data_stale && !offline(point) && valid(point.sample, Field::DeviceState);
}

bool continuous(const DeviceVisualState &left, const DeviceVisualState &right)
{
    const TelemetrySample &a = left.sample;
    const TelemetrySample &b = right.sample;
    return fresh(left) && fresh(right) && b.sample_seq > a.sample_seq
        && b.sample_seq - a.sample_seq == 1 && b.process_time_ms > a.process_time_ms;
}

namespace {

void validateWindow(const HistoryQueryFilter &filter)
{
    if (!filter.filter_batch) {
        throw std::invalid_argument("数字孪生分析必须限定单个运行批次，禁止跨批查询");
    }
    if (filter.run_batch_id == BatchId{}) {
        throw std::invalid_argument("数字孪生分析的运行批次标识不能全为零");
    }
    if (filter.from_utc_ms > filter.to_utc_ms) {
        throw std::invalid_argument("分析窗口的开始时间不能晚于结束时间");
    }
}

bool inWindow(const HistoryQueryFilter &filter, const BatchId &batch, std::uint32_t id,
              std::uint64_t utc)
{
    return batch == filter.run_batch_id && id != 0
        && (filter.device_id == 0 || filter.device_id == id)
        && utc >= filter.from_utc_ms && utc <= filter.to_utc_ms;
}

using AlarmCounts = std::unordered_map<std::uint32_t, std::int64_t>;

AlarmCounts countEvents(const std::vector<AlarmRecord> &events, const HistoryQueryFilter &filter,
                        WindowAnalysis &window)
{
    AlarmCounts counts;
    std::unordered_set<std::uint64_t> seen;
    for (const AlarmRecord &event : events) {
        if (!inWindow(filter, event.run_batch_id, event.device_id, event.raised_utc_ms)
            || (filter.filter_severity && event.severity != filter.severity)
            || !seen.insert(event.event_id).second) {
            continue;
        }
        ++counts[event.device_id];
        // An alarm may have no telemetry in this window. It still belongs to its zone.
        const auto zone = (event.device_id - 1) / zoneSize;
        if (zone < fixedZones) {
            ++window.zoneAlarms[zone];
        }
    }
    return counts;
}

using Rules = std::unordered_map<std::uint32_t, AlarmRule>;

bool preferred(const AlarmRule &candidate, const AlarmRule &current)
{
    if (candidate.rule_version != current.rule_version) {
        return candidate.rule_version > current.rule_version;
    }
    if (candidate.rule_id != current.rule_id) {
        return candidate.rule_id < current.rule_id;
    }
    // Only a non-unique input can disagree on the same ID and version.
    return candidate.threshold_value > current.threshold_value;
}

Rules lowFilamentRules(const std::vector<AlarmRule> &rules)
{
    // Resolve each stable ID within its own scope before checking its latest semantics.
    using Versions = std::unordered_map<std::uint64_t, std::uint32_t>;
    std::unordered_map<std::uint32_t, Versions> latest;
    for (const AlarmRule &rule : rules) {
        auto &version = latest[rule.device_id][rule.rule_id];
        version = std::max(version, rule.rule_version);
    }

    Rules selected;
    for (const AlarmRule &rule : rules) {
        if (rule.rule_version != latest.at(rule.device_id).at(rule.rule_id)
            || rule.field != Field::RemainingFilament || !rule.trigger_below
            || rule.kind != AlarmRuleKind::OverLimit || rule.clock != AlarmClock::Process) {
            continue;
        }
        const auto current = selected.find(rule.device_id);
        if (current == selected.end() || preferred(rule, current->second)) {
            selected[rule.device_id] = rule;
        }
    }
    return selected;
}

const AlarmRule *ruleFor(const Rules &rules, std::uint32_t id)
{
    auto match = rules.find(id);
    if (match == rules.end()) {
        match = rules.find(0);
    }
    return match == rules.end() ? nullptr : &match->second;
}

Heat measure(const Samples &samples)
{
    Heat heat;
    double printingMs = 0;
    double observedMs = 0;
    const DeviceVisualState *previous = nullptr;
    for (const DeviceVisualState *point : samples) {
        const TelemetrySample &s = point->sample;
        if (fresh(*point)) {
            // Keep the sequence of each reading: a later sample may omit just one field.
            if (valid(s, Field::HotendTemperature)) {
                heat.hotendC = {s.hotend_temperature_centi_c / 100.0, s.sample_seq};
            }
            if (valid(s, Field::BedTemperature)) {
                heat.bedC = {s.bed_temperature_centi_c / 100.0, s.sample_seq};
            }
            if (valid(s, Field::RemainingFilament)) {
                heat.filamentG = {s.filament_remaining_mg / 1000.0, s.sample_seq};
            }
        }
        if (previous && continuous(*previous, *point)) {
            // The state at the left endpoint owns [previous, current) in process time.
            const auto delta = s.process_time_ms - previous->sample.process_time_ms;
            observedMs += delta;
            if (previous->sample.device_state == DeviceState::Printing) {
                printingMs += delta;
            }
        }
        previous = point;
    }
    if (observedMs > 0) {
        heat.utilizationPct = 100.0 * printingMs / observedMs;
    }
    return heat;
}

void compareHotends(WindowAnalysis &window)
{
    std::vector<double> values;
    for (const DeviceAnalysis &device : window.devices) {
        if (device.heat.hotendC.value) {
            values.push_back(*device.heat.hotendC.value);
        }
    }
    if (values.empty()) {
        return;
    }
    const auto middle = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), middle, values.end());
    double median = *middle;
    if (values.size() % 2 == 0) {
        median = (*std::max_element(values.begin(), middle) + *middle) / 2.0;
    }
    window.medianHotendC = median;
    for (DeviceAnalysis &device : window.devices) {
        if (device.heat.hotendC.value) {
            device.heat.deviationC = *device.heat.hotendC.value - median;
        }
    }
}

bool earlier(const DeviceVisualState *left, const DeviceVisualState *right)
{
    return left->sample.sample_seq < right->sample.sample_seq;
}

} // namespace

WindowAnalysis analyze(const IDataReadRepository &repo, const HistoryQueryFilter &filter)
{
    validateWindow(filter);
    WindowAnalysis window;
    if (filter.device_id != 0) {
        window.capacityHint = 1;
    }
    const auto history = repo.history(filter);
    AlarmCounts alarms = countEvents(repo.alarms(filter), filter, window);
    const Rules rules = lowFilamentRules(repo.rules());

    std::unordered_map<std::uint32_t, Samples> groups;
    std::vector<std::uint32_t> deviceOrder;
    for (const DeviceVisualState &point : history) {
        const TelemetrySample &s = point.sample;
        // Match the repository's window when the source clock was unavailable.
        const auto utc = s.sample_real_utc_ms != 0 ? s.sample_real_utc_ms : s.recv_real_utc_ms;
        if (!inWindow(filter, point.run_batch_id, s.device_id, utc)) {
            continue;
        }
        Samples &group = groups[s.device_id];
        if (group.empty()) {
            deviceOrder.push_back(s.device_id);
            if (filter.device_id == 0) {
                window.capacityHint = std::max(window.capacityHint, s.device_id);
            }
        }
        group.push_back(&point);
        ++window.sampleCount;
    }
    window.devices.reserve(deviceOrder.size());
    for (std::uint32_t id : deviceOrder) {
        Samples &samples = groups.at(id);
        if (!std::is_sorted(samples.begin(), samples.end(), earlier)) {
            std::sort(samples.begin(), samples.end(), earlier);
        }
        DeviceAnalysis &device = window.devices.emplace_back();
        device.latest = *samples.back();
        device.sampleCount = static_cast<std::int64_t>(samples.size());
        device.alarmCount = alarms[id];
        device.heat = measure(samples);
        device.refill = forecast(samples, ruleFor(rules, id));
    }
    compareHotends(window);
    return window;
}

} // namespace fdm::extensions

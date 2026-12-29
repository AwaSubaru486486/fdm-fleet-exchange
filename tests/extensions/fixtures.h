#pragma once

#include "console_contracts.h"

#include <QJsonArray>
#include <QJsonObject>

namespace fixtures {
using namespace fdm::common;
using Field = TelemetryFieldIndex;

constexpr BatchId batch {0xab, 0x01, 0xcd, 0xef, 0x23, 0x45, 0x67, 0x89,
                         0x00, 0x10, 0x20, 0x30, 0xff, 0xfe, 0xfd, 0x02};
constexpr BatchId otherBatch {0x02};

inline HistoryQueryFilter wholeBatch()
{
    HistoryQueryFilter filter;
    filter.filter_batch = true;
    filter.run_batch_id = batch;
    return filter;
}

inline DeviceVisualState point(std::uint32_t id, std::uint64_t seq, std::uint64_t processMs,
                               std::uint32_t remaining = 800000)
{
    DeviceVisualState result;
    result.run_batch_id = batch;
    result.source = SampleSource::Live;
    result.offline = false;
    result.data_stale = false;
    auto &s = result.sample;
    s.device_id = id;
    s.sample_seq = seq;
    s.sample_real_utc_ms = seq;
    s.recv_real_utc_ms = seq;
    s.process_time_ms = processMs;
    s.device_state = DeviceState::Printing;
    s.hotend_temperature_centi_c = 20500;
    s.bed_temperature_centi_c = 6100;
    s.filament_remaining_mg = remaining;
    return result;
}

inline DeviceVisualState benchmarkPoint(std::uint32_t id, std::uint32_t seq)
{
    auto p = point(id, seq, 500 * seq, 900000 - 10 * seq);
    p.sample.sample_real_utc_ms = 100000 + 50 * seq;
    p.sample.recv_real_utc_ms = p.sample.sample_real_utc_ms + 1;
    p.sample.hotend_temperature_centi_c += int(id);
    return p;
}

inline AlarmRule lowRule(std::uint32_t id, std::uint32_t version, std::int64_t mg,
                         std::uint64_t ruleId = 5)
{
    AlarmRule rule;
    rule.rule_id = ruleId;
    rule.rule_version = version;
    rule.device_id = id;
    rule.field = Field::RemainingFilament;
    rule.trigger_below = true;
    rule.threshold_value = mg;
    return rule;
}

inline AlarmRule rateRule(std::uint32_t id, std::uint32_t version)
{
    auto rule = lowRule(id, version, 900000, 7);
    rule.kind = AlarmRuleKind::RateOfChange;
    rule.rate_threshold_per_s = -1000;
    return rule;
}

inline AlarmRecord alarmEvent(std::uint32_t id, std::uint64_t eventId, std::uint64_t raised = 1)
{
    AlarmRecord record;
    record.run_batch_id = batch;
    record.device_id = id;
    record.event_id = eventId;
    record.raised_utc_ms = raised;
    record.rule_id = 5;
    record.rule_version = 1;
    record.reminder_count = 17;
    return record;
}

inline QJsonObject deviceRow(const QJsonObject &report, const char *key, std::uint32_t id)
{
    for (const auto &value : report[key].toArray()) {
        const auto row = value.toObject();
        if (row["device_id"].toInteger() == id) {
            return row;
        }
    }
    return {};
}

} // namespace fixtures

#pragma once

#include "client_models.h"

#include <QtTest>

namespace client_test {
using namespace fdm::client;
using namespace fdm::common;

inline std::vector<DeviceVisualState> mixedHistory()
{
    std::vector<DeviceVisualState> rows;
    for (unsigned i = 0; i < 4; ++i) {
        DeviceVisualState v;
        v.run_batch_id = {0xad, 0x42};
        v.offline = i == 3;
        v.data_stale = i >= 2;
        v.source = i == 0 ? SampleSource::Snapshot : i == 2 ? SampleSource::Backfill : SampleSource::Live;
        v.active_fault_mask = i == 2 ? 8 : 0;
        v.unacknowledged_count = i;
        v.highest_unacknowledged = i ? AlarmSeverity::Warning : AlarmSeverity::Info;
        v.effective_rule_version = 8;
        auto &s = v.sample;
        s.sample_seq = i;
        s.device_id = 37;
        s.sample_real_utc_ms = 1000 + i;
        s.recv_real_utc_ms = 1100 + i;
        s.process_time_ms = 500 * i;
        s.global_control_version = 2;
        s.device_version = 10 + i;
        s.device_state = i == 1 ? DeviceState::Printing : DeviceState::Idle;
        s.hotend_temperature_centi_c = 2150 + i;
        s.bed_temperature_centi_c = 2200;
        s.filament_remaining_mg = 2000000 - i;
        s.filament_consumed_delta_mg = i;
        s.heater_power_centi_pct = i * 100;
        if (i == 1) {
            s.job_id = UINT64_MAX;
            s.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
            s.current_layer = 2;
            s.total_layers = 5;
            s.remaining_time_s = 30;
            s.progress_centi_pct = 4000;
            s.feed_rate_centi_mm_s = 123;
            s.material_flow_mg_per_min = 456;
        } else if (i == 2) {
            s.field_states.set(TelemetryFieldIndex::BedTemperature, FieldStatus::Missing);
            s.field_states.set(TelemetryFieldIndex::FanSpeedCentiPct, FieldStatus::Invalid);
        }
        rows.push_back(v);
    }
    return rows;
}

// Compare the projected fields to the actual common record. Use 04's CSV
// order to make every value and every invalid cell independently checkable.
inline QStringList expectedCells(const DeviceVisualState &v)
{
    const auto &s = v.sample;
    QStringList cells {batchHex(v.run_batch_id), QString::number(s.device_id),
                       QString::number(s.sample_seq), QString::number(s.sample_real_utc_ms),
                       QString::number(s.recv_real_utc_ms), QString::number(s.process_time_ms),
                       QString::number(s.global_control_version), QString::number(s.device_version),
                       QString::number(s.field_states.bits)};
    const QStringList values {
        QString::number(s.hotend_temperature_centi_c), QString::number(s.bed_temperature_centi_c),
        QString::number(s.heater_power_centi_pct), QString::number(s.fan_speed_centi_pct),
        QString::number(s.feed_rate_centi_mm_s), QString::number(s.material_flow_mg_per_min),
        QString::number(s.current_layer), QString::number(s.total_layers),
        QString::number(s.progress_centi_pct), QString::number(s.remaining_time_s),
        QString::number(s.filament_remaining_mg), QString::number(s.filament_consumed_delta_mg),
        QString::number(s.job_id), QString::number(int(s.device_state)), QString::number(s.fault_mask)
    };
    for (int i = 0; i < values.size(); ++i) {
        const auto status = s.field_states.get(TelemetryFieldIndex(i));
        cells.append(status == FieldStatus::Valid ? values.at(i) : QString());
    }
    cells.append({QString::number(int(v.source)), QString::number(v.data_stale), QString::number(v.offline),
                  QString::number(v.active_fault_mask), QString::number(v.unacknowledged_count),
                  QString::number(int(v.highest_unacknowledged)), QString::number(v.effective_rule_version)});
    return cells;
}

inline void verifyHistory(const QVariantList &rows, const std::vector<DeviceVisualState> &original)
{
    const QStringList keys {
        "batchId", "deviceId", "sampleSeq", "sampleUtcMs", "recvUtcMs", "processMs",
        "globalControlVersion", "deviceVersion", "fieldStates",
        "hotend", "bed", "heaterPower", "fanSpeed", "feedRate", "materialFlow", "currentLayer",
        "totalLayers", "progress", "remainingTime", "remainingFilamentMg", "consumedDeltaMg",
        "jobId", "deviceState", "faultMask", "source", "dataStale", "offline", "activeFaultMask",
        "unacknowledgedCount", "highestUnacknowledged", "effectiveRuleVersion"
    };
    QCOMPARE(rows.size(), qsizetype(original.size()));
    for (int i = 0; i < rows.size(); ++i) {
        const auto row = rows.at(i).toMap();
        const auto &v = original.at(i);
        const auto expected = expectedCells(v);
        QCOMPARE(expected.size(), 31);
        QVERIFY(!row.contains("connection") && !row.contains("hasSeenFreshSample"));
        QCOMPARE(row.value("coldStartSnapshot"), v.sample.sample_seq == 0);
        QCOMPARE(row.value("coverageUnknown"), !v.offline && v.data_stale);
        for (int j = 0; j < keys.size(); ++j) {
            auto value = row.value(keys.at(j));
            QVERIFY(value.isValid());
            if (j >= 9 && j < 24) {
                const auto status = v.sample.field_states.get(TelemetryFieldIndex(j - 9));
                const auto field = value.toMap();
                QCOMPARE(field.value("status"), int(status));
                QCOMPARE(field.value("valid"), status == FieldStatus::Valid);
                value = field.value("value");
                if (status != FieldStatus::Valid) {
                    QCOMPARE(value, QString("—"));
                    continue;
                }
            }
            if (value.typeId() == QMetaType::Bool) {
                value = value.toInt();
            }
            QCOMPARE(value.toString(), expected.at(j));
        }
    }
}

} // namespace client_test

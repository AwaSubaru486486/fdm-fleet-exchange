#include "analysis.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace fdm::extensions {
using namespace common;
namespace {

QJsonValue number(const std::optional<double> &value)
{
    return value ? QJsonValue(*value) : QJsonValue::Null;
}

QJsonValue sequence(const Reading &reading)
{
    return reading.value ? QJsonValue(QString::number(reading.sequence)) : QJsonValue::Null;
}

QString zoneName(std::uint32_t index)
{
    if (index < fixedZones) {
        return QString(QChar('A' + int(index)));
    }
    return "Z" + QString::number(index + 1);
}

QJsonObject location(const DeviceAnalysis &device)
{
    const auto &point = device.latest;
    const auto &s = point.sample;
    const auto index = (s.device_id - 1) / zoneSize;
    const auto slot = (s.device_id - 1) % zoneSize;
    return {
        {"device_id", qint64(s.device_id)}, {"zone_id", zoneName(index)},
        {"zone_index", int(index)}, {"row", int(slot / 5 + 1)}, {"col", int(slot % 5 + 1)},
        {"slot_in_zone", int(slot + 1)},
        {"latest_state", valid(s, TelemetryFieldIndex::DeviceState)
                             ? QJsonValue(int(s.device_state)) : QJsonValue::Null},
        {"offline", offline(point)}, {"data_stale", point.data_stale},
        {"active_fault_mask", qint64(point.active_fault_mask)},
        {"unacknowledged_count", qint64(point.unacknowledged_count)},
        {"sample_count", qint64(device.sampleCount)}
    };
}

QJsonObject heatRow(const DeviceAnalysis &device, QJsonObject row)
{
    const auto &s = device.latest.sample;
    const Heat &heat = device.heat;
    row.insert("latest_sample_seq", QString::number(s.sample_seq));
    row.insert("latest_sample_utc_ms", QString::number(s.sample_real_utc_ms));
    row.insert("latest_recv_utc_ms", QString::number(s.recv_real_utc_ms));
    row.insert("hotend_c", number(heat.hotendC.value));
    row.insert("hotend_sample_seq", sequence(heat.hotendC));
    row.insert("hotend_deviation_c", number(heat.deviationC));
    row.insert("bed_c", number(heat.bedC.value));
    row.insert("bed_sample_seq", sequence(heat.bedC));
    row.insert("filament_remaining_g", number(heat.filamentG.value));
    row.insert("filament_sample_seq", sequence(heat.filamentG));
    row.insert("utilization_pct", number(heat.utilizationPct));
    row.insert("utilization_uncalculable_reason", heat.utilizationPct
                   ? "" : "无连续有效且工艺时间递增的相邻样本");
    row.insert("alarm_count", qint64(device.alarmCount));
    return row;
}

const char *statusName(RefillStatus status)
{
    switch (status) {
    case RefillStatus::Dry: return "dry";
    case RefillStatus::BelowThreshold: return "below_threshold";
    case RefillStatus::Warning: return "warning";
    case RefillStatus::Ok: return "ok";
    case RefillStatus::Uncalculable: return "uncalculable";
    }
    return "uncalculable";
}

QJsonObject refillRow(const DeviceAnalysis &device)
{
    const Forecast &f = device.refill;
    const char *source = "fallback_default";
    if (f.rule) {
        source = f.rule->device_id == 0 ? "fleet_default" : "device_override";
    }
    return {
        {"device_id", qint64(device.latest.sample.device_id)},
        {"remaining_mg", f.remainingMg ? QJsonValue(qint64(*f.remainingMg)) : QJsonValue::Null},
        {"remaining_g", f.remainingMg ? QJsonValue(*f.remainingMg / 1000.0) : QJsonValue::Null},
        {"threshold_mg", qint64(f.thresholdMg)}, {"threshold_g", f.thresholdMg / 1000.0},
        {"threshold_rule_id", f.rule ? QJsonValue(QString::number(f.rule->rule_id)) : QJsonValue::Null},
        {"threshold_rule_version", f.rule ? QJsonValue(qint64(f.rule->rule_version)) : QJsonValue::Null},
        {"threshold_source", source},
        {"rate_source", f.rateSource ? QJsonValue(f.rateSource) : QJsonValue::Null},
        {"consumption_rate_g_per_process_h", number(f.gramsPerHour)},
        {"eta_calculable", f.toEmptySeconds.has_value()},
        {"eta_to_threshold_process_s", number(f.toThresholdSeconds)},
        {"eta_to_empty_process_s", number(f.toEmptySeconds)},
        {"short_for_current_job", f.shortForJob},
        {"status", statusName(f.status)}, {"uncalculable_reason", f.reason}
    };
}

struct Metric {
    qint64 count = 0;
    double sum = 0;
    double minimum = 0;
    double maximum = 0;

    void add(std::optional<double> value)
    {
        if (!value) {
            return;
        }
        minimum = count == 0 ? *value : std::min(minimum, *value);
        maximum = count == 0 ? *value : std::max(maximum, *value);
        sum += *value;
        ++count;
    }

    QJsonValue mean() const
    {
        return count ? QJsonValue(sum / count) : QJsonValue::Null;
    }

    QJsonObject range() const
    {
        return {{"valid_devices", count}, {"min", count ? QJsonValue(minimum) : QJsonValue::Null},
                {"max", count ? QJsonValue(maximum) : QJsonValue::Null}};
    }
};

struct HeatTotals {
    qint64 observed = 0;
    qint64 withReadings = 0;
    Metric hotend, deviation, bed, utilization, filament, alarms;

    void add(const DeviceAnalysis &device)
    {
        ++observed;
        const Heat &heat = device.heat;
        if (heat.hasReading()) {
            ++withReadings;
        }
        hotend.add(heat.hotendC.value);
        deviation.add(heat.deviationC);
        bed.add(heat.bedC.value);
        utilization.add(heat.utilizationPct);
        filament.add(heat.filamentG.value);
        alarms.add(device.alarmCount);
    }

    const char *reason() const
    {
        if (!observed) {
            return "当前时间窗内无遥测样本";
        }
        return withReadings ? "" : "当前时间窗内无有效的在线新鲜遥测读数";
    }

    QJsonObject summary(const WindowAnalysis &window) const
    {
        return {
            {"fleet_median_hotend_c", number(window.medianHotendC)},
            {"valid_telemetry_devices", withReadings}, {"valid_hotend_devices", hotend.count},
            {"hotend_c", hotend.range()}, {"hotend_deviation_c", deviation.range()},
            {"bed_c", bed.range()}, {"utilization_pct", utilization.range()},
            {"filament_remaining_g", filament.range()}, {"alarm_count_range", alarms.range()}
        };
    }
};

struct Zone {
    HeatTotals totals;
    int printing = 0;
    int idle = 0;
    int paused = 0;
    int fault = 0;
    int disconnected = 0;
    int stale = 0;
    int urgent = 0;

    void add(const DeviceAnalysis &device)
    {
        totals.add(device);
        const DeviceVisualState &point = device.latest;
        if (offline(point)) {
            ++disconnected;
        }
        if (point.data_stale) {
            ++stale;
        }
        if (fresh(point)) {
            switch (point.sample.device_state) {
            case DeviceState::Printing: ++printing; break;
            case DeviceState::Idle: ++idle; break;
            case DeviceState::Paused: ++paused; break;
            case DeviceState::Fault: ++fault; break;
            default: break;
            }
        }
        const auto status = device.refill.status;
        if (status == RefillStatus::Dry || status == RefillStatus::BelowThreshold
            || status == RefillStatus::Warning) {
            ++urgent;
        }
    }

    QJsonObject summary(std::uint32_t index, qint64 alarmCount, std::uint32_t target) const
    {
        const int expected = target == 0 ? int(zoneSize) : int((target - 1) / zoneSize == index);
        return {
            {"zone_id", zoneName(index)}, {"device_range_start", int(index * zoneSize + 1)},
            {"device_range_end", int((index + 1) * zoneSize)}, {"expected_devices", expected},
            {"observed_devices", totals.observed}, {"unknown_devices", expected - totals.observed},
            {"printing_count", printing}, {"idle_count", idle}, {"paused_count", paused},
            {"fault_count", fault}, {"offline_count", disconnected}, {"stale_count", stale},
            {"mean_hotend_c", totals.hotend.mean()}, {"mean_hotend_deviation_c", totals.deviation.mean()},
            {"mean_utilization_pct", totals.utilization.mean()},
            {"mean_filament_remaining_g", totals.filament.mean()},
            {"alarm_count", alarmCount}, {"refill_urgent_count", urgent},
            {"uncalculable_reason", expected ? totals.reason() : "本次未查询该区域"}
        };
    }
};

QJsonObject serialize(const WindowAnalysis &window, const HistoryQueryFilter &filter)
{
    QJsonArray zones, heatMap, forecasts, summaries;
    HeatTotals fleet;
    std::array<Zone, fixedZones> areas {};
    for (const DeviceAnalysis &device : window.devices) {
        const auto position = location(device);
        zones.append(position);
        heatMap.append(heatRow(device, position));
        forecasts.append(refillRow(device));
        fleet.add(device);
        const auto index = (device.latest.sample.device_id - 1) / zoneSize;
        if (index < fixedZones) {
            areas[index].add(device);
        }
    }
    for (std::uint32_t i = 0; i < fixedZones; ++i) {
        summaries.append(areas[i].summary(i, window.zoneAlarms[i], filter.device_id));
    }

    const BatchId &batch = filter.run_batch_id;
    const QByteArray bytes(reinterpret_cast<const char *>(batch.data()), batch.size());
    const QJsonObject coverage {
        {"observed_devices", fleet.observed}, {"configured_devices_hint", qint64(window.capacityHint)},
        {"unknown_devices", std::max<qint64>(0, window.capacityHint - fleet.observed)},
        {"valid_telemetry_devices", fleet.withReadings}, {"uncalculable_reason", fleet.reason()}
    };
    QJsonObject bounds {
        {"from_utc_ms", QString::number(filter.from_utc_ms)},
        {"to_utc_ms", QString::number(filter.to_utc_ms)}, {"sample_count", qint64(window.sampleCount)}
    };
    if (filter.device_id != 0) {
        bounds.insert("device_id", qint64(filter.device_id));
    }
    const QJsonObject capabilities {
        {"digital_twin", true}, {"zone_mapping", true}, {"heat_map", true},
        {"refill_forecast", true}, {"vision_pilot", false}
    };
    const QJsonObject vision {
        {"enabled", false}, {"status", "not_enabled"}, {"reason", "视觉异常识别试点未启用"}
    };
    return {
        {"schema_version", 1}, {"batch_id_hex", QString::fromLatin1(bytes.toHex())},
        {"generated_utc_ms", QString::number(std::max<qint64>(0, QDateTime::currentMSecsSinceEpoch()))},
        {"capabilities", capabilities}, {"window", bounds}, {"coverage", coverage},
        {"zones", zones}, {"zone_summaries", summaries}, {"heat_map", heatMap},
        {"heat_summary", fleet.summary(window)}, {"refill_forecast", forecasts}, {"vision", vision}
    };
}

class ExtensionProvider final : public IExtensionProvider {
public:
    std::string report(const IDataReadRepository &repo, const HistoryQueryFilter &filter) const override
    {
        const WindowAnalysis window = analyze(repo, filter);
        return QJsonDocument(serialize(window, filter)).toJson(QJsonDocument::Compact).toStdString();
    }
};

} // namespace
} // namespace fdm::extensions

namespace fdm::common {

std::unique_ptr<IExtensionProvider> createExtensionProvider()
{
    return std::make_unique<extensions::ExtensionProvider>();
}

} // namespace fdm::common

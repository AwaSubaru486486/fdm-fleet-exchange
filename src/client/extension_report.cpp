#include "query_worker.h"

#include "client_models.h"
#include "strict_ids.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace fdm::client {
namespace {
using Object = QJsonObject;
using Value = QJsonValue;

void require(bool ok, const QString &key)
{
    if (!ok) throw std::runtime_error(("I10 v1 报告字段无效 " + key).toStdString());
}

qint64 integer(const Value &v, const QString &key, qint64 low = 0, qint64 high = INT64_MAX)
{
    // Two distinct defaults distinguish conversion failure from INT64_MIN.
    const auto n = v.toInteger(0);
    require(v.isDouble() && n == v.toInteger(1) && n >= low && n <= high, key);
    return n;
}

quint64 decimal(const Value &v, const QString &key)
{
    const auto n = parseStrictU64(v.toString());
    require(v.isString() && n.has_value(), key);
    return *n;
}

void metric(const Value &v, const QString &key)
{
    if (v.isNull()) return;
    const auto n = v.toDouble();
    require(v.isDouble() && std::isfinite(n), key);
    if (key.contains("utilization")) require(n >= 0 && n <= 100, key);
    if (key.contains("filament") || key.startsWith("eta_") || key == "remaining_g"
        || key == "consumption_rate_g_per_process_h") require(n >= 0, key);
}

void validateLocation(const Object &row, unsigned id)
{
    const auto index = (id - 1) / 25, slot = (id - 1) % 25;
    const QString zone = index < 4 ? QString(QChar('A' + int(index))) : "Z" + QString::number(index + 1);
    require(row["zone_id"].toString() == zone && integer(row["zone_index"], "zone_index") == index
            && integer(row["row"], "row") == slot / 5 + 1 && integer(row["col"], "col") == slot % 5 + 1
            && integer(row["slot_in_zone"], "slot_in_zone") == slot + 1, "location");
    if (!row["latest_state"].isNull()) integer(row["latest_state"], "latest_state", 0, int(common::DeviceState::Stopping));
    require(row["offline"].isBool() && row["data_stale"].isBool()
            && (row["latest_state"].toInt(-1) != int(common::DeviceState::Offline) || row["offline"].toBool()),
            "offline/data_stale");
    integer(row["active_fault_mask"], "active_fault_mask", 0, UINT32_MAX);
    integer(row["unacknowledged_count"], "unacknowledged_count", 0, UINT32_MAX);
    integer(row["sample_count"], "sample_count", 1);
}

void validateHeat(const Object &row, const common::HistoryQueryFilter &filter)
{
    decimal(row["latest_sample_seq"], "latest_sample_seq");
    const auto sample = decimal(row["latest_sample_utc_ms"], "latest_sample_utc_ms");
    const auto recv = decimal(row["latest_recv_utc_ms"], "latest_recv_utc_ms");
    const auto utc = sample ? sample : recv;
    require(utc >= filter.from_utc_ms && utc <= filter.to_utc_ms, "latest_sample_utc_ms");
    for (const auto &[value, seq] : {std::pair{"hotend_c", "hotend_sample_seq"},
                                   std::pair{"bed_c", "bed_sample_seq"},
                                   std::pair{"filament_remaining_g", "filament_sample_seq"}}) {
        metric(row[value], value);
        require(row[value].isNull() == row[seq].isNull(), seq);
        if (!row[seq].isNull()) decimal(row[seq], seq);
    }
    metric(row["hotend_deviation_c"], "hotend_deviation_c");
    metric(row["utilization_pct"], "utilization_pct");
    require(row["utilization_uncalculable_reason"].isString(), "utilization_uncalculable_reason");
    integer(row["alarm_count"], "alarm_count");
}

void validateForecast(const Object &row, const Object &location)
{
    const auto threshold = integer(row["threshold_mg"], "threshold_mg", INT64_MIN);
    metric(row["threshold_g"], "threshold_g");
    require(row["threshold_g"].isDouble() && row["threshold_g"].toDouble() == threshold / 1000.0, "threshold_g");
    metric(row["remaining_g"], "remaining_g");
    require(row["remaining_mg"].isNull() == row["remaining_g"].isNull(), "remaining_mg");
    if (!row["remaining_mg"].isNull()) {
        const auto mg = integer(row["remaining_mg"], "remaining_mg", 0, UINT32_MAX);
        require(row["remaining_g"].toDouble() == mg / 1000.0, "remaining_g");
    }
    const auto source = row["threshold_source"].toString();
    if (source == "fallback_default") {
        require(row["threshold_rule_id"].isNull() && row["threshold_rule_version"].isNull(), "fallback_default");
    } else {
        require(source == "fleet_default" || source == "device_override", "threshold_source");
        decimal(row["threshold_rule_id"], "threshold_rule_id");
        integer(row["threshold_rule_version"], "threshold_rule_version", 0, UINT32_MAX);
    }
    const auto rate = row["rate_source"];
    require(rate.isNull() || rate.toString() == "measured_consumption"
            || rate.toString() == "extrusion_flow_instant", "rate_source");
    for (const auto *field : {"consumption_rate_g_per_process_h", "eta_to_threshold_process_s",
                              "eta_to_empty_process_s"}) metric(row[field], field);
    require(rate.isNull() == row["consumption_rate_g_per_process_h"].isNull()
            && (rate.isNull() || row["consumption_rate_g_per_process_h"].toDouble() > 0), "rate_source");
    require(row["eta_calculable"].isBool()
            && row["eta_calculable"].toBool() == !row["eta_to_empty_process_s"].isNull()
            && row["short_for_current_job"].isBool() && row["uncalculable_reason"].isString(), "eta_calculable");
    const auto status = row["status"].toString();
    const auto empty = row["eta_to_empty_process_s"], low = row["eta_to_threshold_process_s"];
    const auto mg = row["remaining_mg"].toInteger(-1);
    const bool shortJob = row["short_for_current_job"].toBool();
    const bool fresh = !location["offline"].toBool() && !location["data_stale"].toBool()
        && !location["latest_state"].isNull();
    require(mg < 0 || fresh, "remaining_mg/fresh");
    // 06 checks physical depletion before the rule, even for a negative threshold.
    if (mg == 0) {
        require(status == "dry" && empty.toDouble(-1) == 0 && low.toDouble(-1) == 0
                && rate.isNull(), "dry");
        return;
    }
    // Low stock is observable without extrapolation. Idle, runout or a
    // completed job can leave only the threshold ETA (zero) available.
    const bool below = mg > 0 && threshold >= 0 && mg <= threshold;
    if (rate.isNull()) {
        require(empty.isNull() && !shortJob && (below ? low.toDouble(-1) == 0 : low.isNull())
                && status == (below ? "below_threshold" : "uncalculable"), "refill without rate");
        return;
    }
    require(mg > 0 && threshold >= 0 && location["latest_state"].toInt() == int(common::DeviceState::Printing)
            && !(location["active_fault_mask"].toInteger() & common::faultMask(common::FaultBit::FilamentRunout))
            && empty.toDouble() > 0, "refill rate");
    require(below ? low.toDouble(-1) == 0 : low.toDouble() > 0 && low.toDouble() <= empty.toDouble(),
            "eta_to_threshold_process_s");
    require(status == (below ? "below_threshold" : shortJob ? "warning" : "ok"), "refill status");
}

struct Mean {
    double sum = 0;
    int count = 0;

    void add(const Value &v)
    {
        if (!v.isNull()) {
            sum += v.toDouble();
            ++count;
        }
    }
    void check(const Object &zone, const QString &key) const
    {
        const auto v = zone[key];
        metric(v, key);
        require(count ? v.isDouble() && qFuzzyCompare(v.toDouble(), sum / count) : v.isNull(), key);
    }
};

struct ZoneFacts {
    int idle = 0, printing = 0, paused = 0, fault = 0, offline = 0, stale = 0, urgent = 0;
    qint64 deviceAlarms = 0;
    Mean hotend, deviation, utilization, filament;

    void addPoint(const Object &p)
    {
        const bool disconnected = p["offline"].toBool(), old = p["data_stale"].toBool();
        offline += disconnected;
        stale += old;
        if (!disconnected && !old && !p["latest_state"].isNull()) {
            switch (common::DeviceState(p["latest_state"].toInt())) {
            case common::DeviceState::Printing: ++printing; break;
            case common::DeviceState::Idle: ++idle; break;
            case common::DeviceState::Paused: ++paused; break;
            case common::DeviceState::Fault: ++fault; break;
            default: break;
            }
        }
        // Heat readings may come from earlier, still valid samples.
        hotend.add(p["hotend_c"]);
        deviation.add(p["hotend_deviation_c"]);
        utilization.add(p["utilization_pct"]);
        filament.add(p["filament_remaining_g"]);
        deviceAlarms += integer(p["alarm_count"], "alarm_count", 0, INT64_MAX - deviceAlarms);
    }

    void check(const Object &zone, bool complete) const
    {
        const auto checkCount = [&](const char *key, int expected) {
            require(integer(zone[key], key) == expected, key);
        };
        checkCount("printing_count", printing);
        checkCount("idle_count", idle);
        checkCount("paused_count", paused);
        checkCount("fault_count", fault);
        checkCount("offline_count", offline);
        checkCount("stale_count", stale);
        checkCount("refill_urgent_count", urgent);
        // 06 also counts alarms for unobserved devices in a sparse window.
        const auto alarms = integer(zone["alarm_count"], "alarm_count");
        require(complete ? alarms == deviceAlarms : alarms >= deviceAlarms, "zone alarm_count");
        hotend.check(zone, "mean_hotend_c");
        deviation.check(zone, "mean_hotend_deviation_c");
        utilization.check(zone, "mean_utilization_pct");
        filament.check(zone, "mean_filament_remaining_g");
    }
};

void validateSummaries(const Object &root, unsigned target, const QSet<unsigned> &ids, qint64 valid)
{
    const auto zones = root["zone_summaries"].toArray();
    require(zones.size() == 4, "zone_summaries");
    std::array<ZoneFacts, 4> facts {};
    qint64 withReadings = 0;
    for (const auto &value : root["heat_map"].toArray()) {
        const auto point = value.toObject();
        const auto index = point["zone_index"].toInteger();
        if (index < qint64(facts.size())) facts[index].addPoint(point);
        if (!point["hotend_c"].isNull() || !point["bed_c"].isNull()
            || !point["filament_remaining_g"].isNull() || !point["utilization_pct"].isNull()) ++withReadings;
    }
    require(withReadings == valid, "coverage.valid_telemetry_devices");
    for (const auto &value : root["refill_forecast"].toArray()) {
        const auto row = value.toObject();
        const auto index = (row["device_id"].toInteger() - 1) / 25;
        const auto status = row["status"].toString();
        if (index < qint64(facts.size()) && (status == "dry" || status == "below_threshold" || status == "warning"))
            ++facts[index].urgent;
    }
    QSet<QString> seen;
    for (const auto &item : zones) {
        const auto zone = item.toObject();
        const auto name = zone["zone_id"].toString();
        const int index = QStringLiteral("ABCD").indexOf(name);
        require(name.size() == 1 && index >= 0 && !seen.contains(name), "zone_id");
        seen.insert(name);
        const unsigned first = index * 25 + 1, last = first + 24;
        const int expected = target ? int(target >= first && target <= last) : 25;
        const auto observed = std::count_if(ids.begin(), ids.end(), [=](auto id) { return id >= first && id <= last; });
        require(integer(zone["device_range_start"], "device_range_start") == first
                && integer(zone["device_range_end"], "device_range_end") == last
                && integer(zone["expected_devices"], "expected_devices") == expected
                && integer(zone["observed_devices"], "observed_devices") == observed
                && integer(zone["unknown_devices"], "unknown_devices") == expected - observed, "zone_summaries");
        require(zone["uncalculable_reason"].isString(), "uncalculable_reason");
        facts[index].check(zone, observed == expected);
    }

    const auto summary = root["heat_summary"].toObject();
    require(integer(summary["valid_telemetry_devices"], "valid_telemetry_devices") == valid, "heat_summary");
    const auto hot = integer(summary["valid_hotend_devices"], "valid_hotend_devices", 0, valid);
    metric(summary["fleet_median_hotend_c"], "fleet_median_hotend_c");
    require(summary["fleet_median_hotend_c"].isNull() == (hot == 0), "fleet_median_hotend_c");
    const auto points = root["heat_map"].toArray();
    for (const QString key : {"hotend_c", "hotend_deviation_c", "bed_c", "utilization_pct",
                              "filament_remaining_g", "alarm_count_range"}) {
        const auto range = summary[key].toObject();
        const auto count = integer(range["valid_devices"], key + ".valid_devices", 0, ids.size());
        const auto field = key == "alarm_count_range" ? QStringLiteral("alarm_count") : key;
        qint64 n = 0;
        double lo = 0, hi = 0;
        for (const auto &point : points) {
            const auto v = point.toObject()[field];
            if (v.isNull()) continue;
            lo = n ? std::min(lo, v.toDouble()) : v.toDouble();
            hi = n ? std::max(hi, v.toDouble()) : v.toDouble();
            ++n;
        }
        require(n == count && (!key.startsWith("hotend") || n == hot), key);
        if (!n) {
            require(range["min"].isNull() && range["max"].isNull(), key);
        } else {
            require(range["min"].isDouble() && range["max"].isDouble()
                    && range["min"].toDouble() == lo && range["max"].toDouble() == hi, key);
        }
    }
}

QVariant qmlValue(const Value &v, const QString &key)
{
    if (key == "threshold_mg") return QString::number(integer(v, key, INT64_MIN));
    if (key.endsWith("_count") || key.endsWith("_mg")) {
        if (key == "remaining_mg" && v.isNull()) return v.toVariant();
        return QString::number(integer(v, key));
    }
    if ((key.endsWith("_ms") || key.endsWith("_seq") ||
         (key.endsWith("_id") && key != "device_id" && key != "zone_id")) && !v.isNull()) {
        decimal(v, key);
    }
    if (v.isObject()) {
        QVariantMap fields;
        const auto object = v.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) fields.insert(it.key(), qmlValue(it.value(), it.key()));
        return fields;
    }
    if (v.isArray()) {
        QVariantList rows;
        for (const auto &item : v.toArray()) rows.append(qmlValue(item, {}));
        return rows;
    }
    if (v.isDouble()) return v.toDouble();
    return v.toVariant();
}
} // namespace

QVariantMap parseReport(const std::string &json, const common::HistoryQueryFilter &filter,
                        const std::vector<common::FleetDeviceConfig> &devices)
{
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(json), &error);
    require(!error.error && doc.isObject(), "JSON");
    const auto root = doc.object();
    const auto batch = parseStrictBatchHex(root["batch_id_hex"].toString());
    require(integer(root["schema_version"], "schema_version") == 1 && filter.filter_batch && batch
            && *batch == filter.run_batch_id, "batch_id_hex");
    decimal(root["generated_utc_ms"], "generated_utc_ms");
    const auto caps = root["capabilities"].toObject();
    for (const auto *key : {"digital_twin", "zone_mapping", "heat_map", "refill_forecast", "vision_pilot"})
        require(caps[key].isBool(), key);
    for (auto it = caps.begin(); it != caps.end(); ++it) require(it.value().isBool(), it.key());
    const auto vision = root["vision"].toObject();
    require(vision["enabled"].isBool() && vision["status"].isString() && vision["reason"].isString(), "vision");
    const auto window = root["window"].toObject();
    require(decimal(window["from_utc_ms"], "from_utc_ms") == filter.from_utc_ms
            && decimal(window["to_utc_ms"], "to_utc_ms") == filter.to_utc_ms
            && filter.from_utc_ms <= filter.to_utc_ms, "window");
    require(filter.device_id ? integer(window["device_id"], "device_id") == filter.device_id
                             : !window.contains("device_id"), "window.device_id");
    auto remaining = integer(window["sample_count"], "sample_count");
    QSet<unsigned> ids;
    QMap<unsigned, Object> locations;
    quint32 capacity = filter.device_id ? 1u : 100u;
    for (const QString name : {"zones", "heat_map", "refill_forecast"}) {
        require(root[name].isArray(), name);
        QSet<unsigned> seen;
        for (const auto &entry : root[name].toArray()) {
            const auto row = entry.toObject();
            const auto id = unsigned(integer(row["device_id"], "device_id", 1, UINT32_MAX));
            require(!seen.contains(id) && (!filter.device_id || filter.device_id == id), name);
            seen.insert(id);
            if (name == "zones") {
                validateLocation(row, id);
                remaining -= integer(row["sample_count"], "sample_count", 1, remaining);
                locations.insert(id, row);
                if (!filter.device_id) capacity = std::max(capacity, id);
            } else if (name == "heat_map") {
                const auto loc = locations.value(id);
                for (auto it = loc.begin(); it != loc.end(); ++it) require(row[it.key()] == it.value(), it.key());
                validateHeat(row, filter);
            } else {
                validateForecast(row, locations.value(id));
            }
        }
        if (name == "zones") ids = seen;
        else require(ids == seen, name + ".device_id");
    }
    const auto coverage = root["coverage"].toObject();
    require(!remaining && integer(coverage["observed_devices"], "observed_devices") == ids.size()
            && integer(coverage["configured_devices_hint"], "configured_devices_hint") == capacity
            && integer(coverage["unknown_devices"], "unknown_devices") == capacity - ids.size()
            && coverage["uncalculable_reason"].isString(), "coverage");
    validateSummaries(root, filter.device_id, ids, integer(coverage["valid_telemetry_devices"],
                                                           "valid_telemetry_devices", 0, ids.size()));
    auto report = qmlValue(root, {}).toMap();
    report["batch_id_hex"] = batchHex(*batch);
    QVariantList unknown;
    for (const auto &device : devices) {
        if (!ids.contains(device.device_id))
            unknown.append(QVariantMap{{"deviceId", device.device_id}, {"state", "未知"}});
    }
    report.insert("unknownDevices", unknown);
    return report;
}
} // namespace fdm::client

#include "fixtures.h"

#include <QtTest>

#include <algorithm>
#include <stdexcept>

using namespace fixtures;

namespace {

class FakeRepository final : public IDataReadRepository {
public:
    std::vector<DeviceVisualState> points;
    std::vector<AlarmRecord> events;
    std::vector<AlarmRule> limits;
    mutable int historyCalls = 0;
    mutable int alarmCalls = 0;
    mutable int ruleCalls = 0;
    mutable HistoryQueryFilter historyFilter;
    mutable HistoryQueryFilter alarmFilter;

    // Return the full fixture even for a narrow query to exercise window isolation.
    std::vector<DeviceVisualState> history(const HistoryQueryFilter &filter) const override
    {
        ++historyCalls;
        historyFilter = filter;
        return points;
    }

    std::vector<AlarmRecord> alarms(const HistoryQueryFilter &filter) const override
    {
        ++alarmCalls;
        alarmFilter = filter;
        return events;
    }

    std::vector<AlarmRule> rules() const override
    {
        ++ruleCalls;
        return limits;
    }

    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter &) const override
    {
        throw std::logic_error("unexpected commands()");
    }
    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter &) const override
    {
        throw std::logic_error("unexpected tasks()");
    }
    StatsSummary statistics(const HistoryQueryFilter &) const override
    {
        throw std::logic_error("unexpected statistics()");
    }
    bool exportHistory(const HistoryQueryFilter &, const std::string &) const override
    {
        throw std::logic_error("unexpected exportHistory()");
    }
};

bool nonnegative(const QJsonValue &value)
{
    return value.isDouble() && value.toInteger(-1) >= 0;
}

bool decimal(const QJsonValue &value)
{
    bool ok = false;
    const auto text = value.toString();
    const auto parsed = text.toULongLong(&ok, 10);
    return ok && text == QString::number(parsed);
}

void verifyNumbers(const QJsonValue &value, const QString &key = {})
{
    if (key.endsWith("_ms") || key.endsWith("_seq") || key == "consumed_mg"
        || key == "job_id" || key == "cmd_id" || key == "event_id" || key == "rule_id"
        || key == "threshold_rule_id" || key == "request_id") {
        QVERIFY2(value.isNull() || decimal(value), qPrintable(key));
    }
    if (key.endsWith("_count") || key.endsWith("_devices")) {
        QVERIFY2(nonnegative(value), qPrintable(key));
    }
    if (value.isObject()) {
        const auto object = value.toObject();
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            verifyNumbers(it.value(), it.key());
        }
    } else if (value.isArray()) {
        for (const auto &item : value.toArray()) {
            verifyNumbers(item);
        }
    }
}

void verifySchema(const QJsonObject &root, const HistoryQueryFilter &filter)
{
    QCOMPARE(root["schema_version"].toInt(), 1);
    QCOMPARE(root["batch_id_hex"].toString(), "ab01cdef2345678900102030fffefd02");
    QVERIFY(decimal(root["generated_utc_ms"]));
    const auto capabilities = root["capabilities"].toObject();
    for (const char *name : {"digital_twin", "zone_mapping", "heat_map", "refill_forecast"}) {
        QCOMPARE(capabilities[name], QJsonValue(true));
    }
    QCOMPARE(capabilities["vision_pilot"], QJsonValue(false));
    const auto window = root["window"].toObject();
    QCOMPARE(window["from_utc_ms"].toString(), QString::number(filter.from_utc_ms));
    QCOMPARE(window["to_utc_ms"].toString(), QString::number(filter.to_utc_ms));
    QVERIFY(nonnegative(window["sample_count"]));
    const auto coverage = root["coverage"].toObject();
    for (const char *name : {"observed_devices", "configured_devices_hint", "unknown_devices",
                             "valid_telemetry_devices"}) {
        QVERIFY2(nonnegative(coverage[name]), name);
    }
    QVERIFY(coverage["uncalculable_reason"].isString());
    const auto observed = coverage["observed_devices"].toInteger();
    QCOMPARE(coverage["unknown_devices"].toInteger(), coverage["configured_devices_hint"].toInteger() - observed);
    QSet<qint64> ids;
    for (const char *name : {"zones", "heat_map", "refill_forecast"}) {
        QVERIFY(root[name].isArray());
        QSet<qint64> found;
        for (const auto &item : root[name].toArray()) {
            QVERIFY(item.isObject());
            const auto row = item.toObject();
            const auto id = row["device_id"].toInteger(-1);
            QVERIFY(id > 0 && id <= UINT32_MAX && !found.contains(id));
            found.insert(id);
            if (row.contains("sample_count")) {
                QVERIFY(row["sample_count"].toInteger() > 0);
            }
        }
        QCOMPARE(found.size(), observed);
        if (ids.isEmpty()) {
            ids = found;
        }
        QCOMPARE(found, ids);
    }
    QCOMPARE(root["zone_summaries"].toArray().size(), 4);
    QVERIFY(root["heat_summary"].isObject());
    const QJsonObject vision {{"enabled", false}, {"status", "not_enabled"},
                              {"reason", "视觉异常识别试点未启用"}};
    QCOMPARE(root["vision"].toObject(), vision);
    verifyNumbers(root);
}

QJsonObject readReport(const FakeRepository &repo, const HistoryQueryFilter &filter = wholeBatch())
{
    const auto provider = createExtensionProvider();
    const auto bytes = QByteArray::fromStdString(provider->report(repo, filter));
    const auto root = QJsonDocument::fromJson(bytes).object();
    verifySchema(root, filter);
    return root;
}

void verifyUnavailable(const QJsonObject &refill)
{
    QCOMPARE(refill["status"].toString(), "uncalculable");
    QCOMPARE(refill["eta_calculable"], QJsonValue(false));
    QVERIFY(refill["eta_to_threshold_process_s"].isNull());
    QVERIFY(refill["eta_to_empty_process_s"].isNull());
    QVERIFY(refill["consumption_rate_g_per_process_h"].isNull());
    QVERIFY(!refill["uncalculable_reason"].toString().isEmpty());
    QCOMPARE(refill["short_for_current_job"], QJsonValue(false));
}

void setJob(DeviceVisualState &point, std::uint64_t id)
{
    point.sample.field_states.set(Field::JobId, FieldStatus::Valid);
    point.sample.job_id = id;
}

} // namespace

class ExtensionsTest : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }
    void invalidWindow();
    void emptyWindow();
    void schemaAndUnsignedLimits();
    void windowIsolation();
    void singleDeviceCoverage();
    void spatialBoundaries();
    void heatFieldsAndEvents();
    void unavailableReadings();
    void utilization();
    void measuredAndRules();
    void unrelatedRules();
    void ruleOrder();
    void exactlyEnoughForJob();
    void largeIntegerBoundary_data();
    void largeIntegerBoundary();
    void instantFlowBoundary();
    void refillAndFlow();
    void noFalseEta();
    void emptySpool();
    void positiveRunout();
    void clearedRunout();
    void retainedRunout();
    void printAfterIdle();
    void newPrintSegment();
    void thresholdBoundary();
    void completedJob();
    void hundredThousandSamples();
};

void ExtensionsTest::invalidWindow()
{
    FakeRepository repo;
    const auto provider = createExtensionProvider();
    auto all = wholeBatch();
    all.filter_batch = false;
    auto zero = wholeBatch();
    zero.run_batch_id = {};
    auto reversed = wholeBatch();
    reversed.from_utc_ms = 11;
    reversed.to_utc_ms = 10;
    for (const auto &filter : {all, zero, reversed}) {
        try {
            provider->report(repo, filter);
            QFAIL("invalid window accepted");
        } catch (const std::invalid_argument &error) {
            const auto message = QString::fromUtf8(error.what());
            QVERIFY(message.contains("批次") || message.contains("时间"));
        }
    }
    QCOMPARE(repo.historyCalls + repo.alarmCalls + repo.ruleCalls, 0);
}

void ExtensionsTest::emptyWindow()
{
    FakeRepository repo;
    const auto report = readReport(repo);
    const auto coverage = report["coverage"].toObject();
    QCOMPARE(coverage["observed_devices"].toInt(-1), 0);
    QCOMPARE(coverage["unknown_devices"].toInt(), 100);
    QCOMPARE(report["window"].toObject()["sample_count"].toInt(-1), 0);
    QVERIFY(coverage["uncalculable_reason"].toString().contains("无遥测样本"));
    QVERIFY(report["heat_summary"].toObject()["fleet_median_hotend_c"].isNull());
    for (const auto &entry : report["zone_summaries"].toArray()) {
        const auto zone = entry.toObject();
        QCOMPARE(zone["unknown_devices"].toInt(), 25);
        QCOMPARE(zone["offline_count"].toInt(-1), 0);
        QVERIFY(zone["mean_hotend_c"].isNull());
        QVERIFY(zone["mean_utilization_pct"].isNull());
        QVERIFY(!zone["uncalculable_reason"].toString().isEmpty());
    }
}

void ExtensionsTest::schemaAndUnsignedLimits()
{
    FakeRepository repo;
    repo.points = {point(UINT32_MAX, UINT64_MAX, UINT64_MAX)};
    repo.limits = {lowRule(0, UINT32_MAX, 500000, UINT64_MAX)};
    auto filter = wholeBatch();
    filter.from_utc_ms = UINT64_MAX;
    const auto before = QDateTime::currentMSecsSinceEpoch();
    const auto report = readReport(repo, filter);
    const auto generated = report["generated_utc_ms"].toString().toLongLong();
    QVERIFY(generated >= before && generated <= QDateTime::currentMSecsSinceEpoch());
    const auto coverage = report["coverage"].toObject();
    QCOMPARE(coverage["configured_devices_hint"].toInteger(), qint64(UINT32_MAX));
    QCOMPARE(coverage["unknown_devices"].toInteger(), qint64(UINT32_MAX) - 1);
    const auto heat = deviceRow(report, "heat_map", UINT32_MAX);
    QCOMPARE(heat["latest_sample_seq"].toString(), "18446744073709551615");
    QCOMPARE(heat["latest_sample_utc_ms"].toString(), "18446744073709551615");
    const auto refill = deviceRow(report, "refill_forecast", UINT32_MAX);
    QCOMPARE(refill["threshold_rule_id"].toString(), "18446744073709551615");
    QCOMPARE(refill["threshold_rule_version"].toInteger(), qint64(UINT32_MAX));
}

void ExtensionsTest::windowIsolation()
{
    FakeRepository repo;
    repo.points = {point(3, 10, 0), point(3, 11, 500), point(4, 10, 0),
                   point(3, 12, 1000), point(3, 9, 0), point(3, 13, 1500)};
    repo.points[3].run_batch_id = otherBatch;
    repo.points.back().sample.sample_real_utc_ms = 0;
    repo.points.back().sample.recv_real_utc_ms = 11;
    repo.events = {alarmEvent(3, 1, 10), alarmEvent(3, 2, 11), alarmEvent(4, 3, 10),
                   alarmEvent(3, 4, 12), alarmEvent(3, 5, 9), alarmEvent(3, 6, 10)};
    repo.events[1].run_batch_id = otherBatch;
    repo.events.back().severity = AlarmSeverity::Critical;
    auto filter = wholeBatch();
    filter.from_utc_ms = 10;
    filter.to_utc_ms = 11;
    filter.device_id = 3;
    filter.filter_severity = true;
    filter.severity = AlarmSeverity::Warning;
    const auto report = readReport(repo, filter);
    for (const auto &received : {repo.historyFilter, repo.alarmFilter}) {
        QVERIFY(received.filter_batch && received.filter_severity);
        QCOMPARE(received.run_batch_id, batch);
        QCOMPARE(received.device_id, 3u);
        QCOMPARE(received.from_utc_ms, 10u);
        QCOMPARE(received.to_utc_ms, 11u);
        QCOMPARE(received.severity, AlarmSeverity::Warning);
    }
    QCOMPARE(report["window"].toObject()["sample_count"].toInt(), 3);
    QCOMPARE(report["coverage"].toObject()["observed_devices"].toInt(), 1);
    const auto heat = deviceRow(report, "heat_map", 3);
    QCOMPARE(heat["alarm_count"].toInt(), 1);
    QCOMPARE(heat["latest_sample_seq"].toString(), "13");
    QCOMPARE(heat["latest_recv_utc_ms"].toString(), "11");
}

void ExtensionsTest::singleDeviceCoverage()
{
    FakeRepository repo;
    repo.points = {point(37, 1, 0), point(100, 1, 0)};
    auto filter = wholeBatch();
    for (const auto id : {37u, 126u, UINT32_MAX}) {
        filter.device_id = id;
        const auto report = readReport(repo, filter);
        const auto coverage = report["coverage"].toObject();
        QCOMPARE(report["window"].toObject()["device_id"].toInteger(), qint64(id));
        QCOMPARE(coverage["configured_devices_hint"].toInt(), 1);
        QCOMPARE(coverage["observed_devices"].toInt(-1), id == 37 ? 1 : 0);
        QCOMPARE(coverage["unknown_devices"].toInt(-1), id == 37 ? 0 : 1);
        for (const auto &item : report["zone_summaries"].toArray()) {
            const auto zone = item.toObject();
            const bool target = id == 37 && zone["zone_id"].toString() == "B";
            QCOMPARE(zone["expected_devices"].toInt(-1), target ? 1 : 0);
            QCOMPARE(zone["unknown_devices"].toInt(-1), 0);
        }
    }
    filter.device_id = 38;
    const auto empty = readReport(repo, filter);
    QCOMPARE(empty["zone_summaries"].toArray()[1].toObject()["unknown_devices"].toInt(), 1);
    repo.points.push_back(point(126, 2, 500));
    filter.device_id = 126;
    const auto single = readReport(repo, filter);
    QCOMPARE(single["coverage"].toObject()["configured_devices_hint"].toInt(), 1);
    QCOMPARE(single["coverage"].toObject()["unknown_devices"].toInt(-1), 0);
    const auto fleet = readReport(repo);
    QCOMPARE(fleet["coverage"].toObject()["configured_devices_hint"].toInt(), 126);
    QCOMPARE(fleet["coverage"].toObject()["unknown_devices"].toInt(), 123);
}

void ExtensionsTest::spatialBoundaries()
{
    FakeRepository repo;
    const std::uint32_t ids[] = {1, 25, 26, 50, 51, 75, 76, 100, 101, 125, 126};
    const QString names[] = {"A", "A", "B", "B", "C", "C", "D", "D", "Z5", "Z5", "Z6"};
    for (const auto id : ids) {
        repo.points.push_back(point(id, 1, 500));
    }
    repo.points[1].sample.device_state = DeviceState::Idle;
    repo.points[2].sample.device_state = DeviceState::Paused;
    repo.points[3].sample.device_state = DeviceState::Fault;
    repo.points[3].active_fault_mask = faultMask(FaultBit::NozzleClog);
    repo.points[3].unacknowledged_count = 2;
    repo.points[4].offline = true;
    repo.points[5].data_stale = true;
    const auto report = readReport(repo);
    for (std::size_t i = 0; i < std::size(ids); ++i) {
        const auto row = deviceRow(report, "zones", ids[i]);
        QCOMPARE(row["zone_id"].toString(), names[i]);
        QCOMPARE(row["zone_index"].toInt(-1), int(i / 2));
        QCOMPARE(row["slot_in_zone"].toInt(), i % 2 == 0 ? 1 : 25);
        QCOMPARE(row["row"].toInt(), i % 2 == 0 ? 1 : 5);
        QCOMPARE(row["col"].toInt(), i % 2 == 0 ? 1 : 5);
        QCOMPARE(row["sample_count"].toInt(), 1);
    }
    const auto fault = deviceRow(report, "zones", 50);
    QCOMPARE(fault["latest_state"].toInt(), int(DeviceState::Fault));
    QCOMPARE(fault["active_fault_mask"].toInt(), 4);
    QCOMPARE(fault["unacknowledged_count"].toInt(), 2);
    QCOMPARE(report["coverage"].toObject()["unknown_devices"].toInt(), 115);
    const auto zones = report["zone_summaries"].toArray();
    for (int zone = 0; zone < 4; ++zone) {
        const auto row = zones[zone].toObject();
        QCOMPARE(row["zone_id"].toString(), names[zone * 2]);
        QCOMPARE(row["device_range_start"].toInt(), 1 + zone * 25);
        QCOMPARE(row["device_range_end"].toInt(), 25 + zone * 25);
        QCOMPARE(row["expected_devices"].toInt(), 25);
        QCOMPARE(row["observed_devices"].toInt(), 2);
        QCOMPARE(row["unknown_devices"].toInt(), 23);
    }
    QCOMPARE(zones[0].toObject()["printing_count"].toInt(), 1);
    QCOMPARE(zones[0].toObject()["idle_count"].toInt(), 1);
    QCOMPARE(zones[1].toObject()["paused_count"].toInt(), 1);
    QCOMPARE(zones[1].toObject()["fault_count"].toInt(), 1);
    QCOMPARE(zones[2].toObject()["offline_count"].toInt(), 1);
    QCOMPARE(zones[2].toObject()["stale_count"].toInt(), 1);
    QCOMPARE(zones[2].toObject()["printing_count"].toInt(-1), 0);
}

void ExtensionsTest::heatFieldsAndEvents()
{
    FakeRepository repo;
    repo.points = {point(1, 2, 2000, 0), point(1, 1, 0), point(2, 1, 0), point(3, 1, 0),
                   point(4, 1, 0), point(5, 1, 0), point(6, 1, 0)};
    repo.points[0].sample.hotend_temperature_centi_c = 0;
    repo.points[0].sample.field_states.set(Field::BedTemperature, FieldStatus::Missing);
    repo.points[1].sample.bed_temperature_centi_c = -250;
    repo.points[2].sample.hotend_temperature_centi_c = 21000;
    repo.points[3].sample.hotend_temperature_centi_c = 22000;
    repo.points[4].sample.hotend_temperature_centi_c = 25000;
    repo.points[5].sample.field_states.set(Field::HotendTemperature, FieldStatus::Invalid);
    repo.points[5].sample.field_states.set(Field::BedTemperature, FieldStatus::Missing);
    repo.points[5].sample.field_states.set(Field::RemainingFilament, FieldStatus::Invalid);
    repo.points[6].data_stale = true;
    repo.events = {alarmEvent(1, 1), alarmEvent(1, 2), alarmEvent(1, 2), alarmEvent(2, 3), alarmEvent(9, 4)};
    repo.events.front().phase = AlarmPhase::RecoveredPhysical;
    repo.events.front().reminder_count = 0;
    const auto report = readReport(repo);
    const auto summary = report["heat_summary"].toObject();
    QCOMPARE(summary["fleet_median_hotend_c"].toDouble(), 215.0);
    QCOMPARE(summary["valid_hotend_devices"].toInt(), 4);
    QCOMPARE(summary["hotend_c"].toObject()["min"].toDouble(-1), 0.0);
    QCOMPARE(summary["hotend_c"].toObject()["max"].toDouble(), 250.0);
    QCOMPARE(summary["bed_c"].toObject()["min"].toDouble(), -2.5);
    QCOMPARE(summary["alarm_count_range"].toObject()["max"].toInt(), 2);
    const auto first = deviceRow(report, "heat_map", 1);
    QCOMPARE(first["hotend_deviation_c"].toDouble(), -215.0);
    QCOMPARE(first["bed_c"].toDouble(), -2.5);
    QCOMPARE(first["bed_sample_seq"].toString(), "1");
    QCOMPARE(first["hotend_sample_seq"].toString(), "2");
    QCOMPARE(first["filament_remaining_g"].toDouble(-1), 0.0);
    QCOMPARE(first["alarm_count"].toInt(), 2);
    QCOMPARE(deviceRow(report, "heat_map", 2)["alarm_count"].toInt(), 1);
    for (const auto id : {5u, 6u}) {
        const auto row = deviceRow(report, "heat_map", id);
        for (const auto *key : {"hotend_c", "hotend_deviation_c", "bed_c", "filament_remaining_g"}) {
            QVERIFY2(row[key].isNull(), key);
        }
    }
    const auto zone = report["zone_summaries"].toArray().first().toObject();
    QCOMPARE(zone["mean_hotend_c"].toDouble(), 170.0);
    QCOMPARE(zone["mean_hotend_deviation_c"].toDouble(), -45.0);
    QCOMPARE(zone["mean_filament_remaining_g"].toDouble(), 600.0);
    QCOMPARE(zone["mean_utilization_pct"].toDouble(), 100.0);
    QCOMPARE(zone["alarm_count"].toInt(), 4);
    QCOMPARE(zone["observed_devices"].toInt(), 6);
    QCOMPARE(zone["refill_urgent_count"].toInt(), 1);
    repo.points[0].sample.field_states.set(Field::HotendTemperature, FieldStatus::Missing);
    repo.points[1].sample.field_states.set(Field::HotendTemperature, FieldStatus::NotApplicable);
    const auto odd = readReport(repo);
    QCOMPARE(odd["heat_summary"].toObject()["fleet_median_hotend_c"].toDouble(), 220.0);
}

void ExtensionsTest::unavailableReadings()
{
    FakeRepository repo;
    repo.points = {point(1, 1, 500), point(2, 1, 500), point(3, 1, 500), point(4, 1, 500)};
    repo.points[0].offline = true;
    repo.points[1].data_stale = true;
    repo.points[2].sample.device_state = DeviceState::Offline;
    repo.points[3].sample.field_states.set(Field::DeviceState, FieldStatus::Invalid);
    const auto report = readReport(repo);
    const auto coverage = report["coverage"].toObject();
    QCOMPARE(coverage["valid_telemetry_devices"].toInt(-1), 0);
    QCOMPARE(coverage["observed_devices"].toInt(), 4);
    QVERIFY(!coverage["uncalculable_reason"].toString().isEmpty());
    QVERIFY(report["heat_summary"].toObject()["fleet_median_hotend_c"].isNull());
    QVERIFY(deviceRow(report, "zones", 4)["latest_state"].isNull());
    for (const auto &value : report["refill_forecast"].toArray()) {
        verifyUnavailable(value.toObject());
    }
}

void ExtensionsTest::utilization()
{
    FakeRepository repo;
    repo.points = {point(1, 3, 4000), point(1, 1, 0), point(1, 2, 1000),
                   point(1, 5, 9000), point(1, 6, 10000), point(1, 7, 11000),
                   point(1, 8, 1000), point(1, 9, 1000), point(2, 1, 0),
                   point(3, 1, 0), point(3, 2, 0), point(4, 1, 0), point(4, 2, 1000)};
    repo.points[2].sample.device_state = DeviceState::Idle;
    repo.points[4].data_stale = true;
    repo.points[11].sample.device_state = DeviceState::Paused;
    const auto report = readReport(repo);
    const auto heat = deviceRow(report, "heat_map", 1);
    QCOMPARE(heat["utilization_pct"].toDouble(), 25.0);
    QVERIFY(heat["utilization_uncalculable_reason"].toString().isEmpty());
    for (const auto id : {2u, 3u}) {
        const auto row = deviceRow(report, "heat_map", id);
        QVERIFY(row["utilization_pct"].isNull());
        QVERIFY(!row["utilization_uncalculable_reason"].toString().isEmpty());
    }
    QCOMPARE(deviceRow(report, "heat_map", 4)["utilization_pct"].toDouble(-1), 0.0);
    const auto zone = report["zone_summaries"].toArray().first().toObject();
    QCOMPARE(zone["mean_utilization_pct"].toDouble(), 12.5);
}

void ExtensionsTest::measuredAndRules()
{
    FakeRepository repo;
    repo.points = {point(37, 101, UINT64_MAX, 798000), point(37, 100, UINT64_MAX - 4000),
                   point(38, 1, 0), point(38, 2, 4000, 798000)};
    repo.points[0].sample.remaining_time_s = 1597;
    repo.points[3].sample.remaining_time_s = 1596;
    repo.limits = {lowRule(0, 50, 500000), lowRule(37, 3, 600000, UINT64_MAX),
                   lowRule(37, 1, 650000), lowRule(0, 10, 550000), lowRule(38, 55, 700000),
                   lowRule(37, 100, 200000)};
    repo.limits[4].trigger_below = false;
    repo.limits[5].field = Field::BedTemperature;
    const auto report = readReport(repo);
    const auto device = deviceRow(report, "refill_forecast", 37);
    QCOMPARE(device["status"].toString(), "warning");
    QCOMPARE(device["remaining_mg"].toInt(), 798000);
    QCOMPARE(device["remaining_g"].toDouble(), 798.0);
    QCOMPARE(device["threshold_mg"].toInt(), 600000);
    QCOMPARE(device["threshold_g"].toDouble(), 600.0);
    QCOMPARE(device["threshold_rule_version"].toInt(), 3);
    QCOMPARE(device["threshold_rule_id"].toString(), "18446744073709551615");
    QCOMPARE(device["threshold_source"].toString(), "device_override");
    QCOMPARE(device["rate_source"].toString(), "measured_consumption");
    QCOMPARE(device["consumption_rate_g_per_process_h"].toDouble(), 1800.0);
    QCOMPARE(device["eta_calculable"], QJsonValue(true));
    QCOMPARE(device["eta_to_threshold_process_s"].toDouble(), 396.0);
    QCOMPARE(device["eta_to_empty_process_s"].toDouble(), 1596.0);
    QCOMPARE(device["short_for_current_job"], QJsonValue(true));
    QCOMPARE(device["uncalculable_reason"].toString(), "");
    const auto other = deviceRow(report, "refill_forecast", 38);
    QCOMPARE(other["status"].toString(), "ok");
    QCOMPARE(other["threshold_source"].toString(), "fleet_default");
    QCOMPARE(other["threshold_rule_version"].toInt(), 50);
    QCOMPARE(other["threshold_mg"].toInt(), 500000);
    QCOMPARE(other["short_for_current_job"], QJsonValue(false));
    QCOMPARE(report["zone_summaries"].toArray()[1].toObject()["refill_urgent_count"].toInt(), 1);
    repo.points[0].sample.field_states.set(Field::RemainingTime, FieldStatus::Missing);
    const auto missing = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(missing["short_for_current_job"], QJsonValue(false));
}

void ExtensionsTest::unrelatedRules()
{
    FakeRepository repo;
    repo.points = {point(37, 1, 0), point(37, 2, 4000, 798000)};
    repo.points.back().sample.remaining_time_s = 100;
    auto sustained = lowRule(37, 3, 900000, 8);
    sustained.kind = AlarmRuleKind::Sustained;
    auto real = lowRule(37, 4, 900000, 9);
    real.clock = AlarmClock::Real;
    for (const auto &interference : {rateRule(37, 2), sustained, real}) {
        repo.limits = {rateRule(0, 1), interference, lowRule(0, 1, 500000)};
        const auto report = readReport(repo);
        const auto row = deviceRow(report, "refill_forecast", 37);
        QCOMPARE(row["threshold_rule_id"].toString(), "5");
        QCOMPARE(row["threshold_source"].toString(), "fleet_default");
        QCOMPARE(row["threshold_mg"].toInt(), 500000);
        QCOMPARE(row["eta_to_threshold_process_s"].toDouble(), 596.0);
        QCOMPARE(row["status"].toString(), "ok");
        QCOMPARE(report["zone_summaries"].toArray()[1].toObject()["refill_urgent_count"].toInt(-1), 0);
        repo.limits.pop_back();
        const auto fallback = deviceRow(readReport(repo), "refill_forecast", 37);
        QCOMPARE(fallback["threshold_source"].toString(), "fallback_default");
        QCOMPARE(fallback["threshold_mg"].toInt(), 500000);
        QVERIFY(fallback["threshold_rule_id"].isNull());
    }
}

void ExtensionsTest::ruleOrder()
{
    FakeRepository repo;
    repo.points = {point(37, 1, 0), point(37, 2, 4000, 798000)};
    repo.limits = {lowRule(37, 2, 900000, 9), lowRule(0, 99, 500000),
                   lowRule(37, 4, 650000, 10), lowRule(37, 4, 600000, 9),
                   lowRule(37, 1, 700000, 9), rateRule(37, 100)};
    const auto chosen = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(chosen["threshold_rule_id"].toString(), "9");
    QCOMPARE(chosen["threshold_rule_version"].toInt(), 4);
    QCOMPARE(chosen["threshold_mg"].toInt(), 600000);
    std::reverse(repo.limits.begin(), repo.limits.end());
    QCOMPARE(deviceRow(readReport(repo), "refill_forecast", 37), chosen);

    // Only the fake repository can supply conflicting copies of one ID and version.
    repo.limits.push_back(lowRule(37, 4, 590000, 9));
    QCOMPARE(deviceRow(readReport(repo), "refill_forecast", 37), chosen);
    std::reverse(repo.limits.begin(), repo.limits.end());
    QCOMPARE(deviceRow(readReport(repo), "refill_forecast", 37), chosen);

    // A newer revision of the same stable ID supersedes the old one before selection.
    auto changed = lowRule(37, 5, 950000, 9);
    changed.trigger_below = false;
    repo.limits.push_back(changed);
    const auto next = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(next["threshold_rule_id"].toString(), "10");
    std::reverse(repo.limits.begin(), repo.limits.end());
    QCOMPARE(deviceRow(readReport(repo), "refill_forecast", 37), next);
}

void ExtensionsTest::exactlyEnoughForJob()
{
    FakeRepository repo;
    repo.points = {point(1, 1, 0, 510051), point(1, 2, 5500, 510000)};
    repo.points.back().sample.remaining_time_s = 55000;
    const auto row = deviceRow(readReport(repo), "refill_forecast", 1);
    QCOMPARE(row["short_for_current_job"], QJsonValue(false));
    QCOMPARE(row["status"].toString(), "ok");
    QCOMPARE(row["eta_to_empty_process_s"].toDouble(), 55000.0);
}

void ExtensionsTest::largeIntegerBoundary_data()
{
    QTest::addColumn<quint32>("remaining");
    QTest::addColumn<quint32>("consumed");
    QTest::addColumn<quint64>("elapsed");
    QTest::addColumn<quint32>("seconds");
    QTest::addColumn<bool>("shortage");
    QTest::newRow("one-less-than-required") << 24999999u << 21175000u << 400000001ULL << 472255u << true;
    QTest::newRow("exact-fit") << 7205761u << 7205761u << 10000001000ULL << 10000001u << false;
    QTest::newRow("large-products") << 1000000u << 48000000u << 206158430160000ULL << UINT32_MAX << false;
    QTest::newRow("large-products-minus-ms") << 1000000u << 48000000u << 206158430159999ULL << UINT32_MAX << true;
    QTest::newRow("max-process-clock") << 800000u << 5000u << UINT64_MAX << UINT32_MAX << false;
}

void ExtensionsTest::largeIntegerBoundary()
{
    QFETCH(quint32, remaining);
    QFETCH(quint32, consumed);
    QFETCH(quint64, elapsed);
    QFETCH(quint32, seconds);
    QFETCH(bool, shortage);
    FakeRepository repo;
    repo.points = {point(37, 1, 0, remaining + consumed), point(37, 2, elapsed, remaining)};
    setJob(repo.points.front(), UINT64_MAX);
    setJob(repo.points.back(), UINT64_MAX);
    repo.points.back().sample.remaining_time_s = seconds;
    const auto row = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(row["short_for_current_job"], QJsonValue(shortage));
    QCOMPARE(row["status"].toString(), shortage ? "warning" : "ok");
    QVERIFY(row["eta_to_empty_process_s"].isDouble());
}

void ExtensionsTest::instantFlowBoundary()
{
    FakeRepository repo;
    repo.points = {point(37, 1, 0), point(37, 2, 500)};
    repo.points.back().sample.material_flow_mg_per_min = 6000;
    for (const auto seconds : {7999u, 8000u, 8001u}) {
        repo.points.back().sample.remaining_time_s = seconds;
        const auto row = deviceRow(readReport(repo), "refill_forecast", 37);
        QCOMPARE(row["rate_source"].toString(), "extrusion_flow_instant");
        QCOMPARE(row["eta_to_empty_process_s"].toDouble(), 8000.0);
        QCOMPARE(row["short_for_current_job"], QJsonValue(seconds > 8000));
        QCOMPARE(row["status"].toString(), seconds > 8000 ? "warning" : "ok");
    }
}

void ExtensionsTest::refillAndFlow()
{
    FakeRepository repo;
    repo.points = {point(1, 1, 0, 1100000), point(1, 2, 8000, 300000),
                   point(1, 3, 10000, 900000), point(1, 4, 11000, 899800), point(1, 5, 12000, 899800),
                   point(2, 1, 0), point(2, 2, 500)};
    repo.points[4].sample.material_flow_mg_per_min = 15000;
    repo.points[6].sample.material_flow_mg_per_min = 6000;
    const auto report = readReport(repo);
    const auto measured = deviceRow(report, "refill_forecast", 1);
    QCOMPARE(measured["rate_source"].toString(), "measured_consumption");
    QCOMPARE(measured["consumption_rate_g_per_process_h"].toDouble(), 360.0);
    QCOMPARE(measured["eta_to_empty_process_s"].toDouble(), 8998.0);
    QCOMPARE(measured["threshold_source"].toString(), "fallback_default");
    QCOMPARE(measured["threshold_mg"].toInt(), 500000);
    QVERIFY(measured["threshold_rule_id"].isNull());
    QVERIFY(measured["threshold_rule_version"].isNull());
    const auto flow = deviceRow(report, "refill_forecast", 2);
    QCOMPARE(flow["rate_source"].toString(), "extrusion_flow_instant");
    QCOMPARE(flow["consumption_rate_g_per_process_h"].toDouble(), 360.0);
    QCOMPARE(flow["eta_to_threshold_process_s"].toDouble(), 3000.0);
    QCOMPARE(flow["eta_to_empty_process_s"].toDouble(), 8000.0);
    repo.points[6].sample.field_states.set(Field::MaterialFlow, FieldStatus::Invalid);
    verifyUnavailable(deviceRow(readReport(repo), "refill_forecast", 2));
}

void ExtensionsTest::noFalseEta()
{
    FakeRepository repo;
    for (std::uint32_t id = 1; id <= 13; ++id) {
        repo.points.push_back(point(id, 1, 1000));
        auto latest = point(id, 2, 4000, 799000);
        latest.sample.remaining_time_s = 99999;
        switch (id) {
        case 1: latest.offline = true; break;
        case 2: latest.data_stale = true; break;
        case 3: latest.sample.device_state = DeviceState::Idle; break;
        case 4: latest.sample.device_state = DeviceState::Paused; break;
        case 5: latest.sample.field_states.set(Field::RemainingFilament, FieldStatus::Invalid); break;
        case 6: latest.sample.sample_seq = 3; break;
        case 7: latest.sample.process_time_ms = 2999; break;
        case 8: latest.sample.process_time_ms = 999; break;
        case 9: latest.sample.filament_remaining_mg = 900000; break;
        case 10: latest.sample.filament_remaining_mg = 800000; break;
        case 11: repo.points.back().data_stale = true; break;
        case 12: repo.points.back().sample.field_states.set(Field::RemainingFilament, FieldStatus::Missing); break;
        case 13: latest.sample.process_time_ms = 1000; break;
        }
        repo.points.push_back(latest);
    }
    repo.points.push_back(point(14, 1, 1000));
    const auto report = readReport(repo);
    for (std::uint32_t id = 1; id <= 14; ++id) {
        verifyUnavailable(deviceRow(report, "refill_forecast", id));
    }
    const auto invalid = deviceRow(report, "refill_forecast", 5);
    QVERIFY(invalid["remaining_mg"].isNull() && invalid["remaining_g"].isNull());
    QCOMPARE(deviceRow(report, "heat_map", 5)["filament_sample_seq"].toString(), "1");
    QVERIFY(deviceRow(report, "heat_map", 6)["utilization_pct"].isNull());
}

void ExtensionsTest::emptySpool()
{
    FakeRepository repo;
    repo.points = {point(1, 1, 0, 0), point(2, 1, 0, 0), point(3, 1, 0, 0), point(4, 1, 0, 0)};
    repo.points[1].active_fault_mask = faultMask(FaultBit::FilamentRunout);
    repo.points[1].sample.device_state = DeviceState::Fault;
    repo.points[1].sample.remaining_time_s = 10;
    repo.points[2].sample.remaining_time_s = 10;
    repo.points[2].sample.field_states.set(Field::RemainingTime, FieldStatus::Invalid);
    repo.points[3].sample.field_states.set(Field::RemainingFilament, FieldStatus::Missing);
    const auto report = readReport(repo);
    for (const auto id : {1u, 2u, 3u}) {
        const auto row = deviceRow(report, "refill_forecast", id);
        QCOMPARE(row["status"].toString(), "dry");
        QCOMPARE(row["eta_calculable"], QJsonValue(true));
        QCOMPARE(row["eta_to_threshold_process_s"].toDouble(-1), 0.0);
        QCOMPARE(row["eta_to_empty_process_s"].toDouble(-1), 0.0);
        QCOMPARE(row["short_for_current_job"], QJsonValue(id == 2));
        QVERIFY(row["consumption_rate_g_per_process_h"].isNull());
    }
    verifyUnavailable(deviceRow(report, "refill_forecast", 4));
}

void ExtensionsTest::positiveRunout()
{
    FakeRepository repo;
    repo.points = {point(1, 1, 0, 800000), point(2, 1, 0, 499999)};
    for (auto &p : repo.points) {
        p.sample.device_state = DeviceState::Fault;
        p.sample.remaining_time_s = 10;
        p.active_fault_mask = p.sample.fault_mask = faultMask(FaultBit::FilamentRunout);
    }
    const auto report = readReport(repo);
    const auto high = deviceRow(report, "refill_forecast", 1);
    QCOMPARE(high["remaining_mg"].toInt(), 800000);
    verifyUnavailable(high);
    QVERIFY(high["uncalculable_reason"].toString().contains("断料故障"));
    const auto low = deviceRow(report, "refill_forecast", 2);
    QCOMPARE(low["remaining_mg"].toInt(), 499999);
    QCOMPARE(low["status"].toString(), "below_threshold");
    QCOMPARE(low["eta_calculable"], QJsonValue(false));
    QCOMPARE(low["eta_to_threshold_process_s"].toDouble(-1), 0.0);
    QVERIFY(low["eta_to_empty_process_s"].isNull());
    QVERIFY(low["consumption_rate_g_per_process_h"].isNull());
    QCOMPARE(low["short_for_current_job"], QJsonValue(false));
    QVERIFY(low["uncalculable_reason"].toString().contains("断料故障"));
    QCOMPARE(report["zone_summaries"].toArray()[0].toObject()["refill_urgent_count"].toInt(), 1);
}

void ExtensionsTest::clearedRunout()
{
    FakeRepository repo;
    auto fault = point(37, 2, 1000);
    fault.sample.device_state = DeviceState::Fault;
    fault.active_fault_mask = fault.sample.fault_mask = faultMask(FaultBit::FilamentRunout);
    repo.points = {point(37, 1, 0), fault, point(37, 3, 4000, 799900)};
    verifyUnavailable(deviceRow(readReport(repo), "refill_forecast", 37));
    repo.points.push_back(point(37, 4, 6000, 799700));
    const auto resumed = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(resumed["status"].toString(), "ok");
    QCOMPARE(resumed["consumption_rate_g_per_process_h"].toDouble(), 360.0);
    QCOMPARE(resumed["eta_to_empty_process_s"].toDouble(), 7997.0);
}

void ExtensionsTest::retainedRunout()
{
    FakeRepository repo;
    repo.points = {point(37, 1, 0), point(37, 2, 3000, 798500)};
    auto &latest = repo.points.back();
    latest.sample.field_states.set(Field::FaultMask, FieldStatus::Invalid);
    latest.active_fault_mask = faultMask(FaultBit::FilamentRunout);
    latest.sample.remaining_time_s = 9000;
    const auto row = deviceRow(readReport(repo), "refill_forecast", 37);
    verifyUnavailable(row);
    QCOMPARE(row["remaining_mg"].toInt(), 798500);
    QVERIFY(row["uncalculable_reason"].toString().contains("断料故障"));
    repo.points.push_back(point(37, 3, 6000, 797000));
    verifyUnavailable(deviceRow(readReport(repo), "refill_forecast", 37));
}

void ExtensionsTest::printAfterIdle()
{
    FakeRepository repo;
    for (unsigned seq = 1; seq <= 7; ++seq) {
        auto idle = point(37, seq, 1000 * seq);
        idle.sample.device_state = DeviceState::Idle;
        repo.points.push_back(idle);
    }
    const unsigned remaining[] = {799893, 799793, 799702};
    const unsigned flow[] = {6465, 5965, 5465};
    for (unsigned i = 0; i < 3; ++i) {
        auto printing = point(37, 8 + i, 1000 * (8 + i), remaining[i]);
        setJob(printing, 42);
        printing.sample.material_flow_mg_per_min = flow[i];
        printing.sample.remaining_time_s = 19999 - i;
        repo.points.push_back(printing);
    }
    const auto report = readReport(repo);
    const auto row = deviceRow(report, "refill_forecast", 37);
    QCOMPARE(row["status"].toString(), "warning");
    QCOMPARE(row["short_for_current_job"], QJsonValue(true));
    QCOMPARE(row["consumption_rate_g_per_process_h"].toDouble(), 343.8);
    QCOMPARE(row["eta_to_empty_process_s"].toDouble(), 799702.0 * 2 / 191);
    QCOMPARE(deviceRow(report, "heat_map", 37)["utilization_pct"].toDouble(), 200.0 / 9);
}

void ExtensionsTest::newPrintSegment()
{
    for (const auto state : {DeviceState::Idle, DeviceState::Paused, DeviceState::Fault,
                             DeviceState::Stopping, DeviceState::Printing}) {
        FakeRepository repo;
        repo.points = {point(37, 1, 0), point(37, 2, 2000), point(37, 3, 4000)};
        repo.points[1].sample.device_state = state;
        for (auto &p : repo.points) {
            setJob(p, 42);
        }
        if (state == DeviceState::Printing) {
            setJob(repo.points.back(), 43);
        }
        repo.points.back().sample.material_flow_mg_per_min = 6000;
        verifyUnavailable(deviceRow(readReport(repo), "refill_forecast", 37));
        repo.points.back().sample.filament_remaining_mg = 799500;
        verifyUnavailable(deviceRow(readReport(repo), "refill_forecast", 37));
    }
    FakeRepository repo;
    for (int validIndex : {0, 1}) {
        repo.points = {point(37, 1, 0), point(37, 2, 2000)};
        setJob(repo.points[validIndex], 42);
        repo.points.back().sample.material_flow_mg_per_min = 6000;
        verifyUnavailable(deviceRow(readReport(repo), "refill_forecast", 37));
    }
}

void ExtensionsTest::thresholdBoundary()
{
    FakeRepository repo;
    repo.limits = {lowRule(0, 1, 500000)};
    for (const auto mg : {499999u, 500000u, 500001u}) {
        repo.points = {point(37, 1, 0, mg + 1000), point(37, 2, 2000, mg)};
        const auto report = readReport(repo);
        const auto row = deviceRow(report, "refill_forecast", 37);
        QCOMPARE(row["status"].toString(), mg <= 500000 ? "below_threshold" : "ok");
        QCOMPARE(row["eta_to_threshold_process_s"].toDouble(-1), mg <= 500000 ? 0.0 : 0.002);
        QCOMPARE(row["eta_to_empty_process_s"].toDouble(), mg / 500.0);
        QCOMPARE(report["zone_summaries"].toArray()[1].toObject()["refill_urgent_count"].toInt(-1),
                 mg <= 500000 ? 1 : 0);
    }
    repo.points = {point(37, 1, 0, 500000)};
    repo.points.back().sample.device_state = DeviceState::Paused;
    const auto paused = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(paused["status"].toString(), "below_threshold");
    QCOMPARE(paused["eta_calculable"], QJsonValue(false));
    QCOMPARE(paused["eta_to_threshold_process_s"].toDouble(-1), 0.0);
    QVERIFY(paused["eta_to_empty_process_s"].isNull());
    QVERIFY(!paused["uncalculable_reason"].toString().isEmpty());
}

void ExtensionsTest::completedJob()
{
    FakeRepository repo;
    repo.points = {point(37, 1, 0), point(37, 2, 2000, 799000)};
    for (auto &p : repo.points) {
        setJob(p, 42);
    }
    auto &last = repo.points.back().sample;
    last.progress_centi_pct = 10000;
    last.remaining_time_s = 0;
    const auto finished = deviceRow(readReport(repo), "refill_forecast", 37);
    verifyUnavailable(finished);
    QVERIFY(finished["uncalculable_reason"].toString().contains("完工"));
    for (const auto field : {Field::Progress, Field::RemainingTime}) {
        last.field_states.set(field, FieldStatus::Missing);
        const auto incomplete = deviceRow(readReport(repo), "refill_forecast", 37);
        QCOMPARE(incomplete["eta_calculable"], QJsonValue(true));
        QCOMPARE(incomplete["short_for_current_job"], QJsonValue(false));
        last.field_states.set(field, FieldStatus::Valid);
    }
    last.filament_remaining_mg = 0;
    const auto dry = deviceRow(readReport(repo), "refill_forecast", 37);
    QCOMPARE(dry["status"].toString(), "dry");
    QCOMPARE(dry["eta_to_empty_process_s"].toDouble(-1), 0.0);
    QCOMPARE(dry["short_for_current_job"], QJsonValue(false));
    QVERIFY(dry["uncalculable_reason"].toString().contains("完工"));
}

void ExtensionsTest::hundredThousandSamples()
{
    FakeRepository repo;
    repo.points.reserve(100000);
    for (std::uint32_t seq = 1000; seq > 0; --seq) {
        for (std::uint32_t id = 1; id <= 100; ++id) {
            repo.points.push_back(benchmarkPoint(id, seq));
        }
    }
    const auto provider = createExtensionProvider();
    const auto filter = wholeBatch();
    QElapsedTimer timer;
    timer.start();
    const auto json = provider->report(repo, filter);
    const auto elapsedNs = timer.nsecsElapsed();
    qInfo() << "Fake repository 100 x 1000 report including copy and sorting (ms)" << elapsedNs / 1e6;
    QCOMPARE(repo.historyCalls, 1);
    QCOMPARE(repo.alarmCalls, 1);
    QCOMPARE(repo.ruleCalls, 1);
    const auto report = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
    verifySchema(report, filter);
    QCOMPARE(report["window"].toObject()["sample_count"].toInt(), 100000);
    QCOMPARE(report["coverage"].toObject()["valid_telemetry_devices"].toInt(), 100);
    QCOMPARE(report["coverage"].toObject()["unknown_devices"].toInt(-1), 0);
    QCOMPARE(report["heat_summary"].toObject()["fleet_median_hotend_c"].toDouble(), 205.505);
    QCOMPARE(deviceRow(report, "heat_map", 1)["latest_sample_seq"].toString(), "1000");
    QCOMPARE(deviceRow(report, "refill_forecast", 100)["consumption_rate_g_per_process_h"].toDouble(), 72.0);
}

QTEST_GUILESS_MAIN(ExtensionsTest)
#include "test_extensions.moc"

#include "client_options.h"
#include "client_models.h"
#include "codec.h"
#include "command_digest.h"
#include "fakes.h"
#include "history_fixture.h"
#include "lifecycle.h"

#include <QTemporaryDir>
#include <QtTest>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace fdm::client;
using namespace fdm::common;
using namespace client_test;

static QJsonValue replaceField(QJsonValue root, QStringList path, const QJsonValue &value)
{
    if (path.isEmpty()) return value;
    const auto key = path.takeFirst();
    if (root.isArray()) {
        auto array = root.toArray();
        const int i = key.toInt();
        array[i] = replaceField(array.at(i), path, value);
        return array;
    }
    auto object = root.toObject();
    object.insert(key, replaceField(object.value(key), path, value));
    return object;
}

class ClientTests : public QObject {
    Q_OBJECT

private slots:
    void firstDegradedSnapshotCannotBeOverwritten()
    {
        Session s;
        s.options.autoStart = true;
        s.fake.initial.storage_degraded = true;
        s.fake.initial.status_summary = "degraded at registration";
        s.fake.followupHealth = ConsoleHealthState{};
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(!s.ui->snapshot().storage_degraded);
        QVERIFY(s.ui->message().contains("degraded at registration"));
        QVERIFY(!s.ui->ready());
        QVERIFY(!s.ui->startSimulator());
        QVERIFY(!s.ui->acknowledge(batchHex({1}), "42"));
        QVERIFY(!s.ui->exportHistory({}, s.dir.filePath("not-allowed.csv")));
        QCOMPARE(s.fake.starts.load(), 0);

        Session changed;
        changed.options.autoStart = true;
        changed.fake.followupHealth = s.fake.initial;
        changed.begin();
        QTRY_VERIFY(changed.initialized);
        QCOMPARE(changed.fake.starts.load(), 0);
        QVERIFY(!changed.ui->ready());
    }

    void malformedReports_data()
    {
        QTest::addColumn<QString>("invalid");
        const auto valid = QJsonDocument::fromJson(FakeState::validReport({1}).toUtf8()).object();
        const auto bad = [&](const char *name, const QString &path, const QJsonValue &value) {
            const auto modified = replaceField(valid, path.split('.'), value).toObject();
            QVERIFY2(modified != valid, name);
            QTest::newRow(name) << QString::fromUtf8(QJsonDocument(modified).toJson(QJsonDocument::Compact));
        };
        const QJsonValue absent(QJsonValue::Undefined);
        bad("null samples", "window.sample_count", QJsonValue::Null);
        bad("fractional samples", "window.sample_count", 0.25);
        bad("object coverage", "coverage.observed_devices", QJsonObject{});
        bad("negative count", "coverage.unknown_devices", -1);
        bad("string count", "coverage.unknown_devices", "98");
        bad("boolean hint", "coverage.configured_devices_hint", true);
        bad("missing coverage", "coverage.valid_telemetry_devices", absent);
        bad("null heat point", "heat_map.0", QJsonValue::Null);
        bad("invalid id", "heat_map.0.device_id", 0);
        bad("fractional id", "heat_map.0.device_id", 37.5);
        bad("missing zone id", "zones.1.zone_id", absent);
        bad("refill type", "refill_forecast.0.device_id", "1");
        bad("id overflow", "zones.1.device_id", 4294967296.);
        bad("time overflow", "generated_utc_ms", "18446744073709551616");
        bad("signed time", "generated_utc_ms", "+24");
        bad("space time", "window.from_utc_ms", " 1000");
        bad("wrong window from", "window.from_utc_ms", "123");
        bad("wrong window to", "window.to_utc_ms", "456");
        bad("wrong window scope", "window.device_id", 37);
        bad("nested u64", "heat_map.0.job_id", "+1");
        bad("invalid vision", "vision", QJsonArray{});
        bad("array capabilities", "capabilities", QJsonArray{});
        bad("empty capabilities", "capabilities", QJsonObject{});
        bad("missing capability", "capabilities.vision_pilot", absent);
        bad("integer capability", "capabilities.refill_forecast", 1);
        bad("duplicate heat device", "heat_map.1", valid["heat_map"].toArray().at(0));
        bad("heat id set", "heat_map.1.device_id", 38);
        bad("refill id set", "refill_forecast.1.device_id", 38);
        bad("zones id set", "zones", QJsonArray{});
        bad("negative remaining mg", "refill_forecast.0.remaining_mg", -1);
        bad("boolean remaining mg", "refill_forecast.0.remaining_mg", true);
        bad("fraction remaining mg", "refill_forecast.0.remaining_mg", 1.5);
        bad("overflow remaining mg", "refill_forecast.0.remaining_mg", 4294967296.);
        bad("negative alarm", "heat_map.0.alarm_count", -1);
        bad("boolean alarm", "heat_map.0.alarm_count", false);
        bad("bad seq", "heat_map.0.latest_sample_seq", QJsonArray{});
        bad("object threshold", "refill_forecast.0.threshold_mg", QJsonObject{});
        bad("boolean threshold", "refill_forecast.0.threshold_mg", true);
        bad("fractional threshold", "refill_forecast.0.threshold_mg", 1.5);
        bad("negative version", "refill_forecast.0.threshold_rule_version", -1);
        bad("boolean version", "refill_forecast.0.threshold_rule_version", true);
        bad("version array", "refill_forecast.0.threshold_rule_version", QJsonArray{});
        bad("version object", "refill_forecast.0.threshold_rule_version", QJsonObject{});
        bad("version fractional", "refill_forecast.0.threshold_rule_version", 1.25);
        bad("version overflow", "refill_forecast.0.threshold_rule_version", 4294967296.);
        bad("version missing", "refill_forecast.0.threshold_rule_version", absent);
        bad("version null with rule", "refill_forecast.0.threshold_rule_version", QJsonValue::Null);
        bad("dry with positive stock", "refill_forecast.0.status", "dry");
        bad("urgent count contradicts details", "zone_summaries.1.refill_urgent_count", 0);
        bad("false below threshold", "refill_forecast.0.status", "below_threshold");
        bad("below threshold nonzero eta", "refill_forecast.1.eta_to_threshold_process_s", 60);
        bad("below threshold missing eta", "refill_forecast.1.eta_to_threshold_process_s", QJsonValue::Null);
        bad("hidden low stock", "refill_forecast.1.status", "ok");
        bad("false printing", "zone_summaries.0.printing_count", 1);
        bad("missing idle", "zone_summaries.0.idle_count", 0);
        bad("false offline", "zone_summaries.1.offline_count", 1);
        bad("false stale", "zone_summaries.1.stale_count", 1);
        bad("wrong mean filament", "zone_summaries.1.mean_filament_remaining_g", 401);
        bad("wrong mean hotend", "zone_summaries.1.mean_hotend_c", 0);
        bad("alarm count below observed", "zone_summaries.1.alarm_count", 2);
        bad("missing zone summaries", "zone_summaries", absent);
        bad("empty zone summaries", "zone_summaries", QJsonArray{});
        bad("missing zone count", "zone_summaries.1.refill_urgent_count", absent);
        bad("zone range", "zone_summaries.0.device_range_end", 0);
        bad("zone overcount", "zone_summaries.0.refill_urgent_count", 2);
        bad("invalid mean", "zone_summaries.1.mean_utilization_pct", 101);
        bad("missing heat summary", "heat_summary", absent);
        bad("empty heat summary", "heat_summary", QJsonObject{});
        bad("missing range", "heat_summary.alarm_count_range", absent);
        bad("missing range count", "heat_summary.hotend_c.valid_devices", absent);
        bad("range no max", "heat_summary.alarm_count_range.max", absent);
        bad("reversed range", "heat_summary.alarm_count_range.min", 4);
        bad("fractional alarm range", "heat_summary.alarm_count_range.max", 3.5);
        bad("null nonempty range", "heat_summary.bed_c.min", QJsonValue::Null);
        bad("negative utilization", "heat_summary.utilization_pct.min", -1);
    }

    void malformedReports()
    {
        QFETCH(QString, invalid);
        Session s;
        s.fake.initial.active_batch_id = {1};
        s.fake.withExtension = true;
        s.fake.reportJson = invalid;
        s.begin();
        s.ui->setExtensionVisible(true);
        QTRY_COMPARE(s.result("extension")["state"], "Error");
        QVERIFY(s.result("extension")["error"].toString().contains("扩展不可用"));
        QVERIFY(s.ui->ready());
    }

    void refillStatusBoundaries()
    {
        HistoryQueryFilter filter;
        filter.filter_batch = true;
        filter.run_batch_id = {1};
        filter.from_utc_ms = 1000;
        filter.to_utc_ms = 9000;
        const auto valid = QJsonDocument::fromJson(FakeState::validReport({1}).toUtf8()).object();
        auto doc = valid;
        const auto set = [&](const QString &path, const QJsonValue &v) {
            doc = replaceField(doc, path.split('.'), v).toObject();
        };
        const auto parse = [&] {
            return parseReport(QJsonDocument(doc).toJson().toStdString(), filter, {});
        };
        const auto firstStatus = [&] {
            return parse()["refill_forecast"].toList().first().toMap()["status"].toString();
        };
        QCOMPARE(firstStatus(), "uncalculable");
        // Empty-spool facts take precedence over a negative rule.
        for (const auto threshold : {500000, -125}) {
            doc = valid;
            set("refill_forecast.0.threshold_mg", threshold);
            set("refill_forecast.0.threshold_g", threshold / 1000.);
            set("refill_forecast.0.remaining_mg", 0);
            set("refill_forecast.0.remaining_g", 0);
            set("refill_forecast.0.status", "dry");
            set("refill_forecast.0.eta_calculable", true);
            set("refill_forecast.0.eta_to_empty_process_s", 0);
            set("refill_forecast.0.eta_to_threshold_process_s", 0);
            set("refill_forecast.0.uncalculable_reason", "");
            set("zone_summaries.0.refill_urgent_count", 1);
            set("zone_summaries.0.mean_filament_remaining_g", 0);
            set("heat_map.0.filament_remaining_g", 0);
            set("heat_summary.filament_remaining_g.min", 0);
            set("heat_summary.filament_remaining_g.max", 420);
            QCOMPARE(firstStatus(), "dry");
            set("refill_forecast.0.eta_to_empty_process_s", 1);
            QVERIFY_EXCEPTION_THROWN(parse(), std::runtime_error);
            set("refill_forecast.0.eta_to_empty_process_s", QJsonValue::Null);
            set("refill_forecast.0.eta_calculable", false);
            QVERIFY_EXCEPTION_THROWN(parse(), std::runtime_error);
        }
        for (const auto grams : {2000, 2100}) {
            doc = valid;
            set("refill_forecast.0.threshold_source", "device_override");
            set("refill_forecast.0.threshold_mg", grams * 1000);
            set("refill_forecast.0.threshold_g", grams);
            set("refill_forecast.0.status", "below_threshold");
            set("refill_forecast.0.eta_to_threshold_process_s", 0);
            set("zone_summaries.0.refill_urgent_count", 1);
            QCOMPARE(firstStatus(), "below_threshold"); // idle, no empty ETA
            set("refill_forecast.0.threshold_mg", -1000);
            set("refill_forecast.0.threshold_g", -1);
            QVERIFY_EXCEPTION_THROWN(parse(), std::runtime_error);
        }
        doc = valid;
        set("refill_forecast.1.status", "warning");
        set("refill_forecast.1.threshold_mg", 210000);
        set("refill_forecast.1.threshold_g", 210);
        set("refill_forecast.1.eta_to_threshold_process_s", 3600);
        QCOMPARE(parse()["refill_forecast"].toList().last().toMap()["status"], "warning");
        set("refill_forecast.1.short_for_current_job", false);
        QVERIFY_EXCEPTION_THROWN(parse(), std::runtime_error);
        set("refill_forecast.1.status", "ok");
        set("zone_summaries.1.refill_urgent_count", 0);
        QCOMPARE(parse()["refill_forecast"].toList().last().toMap()["status"], "ok");

        // Older temperature readings and alarms without telemetry are legal.
        doc = valid;
        set("zone_summaries.2.alarm_count", 1);
        for (const QString section : {"zones", "heat_map"}) {
            set(section + ".0.data_stale", true);
            set(section + ".0.offline", true);
        }
        set("zone_summaries.0.idle_count", 0);
        set("zone_summaries.0.offline_count", 1);
        set("zone_summaries.0.stale_count", 1);
        set("refill_forecast.0.remaining_mg", QJsonValue::Null);
        set("refill_forecast.0.remaining_g", QJsonValue::Null);
        set("refill_forecast.0.uncalculable_reason", "设备离线、数据过期或设备状态无效");
        for (const QString seq : {"hotend_sample_seq", "bed_sample_seq", "filament_sample_seq"})
            set("heat_map.0." + seq, "99");
        QCOMPARE(firstStatus(), "uncalculable");
        auto reversed = doc["refill_forecast"].toArray();
        reversed.prepend(reversed.takeAt(1));
        doc["refill_forecast"] = reversed;
        QCOMPARE(firstStatus(), "below_threshold");
    }

    void signedThresholdAndSparseReports()
    {
        HistoryQueryFilter filter;
        filter.filter_batch = true;
        filter.run_batch_id = {1};
        filter.from_utc_ms = 1000;
        filter.to_utc_ms = 9000;
        auto doc = QJsonDocument::fromJson(FakeState::validReport({1}).toUtf8()).object();
        const auto parse = [&] {
            return parseReport(QJsonDocument(doc).toJson().toStdString(), filter, {});
        };
        auto forecasts = doc["refill_forecast"].toArray();
        auto row = forecasts[0].toObject();
        row["threshold_mg"] = -125;
        row["threshold_g"] = -0.125;
        row["uncalculable_reason"] = "低料规则阈值为负，无法预测";
        forecasts[0] = row;
        doc["refill_forecast"] = forecasts;
        const auto first = parse()["refill_forecast"].toList().first().toMap();
        QCOMPARE(first["threshold_mg"], "-125");
        QCOMPARE(first["threshold_g"], -0.125);
        QVERIFY(!first["eta_to_empty_process_s"].isValid() || first["eta_to_empty_process_s"].isNull());
        QVERIFY(!first["uncalculable_reason"].toString().isEmpty());
        row["threshold_mg"] = 0;
        row["threshold_g"] = 0;
        row["remaining_mg"] = row["remaining_g"] = QJsonValue::Null;
        row["threshold_rule_version"] = 0;
        forecasts[0] = row;
        doc["refill_forecast"] = forecasts;
        QCOMPARE(parse()["refill_forecast"].toList().first().toMap()["threshold_mg"], "0");

        // Empty observation windows still have four zones and six null ranges.
        for (const auto *key : {"zones", "heat_map", "refill_forecast"}) doc[key] = QJsonArray{};
        auto window = doc["window"].toObject();
        window["sample_count"] = 0;
        doc["window"] = window;
        doc["coverage"] = QJsonObject{{"observed_devices", 0}, {"configured_devices_hint", 100},
            {"unknown_devices", 100}, {"valid_telemetry_devices", 0}, {"uncalculable_reason", "无样本"}};
        auto zones = doc["zone_summaries"].toArray();
        for (int i = 0; i < 2; ++i) {
            auto empty = zones[2].toObject();
            for (const auto *key : {"zone_id", "device_range_start", "device_range_end"})
                empty[key] = zones[i].toObject().value(key);
            zones[i] = empty;
        }
        doc["zone_summaries"] = zones;
        auto heat = doc["heat_summary"].toObject();
        heat["valid_telemetry_devices"] = 0;
        heat["valid_hotend_devices"] = 0;
        heat["fleet_median_hotend_c"] = QJsonValue::Null;
        for (const auto &key : heat.keys()) {
            if (heat[key].isObject()) heat[key] = QJsonObject{{"valid_devices", 0},
                {"min", QJsonValue::Null}, {"max", QJsonValue::Null}};
        }
        doc["heat_summary"] = heat;
        QVERIFY(parse()["heat_map"].toList().isEmpty());
    }

    void coldSnapshotHistory()
    {
        Session s;
        s.fake.historyData = mixedHistory();
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->query("history", {{"fromUtcMs", "900"}, {"toUtcMs", "2000"}}));
        QTRY_COMPARE(s.result("history")["state"], "Ready");
        verifyHistory(s.result("history")["rows"].toList(), s.fake.historyData);
        const auto live = deviceRow(s.fake.historyData.front(), false);
        QCOMPARE(live.value("hotend").toMap()["valid"], false);
        QCOMPARE(live.value("connection"), "PendingFirstBeat");
    }

    void queuedExportsSurviveExit()
    {
        for (bool fail : {false, true}) {
            Session s;
            s.fake.withExtension = true;
            s.fake.holdHistory = true;
            s.begin();
            QTRY_VERIFY(s.initialized);
            QVERIFY(s.ui->query("history", {}));
            QTRY_VERIFY(s.fake.readEntered.available());
            const auto path = s.dir.filePath(fail ? "missing/out.csv" : "out.csv");
            QVERIFY(s.ui->exportHistory({{"deviceId", 37}}, path));
            QVERIFY(s.ui->exportAlarmsCsv({{"deviceId", 37}}, s.dir.filePath("alarms.csv")));
            QVERIFY(s.ui->query("tasks", {}));
            QSignalSpy errors(s.ui.get(), &ConsoleBridge::closeError);
            QSignalSpy closed(s.ui.get(), &ConsoleBridge::closed);
            s.ui->requestExit();
            s.ui->requestExit();
            QVERIFY(!s.ui->exportHistory({}, s.dir.filePath("late.csv")));
            QTRY_VERIFY(s.fake.events().contains("health-"));
            QCOMPARE(s.fake.exports.load(), 0);
            s.fake.resumeRead.release();
            QTRY_VERIFY(s.closed);
            QCOMPARE(closed.size(), 1);
            const auto events = s.fake.events();
            QVERIFY(events.indexOf("export") > events.indexOf("health-"));
            QVERIFY(events.indexOf("readDone") < events.indexOf("~extension"));
            QVERIFY(!events.contains("tasks"));
            QCOMPARE(s.fake.exports.load(), 1);
            QCOMPARE(errors.size(), fail ? 1 : 0);
            if (fail) {
                QVERIFY(errors.first().first().toString().contains("exportHistory"));
            } else {
                QFile file(path);
                QVERIFY(file.open(QIODevice::ReadOnly));
                QCOMPARE(file.readAll(), "device_id\n37\n");
            }
            QFile alarms(s.dir.filePath("alarms.csv"));
            QVERIFY(alarms.open(QIODevice::ReadOnly));
            QVERIFY(alarms.readAll().contains(",18446744073709551615,37,"));
        }
    }

    void idleReaderWaitsForDetach()
    {
        Session s;
        s.fake.deferDetach = true;
        s.fake.withExtension = true;
        s.begin();
        QTRY_COMPARE(s.result("alarms")["state"], "Ready");
        auto *reader = s.fake.queryThread;
        QVERIFY(reader && reader->isRunning());
        connect(reader, &QThread::finished, s.ui.get(), [&] {
            s.fake.note("queryExit", true);
        }, Qt::DirectConnection);
        s.ui->requestExit();
        QTRY_VERIFY(s.fake.detachEntered.available());
        QTest::qWait(100);
        QVERIFY(reader->isRunning());
        QVERIFY(!s.fake.events().contains("queryExit"));
        s.fake.resumeDetach.release();
        QTRY_VERIFY(s.closed);
        const auto trace = s.fake.events();
        QCOMPARE(trace.mid(trace.indexOf("visual-")),
                 QStringList({"visual-", "command-", "health-", "queryExit", "~extension",
                              "controller.close", "~controller", "repo.close", "~repo"}));
    }

    void destructorWithoutEventLoop()
    {
        // No GUI event is dispatched between begin() and destruction.
        for (int scenario = 0; scenario < 3; ++scenario) {
            Session s;
            s.fake.slowRepository = scenario == 1;
            s.fake.throwOnCommandObserver = scenario == 2;
            {
                ConsoleBridge bridge(s.options, s.fake.factories());
                bridge.begin();
                if (s.fake.slowRepository) {
                    QVERIFY(s.fake.creatingRepository.tryAcquire(1, 3000));
                } else {
                    const auto expected = scenario == 2 ? "command+" : "health+";
                    QElapsedTimer deadline;
                    deadline.start();
                    while (!s.fake.events().contains(expected) && deadline.elapsed() < 3000) {
                        QThread::msleep(2);
                    }
                    QVERIFY(s.fake.events().contains(expected));
                }
            }
            const auto trace = s.fake.events();
            QCOMPARE(trace.last(), "~repo");
            QCOMPARE(trace.count("repo.close"), 1);
            if (scenario != 1) {
                QCOMPARE(trace.mid(trace.indexOf("visual-")),
                         QStringList({"visual-", "command-", "health-", "controller.close",
                                      "~controller", "repo.close", "~repo"}));
                QVERIFY(!s.fake.visual && !s.fake.command && !s.fake.health);
            }
            QVERIFY(!s.fake.wrongThread);
        }
    }

    void explicitListeningOnly()
    {
        using State = SimulatorProcessState;
        for (const auto state : {State::Stopped, State::RunningVerified,
                                 State::LinkLostUnverified, State::CrashedExited}) {
            Session s;
            s.fake.initial.simulator_state = state;
            s.fake.initial.can_recover_simulator = state == State::CrashedExited;
            s.fake.startResult = state != State::CrashedExited;
            s.fake.recoverResult = true;
            s.fake.stoppedSinceSnapshot = state == State::RunningVerified;
            if (state != State::Stopped) {
                QVERIFY(QDir().mkpath(s.options.directory));
                QVERIFY(QFile::copy(ConfigResolver::packagedPath(QCoreApplication::applicationDirPath()),
                                    s.options.runtimeConfig()));
                s.options.config = "unused-default";
            }
            s.begin();
            QTRY_VERIFY(s.initialized);
            QVERIFY(s.ui->ready());
            QVERIFY(s.ui->health()["canStart"].toBool());
            QCOMPARE(s.fake.starts.load(), 0);
            QCOMPARE(s.fake.newBatches.load(), 0);
            QVERIFY(!s.ui->recoverSimulator());
            QCOMPARE(s.fake.recoveries.load(), 0);
            QVERIFY(s.ui->startSimulator());
            QVERIFY(!s.ui->startSimulator());
            QTRY_VERIFY(!s.ui->busy());
            QVERIFY(!s.ui->health()["canStart"].toBool());
            QVERIFY(!s.ui->startSimulator());
            QCOMPARE(s.fake.starts.load(), 1);
            QCOMPARE(s.fake.newBatches.load(), state == State::Stopped || s.fake.stoppedSinceSnapshot ? 1 : 0);
            if (state == State::CrashedExited) {
                QVERIFY(s.ui->health()["canRecover"].toBool());
                QVERIFY(s.ui->recoverSimulator());
                QTRY_VERIFY(!s.ui->busy());
                QCOMPARE(s.fake.recoveries.load(), 1);
                QVERIFY(s.ui->message().contains("已请求恢复"));
            }
        }
        Session automated;
        automated.options.autoStart = true;
        automated.begin();
        QTRY_VERIFY(automated.initialized);
        QCOMPARE(automated.fake.starts.load(), 1);
        QVERIFY(!automated.ui->startSimulator());
        Session probe;
        probe.options.autoStart = probe.options.selfTest = true;
        probe.begin();
        QTRY_VERIFY(probe.initialized);
        QCOMPARE(probe.fake.starts.load(), 0);
        QVERIFY(probe.ui->startSimulator());
        QTRY_COMPARE(probe.fake.starts.load(), 1);
    }

    void degradedStartupMatrix()
    {
        using State = SimulatorProcessState;
        for (const auto state : {State::Stopped, State::RunningVerified,
                                 State::LinkLostUnverified, State::CrashedExited}) {
            for (bool autoStart : {false, true}) {
                Session s;
                s.options.autoStart = autoStart;
                auto &h = s.fake.initial;
                h.simulator_state = state;
                h.active_batch_id = {1};
                h.storage_degraded = h.ctrl_handshake_ready = true;
                h.can_recover_simulator = h.can_dispatch_command = true;
                h.status_summary = "restore degraded";
                QVERIFY(QDir().mkpath(s.options.directory));
                QVERIFY(QFile::copy(ConfigResolver::packagedPath(QCoreApplication::applicationDirPath()),
                                    s.options.runtimeConfig()));
                s.begin();
                QTRY_VERIFY(s.initialized);
                QVERIFY(!s.ui->ready());
                QVERIFY(s.ui->message().contains("restore degraded"));
                QTRY_COMPARE(s.ui->rules()->rowCount(), 1);
                QVERIFY(!s.ui->startSimulator());
                QVERIFY(!s.ui->recoverSimulator());
                QVERIFY(!s.ui->health()["canStop"].toBool());
                QVERIFY(!s.ui->stopSimulator());
                QVERIFY(!s.ui->setSpeed(1000));
                QVERIFY(!s.ui->acknowledge(batchHex({2}), "1"));
                QVERIFY(!s.ui->updateRule("1", 0, {{"severity", 2}}));
                QVERIFY(!s.ui->exportHistory({}, s.dir.filePath("forbidden.csv")));
                QVERIFY(!s.ui->exportAlarmsCsv({}, s.dir.filePath("forbidden.csv")));
                QVERIFY(s.ui->query("history", {}));
                QTRY_COMPARE(s.result("history")["state"], "Ready");
                s.fake.mode = FakeState::Failure;
                QVERIFY(s.ui->query("history", {}));
                QTRY_COMPARE(s.result("history")["state"], "Error");
                QVERIFY(s.result("history")["error"].toString().contains("complete detail"));
                s.finish();
                QCOMPARE(s.fake.starts + s.fake.recoveries + s.fake.stops + s.fake.dispatches
                         + s.fake.edits + s.fake.acks + s.fake.exports, 0);
            }
        }
    }

    void runtimeDegradationDoesNotDisconnect()
    {
        Session s;
        s.fake.initial.active_batch_id = {1};
        s.begin();
        QTRY_VERIFY(s.initialized);
        auto h = s.fake.initial;
        h.storage_degraded = true;
        s.fake.health(h);
        // GUI still has a writable snapshot. The worker must check again.
        QVERIFY(s.ui->acknowledge(batchHex({2}), "42"));
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.acks.load(), 0);
        QVERIFY(s.ui->message().contains("存储降级"));
        DeviceVisualState v;
        v.run_batch_id = {1};
        v.sample.device_id = v.sample.sample_seq = 1;
        v.offline = v.data_stale = false;
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->online(), 1);
        QVERIFY(!s.fake.events().contains("visual-"));
    }

    void stopDuringRuntimeDegradation()
    {
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->startSimulator());
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.starts.load(), 1);
        auto h = s.fake.initial;
        h.active_batch_id = {1};
        h.simulator_state = SimulatorProcessState::RunningVerified;
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        s.fake.health(h);
        QTRY_VERIFY(s.ui->snapshot().ctrl_handshake_ready);
        h.storage_degraded = true;
        s.fake.health(h);
        QTRY_VERIFY(s.ui->snapshot().storage_degraded);
        QVERIFY(s.ui->health()["canStop"].toBool());
        QVERIFY(!s.ui->setSpeed(1000));
        QVERIFY(!s.ui->acknowledge(batchHex({1}), "42"));
        QVERIFY(!s.ui->updateRule("1", 0, {{"severity", 2}}));
        h.ctrl_handshake_ready = false;
        s.fake.health(h);
        QTRY_VERIFY(!s.ui->health()["canStop"].toBool());
        QVERIFY(!s.ui->stopSimulator());
        h.ctrl_handshake_ready = true;
        s.fake.health(h);
        QTRY_VERIFY(s.ui->health()["canStop"].toBool());
        QVERIFY(s.ui->stopSimulator());
        QTRY_VERIFY(s.ui->stopping());
        QCOMPARE(s.fake.stops.load(), 1);
        h.simulator_state = SimulatorProcessState::Stopped;
        s.fake.health(h);
        QTRY_VERIFY(!s.ui->busy());
        QVERIFY(!s.ui->health()["canStop"].toBool());
        QVERIFY(!s.ui->stopSimulator());
        QCOMPARE(s.fake.dispatches + s.fake.acks + s.fake.edits, 0);
    }

    void rulesInitializedByStart_data()
    {
        QTest::addColumn<bool>("startResult");
        QTest::addColumn<bool>("failRead");
        QTest::newRow("true-slow") << true << false;
        QTest::newRow("false-slow") << false << false;
        QTest::newRow("true-retry") << true << true;
        QTest::newRow("false-retry") << false << true;
    }

    void rulesInitializedByStart()
    {
        QFETCH(bool, startResult);
        QFETCH(bool, failRead);
        Session s;
        s.fake.seedOverrideOnStart = true;
        s.fake.startResult = startResult;
        s.begin();
        QTRY_COMPARE(s.ui->rules()->rowCount(), 1);
        QCOMPARE(s.ui->rules()->effective("1", 37)["threshold"], "26500");
        const auto old = s.result("rules")["generation"];
        s.fake.holdRules = !failRead;
        s.fake.failRules = failRead;
        QVERIFY(s.ui->startSimulator());
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.storedRule(37).threshold_value, 23000);
        if (failRead) {
            QTRY_COMPARE(s.result("rules")["state"], "Error");
        } else {
            QTRY_VERIFY(s.fake.readEntered.available());
            QCOMPARE(s.result("rules")["state"], "Loading");
        }
        QVERIFY(s.ui->ruleEditLocked());
        QVERIFY(!s.ui->updateRule("1", 37, {{"severity", 2}}));
        QCOMPARE(s.fake.edits.load(), 0);
        const auto serial = s.result("rules")["generation"];
        QVERIFY(serial != old);
        if (failRead) {
            QVERIFY(!s.ui->query("rules", {}));
            s.fake.failRules = false;
            QVERIFY(s.ui->retryRulesReload());
            QVERIFY(s.result("rules")["generation"] != serial);
        } else {
            QVERIFY(s.ui->query("rules", {}));
            QCOMPARE(s.result("rules")["generation"], serial);
            s.fake.resumeRead.release();
        }
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        QCOMPARE(s.result("rules")["state"], "Ready");
        QCOMPARE(s.ui->rules()->effective("1", 37)["threshold"], "23000");
        QVERIFY(s.ui->updateRule("1", 37, {{"severity", 2}}));
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        const auto saved = s.fake.storedRule(37);
        QCOMPARE(saved.threshold_value, 23000);
        QCOMPARE(saved.severity, AlarmSeverity::Critical);
        QCOMPARE(s.fake.starts.load(), 1);
    }

    void authoritativeRuleReads()
    {
        Session s;
        s.begin();
        QTRY_COMPARE(s.ui->rules()->rowCount(), 1);
        QVERIFY(s.ui->updateRule("1", 0, {{"threshold", "24600"}, {"durationMs", 6000}}));
        QVERIFY(s.ui->ruleEditLocked());
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        QCOMPARE(s.fake.storedRule(0).threshold_value, 24600);
        QCOMPARE(s.fake.storedRule(0).rule_version, 2u);

        s.fake.holdRules = true;
        QVERIFY(s.ui->query("rules", {}));
        QTRY_VERIFY(s.fake.readEntered.available());
        QVERIFY(s.fake.readEntered.tryAcquire());
        s.fake.holdRules = true;
        QVERIFY(s.ui->updateRule("1", 37, {{"threshold", "23000"}}));
        QTRY_VERIFY(!s.ui->busy());
        QVERIFY(s.ui->ruleEditLocked());
        const auto serial = s.result("rules")["generation"];
        QVERIFY(s.ui->query("rules", {}));
        s.fake.resumeRead.release(); // old pre-commit fleet-only snapshot
        QTRY_VERIFY(s.fake.readEntered.available());
        QCOMPARE(s.result("rules")["generation"], serial);
        QCOMPARE(s.result("rules")["state"], "Loading");
        QVERIFY(s.ui->ruleEditLocked());
        QVERIFY(!s.ui->updateRule("1", 37, {{"severity", 2}}));
        QVERIFY(s.ui->query("rules", {}));
        QCOMPARE(s.result("rules")["generation"], serial);
        QCOMPARE(s.fake.edits.load(), 2);
        QCOMPARE(s.fake.storedRule(37).rule_version, 3u);
        s.fake.resumeRead.release();
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        QCOMPARE(s.ui->rules()->effective("1", 37)["threshold"], "23000");

        QVERIFY(s.ui->updateRule("1", 37, {{"severity", 2}}));
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        const auto saved = s.fake.storedRule(37);
        QCOMPARE(saved.threshold_value, 23000);
        QCOMPARE(saved.duration_ms, 6000u);
        QCOMPARE(saved.severity, AlarmSeverity::Critical);
        QCOMPARE(saved.rule_version, 4u);
        QCOMPARE(s.fake.storedRule(0).threshold_value, 24600);
    }

    void failedRuleReadRequiresRetry()
    {
        Session s;
        s.begin();
        QTRY_COMPARE(s.ui->rules()->rowCount(), 1);
        s.fake.failRules = true;
        QVERIFY(s.ui->updateRule("1", 37, {{"threshold", "23000"}}));
        QTRY_VERIFY(s.ui->canRetryRulesReload());
        QCOMPARE(s.result("rules")["state"], "Error");
        QVERIFY(s.ui->message().contains("rule readback failed"));
        QVERIFY(!s.ui->updateRule("1", 37, {{"severity", 2}}));
        QVERIFY(!s.ui->query("rules", {}));
        s.fake.failRules = false;
        s.fake.omitOverrides = true;
        QVERIFY(s.ui->retryRulesReload());
        QVERIFY(!s.ui->retryRulesReload());
        QTRY_VERIFY(s.ui->canRetryRulesReload());
        QVERIFY(s.ui->ruleEditLocked());
        QVERIFY(s.result("rules")["error"].toString().contains("目标规则"));
        s.fake.omitOverrides = false;
        QVERIFY(s.ui->retryRulesReload());
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        QCOMPARE(s.result("rules")["state"], "Ready");
        QCOMPARE(s.ui->rules()->effective("1", 37)["threshold"], "23000");
        QCOMPARE(s.fake.edits.load(), 1);
    }

    void receiptsAcrossBatches()
    {
        const BatchId a {1}, b {2};
        for (int order = 0; order < 3; ++order) {
            Session s;
            s.fake.initial.active_batch_id = order == 2 ? b : a;
            s.begin();
            QTRY_VERIFY(s.initialized);
            CommandDispatchRecord pending;
            pending.run_batch_id = a;
            pending.request_id = 7;
            pending.request.cmd_id = 1;
            pending.lifecycle = CommandLifecycle::SentPending;
            pending.archive_status = ArchiveStatus::Committed;
            auto terminal = pending;
            terminal.lifecycle = CommandLifecycle::UnknownStopped;
            terminal.archive_status = ArchiveStatus::Failed;
            auto next = pending;
            next.run_batch_id = b;
            auto health = s.fake.initial;
            health.active_batch_id = b;
            if (order == 0) {
                s.fake.command(pending);
                QTRY_COMPARE(s.ui->commands()->rowCount(), 1);
                s.fake.health(health);
                QTRY_COMPARE(s.ui->snapshot().active_batch_id, b);
                s.fake.command(terminal);
            } else if (order == 1) {
                // No GUI event is processed between these two callbacks.
                s.fake.command(terminal);
                s.fake.health(health);
            } else {
                s.fake.command(next);
                QTRY_COMPARE(s.ui->commands()->rowCount(), 1);
                s.fake.command(terminal);
            }
            s.fake.command(pending);
            s.fake.command(next);
            QTRY_COMPARE(s.ui->commands()->rowCount(), 2);
            const auto old = s.ui->commands()->get(order == 2 ? 1 : 0);
            const auto live = s.ui->commands()->get(order == 2 ? 0 : 1);
            QCOMPARE(old.value("batchId"), batchHex(a));
            QCOMPARE(live.value("batchId"), batchHex(b));
            QCOMPARE(old.value("cmdId"), "1");
            QCOMPARE(live.value("cmdId"), "1");
            QCOMPARE(old.value("lifecycle"), int(CommandLifecycle::UnknownStopped));
            QCOMPARE(old.value("archiveStatus"), int(ArchiveStatus::Failed));
            QCOMPARE(live.value("lifecycle"), int(CommandLifecycle::SentPending));
            QCOMPARE(live.value("archiveStatus"), int(ArchiveStatus::Committed));
        }
    }

    void historicalAcknowledgements()
    {
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        const BatchId a {0xab}, b {0xbc};
        const auto event = QString::number(UINT64_MAX);
        QVERIFY(s.ui->acknowledge(batchHex(a).toUpper(), event));
        QTRY_VERIFY(!s.ui->busy());
        auto h = s.fake.initial;
        h.active_batch_id = b;
        s.fake.health(h);
        QTRY_COMPARE(s.ui->snapshot().active_batch_id, b);
        for (const auto &target : {a, b}) {
            QVERIFY(s.ui->acknowledge(batchHex(target), event));
            QTRY_VERIFY(!s.ui->busy());
        }
        const auto &received = s.fake.acknowledgements;
        QCOMPARE(received.size(), 3u);
        QCOMPARE(received.at(0).first, a);
        QCOMPARE(received.at(1).first, a);
        QCOMPARE(received.at(2).first, b);
        for (const auto &item : received) {
            QCOMPARE(item.second, UINT64_MAX);
        }
        for (const QString &bad : QStringList{"", "0", "+1", "-1", " 1", "1 ", "１", "1.0",
                                               "18446744073709551616"}) {
            QVERIFY(!s.ui->acknowledge(batchHex(a), bad));
            QVERIFY(s.ui->message().contains("无效"));
        }
        const auto path = s.dir.filePath("invalid.csv");
        for (const QString &bad : QStringList{QString(), " ", "g" + QString(31, '1'), QString(32, '0'),
                                              QString(31, '1'), QString(33, 'a'),
                                              "Ａ" + QString(31, '1')}) {
            const QVariantMap filter {{"batchId", bad}};
            QVERIFY(!s.ui->acknowledge(bad, "1"));
            QVERIFY(!s.ui->query("alarms", filter));
            QVERIFY(!s.ui->query("history", filter));
            QVERIFY(!s.ui->exportHistory(filter, path));
            QVERIFY(!s.ui->exportAlarmsCsv(filter, path));
            for (const auto *key : {"alarms", "history", "exportHistory", "exportAlarmsCsv"}) {
                QCOMPARE(s.result(key)["state"], "Error");
                QVERIFY(s.result(key)["error"].toString().contains("batchId"));
            }
        }
        QVERIFY(!s.ui->acknowledge({}, "1"));
        QVERIFY(!QFile::exists(path));
        QCOMPARE(s.fake.acks.load(), 3);
        QVERIFY(s.ui->query("alarms", {}));
        QTRY_COMPARE(s.result("alarms")["state"], "Ready");
        QVERIFY(!s.fake.lastAlarms.filter_batch);
        QVERIFY(s.ui->query("history", {}));
        QTRY_COMPARE(s.result("history")["state"], "Ready");
        QVERIFY(!s.fake.lastHistory.filter_batch);
        const auto history = s.dir.filePath("all-history.csv");
        const auto alarms = s.dir.filePath("all-alarms.csv");
        QVERIFY(s.ui->exportHistory({}, history));
        QVERIFY(s.ui->exportAlarmsCsv({}, alarms));
        QTRY_COMPARE(s.result("exportHistory")["state"], "Ready");
        QTRY_COMPARE(s.result("exportAlarmsCsv")["state"], "Ready");
        QVERIFY(!s.fake.lastHistory.filter_batch && !s.fake.lastAlarms.filter_batch);
        QVERIFY(QFile::exists(history) && QFile::exists(alarms));
        QVERIFY(!QFile::exists(path));
    }

    void invalidAlarmFilterStaysInvalid()
    {
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        const QVariantMap valid {{"batchId", batchHex({0xaa}).toUpper()}, {"deviceId", 37}};
        QVERIFY(s.ui->query("alarms", valid));
        QTRY_COMPARE(s.ui->alarms()->rowCount(), 1);
        QCOMPARE(s.ui->alarms()->get(0)["deviceId"], 37);
        s.fake.holdAlarms = true;
        QVERIFY(s.ui->query("alarms", valid));
        QTRY_VERIFY(s.fake.readEntered.available());
        const int reads = s.fake.alarmReads;
        QVERIFY(!s.ui->query("alarms", {{"severity", 3}}));
        QVERIFY(!s.ui->query("alarms", {{"fromUtcMs", "2"}, {"toUtcMs", "1"}}));
        QVERIFY(!s.ui->query("alarms", {{"batchId", "g" + QString(31, '1')}}));
        QCOMPARE(s.ui->alarms()->rowCount(), 0);
        const auto invalid = s.result("alarms");
        QCOMPARE(invalid.value("state"), "Error");
        s.fake.resumeRead.release();
        QTest::qWait(3200);
        QCOMPARE(s.result("alarms"), invalid);
        QCOMPARE(s.fake.alarmReads.load(), reads);
        QCOMPARE(s.ui->alarms()->rowCount(), 0);
        QVERIFY(s.ui->query("alarms", valid));
        QTRY_COMPARE(s.result("alarms")["state"], "Ready");
        QVERIFY(s.ui->acknowledge(batchHex({0xaa}), "2"));
        QTRY_VERIFY(s.fake.alarmReads >= reads + 2);
    }

    void csvCommitFailure()
    {
#ifdef Q_OS_WIN
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        QFile previous(s.dir.filePath("locked.csv"));
        QVERIFY(previous.open(QIODevice::WriteOnly));
        previous.write("original");
        previous.close();
        // Permit reads and writes but refuse the final atomic replacement.
        const auto name = previous.fileName().toStdWString();
        HANDLE handle = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(handle != INVALID_HANDLE_VALUE);
        const auto release = qScopeGuard([handle] { CloseHandle(handle); });
        QVERIFY(s.ui->exportAlarmsCsv({}, previous.fileName()));
        QTRY_COMPARE(s.result("exportAlarmsCsv")["state"], "Error");
        QVERIFY(s.result("exportAlarmsCsv")["error"].toString().contains("提交失败"));
        QVERIFY(previous.open(QIODevice::ReadOnly));
        QCOMPARE(previous.readAll(), "original");
#endif
    }

    void priorityAndPageClose()
    {
        Session s;
        s.fake.withExtension = true;
        s.fake.initial.active_batch_id = {1};
        s.fake.reportJson = FakeState::validReport({1});
        s.fake.reportDelay = 300;
        s.fake.holdHistory = true;
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->query("history", {}));
        QTRY_VERIFY(s.fake.readEntered.available());
        s.ui->setExtensionVisible(true);
        QTRY_COMPARE(s.result("extension")["state"], "Loading");
        QVERIFY(s.ui->query("tasks", {}));
        s.fake.resumeRead.release();
        QTRY_COMPARE(s.fake.reports.load(), 1);
        s.ui->setExtensionVisible(false);
        QTRY_COMPARE(s.result("tasks")["state"], "Ready");
        QTest::qWait(350);
        QCOMPARE(s.result("extension")["state"], "Disabled");
        const auto trace = s.fake.events();
        QVERIFY(trace.indexOf("tasks") >= 0);
        QVERIFY(trace.indexOf("tasks") < trace.indexOf("report"));
    }

    void timerAndBadgeRefresh()
    {
        Session s;
        s.fake.initial.active_batch_id = {1};
        s.begin();
        QTRY_VERIFY(s.initialized);
        QTRY_VERIFY(s.fake.alarmReads > 0);
        const int before = s.fake.alarmReads;
        DeviceVisualState v;
        v.run_batch_id = {1};
        v.offline = v.data_stale = false;
        v.unacknowledged_count = 1;
        QSignalSpy changed(s.ui->devices(), &QAbstractItemModel::dataChanged);
        QTimer sender;
        connect(&sender, &QTimer::timeout, this, [&] {
            ++v.sample.sample_seq;
            for (v.sample.device_id = 1; v.sample.device_id <= 100; ++v.sample.device_id) {
                s.fake.visual(v);
            }
        });
        sender.setTimerType(Qt::PreciseTimer);
        sender.start(50);
        QTest::qWait(1000);
        sender.stop();
        QCOMPARE(s.ui->online(), 100);
        QVERIFY(changed.size() >= 1 && changed.size() <= 10);
        QVERIFY(s.fake.alarmReads > before);
        s.ui->selectDevice(37);
        QVERIFY(s.ui->curve()->rowCount() > changed.size());
    }

    void noTrayKeepsWindow()
    {
        Session s;
        s.begin();
        QWindow window;
        TrayLifecycle tray(window, *s.ui, true);
        window.show();
        QTRY_VERIFY(window.isVisible());
        QVERIFY(!tray.available());
        window.close();
        QVERIFY(window.isVisible());
        QVERIFY(!s.ui->closing());
        s.finish();
        QVERIFY(!window.isVisible());
    }

    void queryStatesAndGenerations()
    {
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        for (const auto mode : {FakeState::Data, FakeState::Empty, FakeState::Failure}) {
            s.fake.mode = mode;
            for (QString name : {"history", "tasks", "rules", "commands", "statistics", "alarms"}) {
                QVERIFY(s.ui->query(name, {}));
                QCOMPARE(s.result(name)["state"], "Loading");
                if (mode == FakeState::Failure) {
                    QTRY_COMPARE(s.result(name)["state"], "Error");
                    QCOMPARE(s.result(name)["error"], "read failure / complete detail");
                    continue;
                }
                QTRY_COMPARE(s.result(name)["state"], "Ready");
                QCOMPARE(s.result(name)["empty"], mode == FakeState::Empty);
                if (name == "statistics") {
                    const auto stats = s.result(name)["details"].toMap();
                    for (const auto *key : {"utilization", "completion"}) {
                        const auto ratio = stats.value(key).toMap();
                        QCOMPARE(ratio.value("calculable"), mode != FakeState::Empty);
                        QCOMPARE(ratio.value("display"), mode == FakeState::Empty ? "—" : "0.0%");
                    }
                    if (mode == FakeState::Data) {
                        QCOMPARE(stats.value("consumedMg"), "18446744073709551615");
                    }
                }
            }
        }
        QCOMPARE(s.fake.lastHistory.to_utc_ms - s.fake.lastHistory.from_utc_ms, 10000u);
        s.fake.mode = FakeState::Data;
        s.fake.holdHistory = true;
        QVERIFY(s.ui->query("history", {{"deviceId", 1}}));
        QTRY_VERIFY(s.fake.readEntered.available());
        QVERIFY(s.ui->query("history", {{"deviceId", 37}}));
        s.fake.resumeRead.release();
        QTRY_COMPARE(s.result("history")["state"], "Ready");
        QCOMPARE(s.result("history")["rows"].toList().first().toMap()["deviceId"], 37);
        QVERIFY(!s.ui->query("history", {{"fromUtcMs", "10"}, {"toUtcMs", "9"}}));
        QCOMPARE(s.result("history")["state"], "Error");
        s.finish();
        QVERIFY(!s.fake.wrongThread);
    }

    void protectedExports()
    {
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        const auto db = s.options.databasePath();
        const QStringList paths {db, db + "-wal", db + "-shm", db + "-journal",
                                 s.options.runtimeConfig(), s.options.processMarker()};
        const QVariantMap filter {{"deviceId", 37}, {"severity", 2}, {"batchId", batchHex({1})},
                                  {"fromUtcMs", "10"}, {"toUtcMs", "20"}};
        for (const auto &path : paths) {
            QFile protectedFile(path);
            QVERIFY(protectedFile.open(QIODevice::WriteOnly));
            protectedFile.write("untouched");
            protectedFile.close();
            const auto alias = s.options.directory + "/../data/" + QFileInfo(path).fileName().toUpper();
            QVERIFY(s.ui->exportAlarmsCsv(filter, alias));
            QTRY_COMPARE(s.result("exportAlarmsCsv")["state"], "Error");
            QVERIFY(s.ui->exportHistory(filter, path));
            QTRY_COMPARE(s.result("exportHistory")["state"], "Error");
            QVERIFY(protectedFile.open(QIODevice::ReadOnly));
            QCOMPARE(protectedFile.readAll(), "untouched");
        }
        QCOMPARE(s.fake.exports.load(), 0);
        const auto csv = s.dir.filePath("告警.csv");
        QVERIFY(s.ui->query("alarms", filter));
        QTRY_COMPARE(s.result("alarms")["state"], "Ready");
        QVERIFY(s.ui->exportAlarmsCsv(filter, csv));
        QTRY_COMPARE(s.result("exportAlarmsCsv")["state"], "Ready");
        QCOMPARE(s.fake.lastAlarms.run_batch_id, BatchId{1});
        QCOMPARE(s.fake.lastAlarms.from_utc_ms, 10u);
        QCOMPARE(s.fake.lastAlarms.to_utc_ms, 20u);
        QVERIFY(s.fake.lastAlarms.filter_severity && s.fake.lastAlarms.filter_batch);
        QFile file(csv);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readLine().startsWith("batch_id,event_id"));
        QVERIFY(file.readLine().contains(",18446744073709551615,37,0,0,2,"));
        QVERIFY(file.atEnd());
        QVERIFY(s.ui->exportAlarmsCsv(filter, s.dir.filePath("missing/fail.csv")));
        QTRY_COMPARE(s.result("exportAlarmsCsv")["state"], "Error");
        QVERIFY(s.ui->exportHistory(filter, s.dir.filePath("history.csv")));
        QTRY_COMPARE(s.result("exportHistory")["state"], "Ready");
        QCOMPARE(s.fake.lastHistory.device_id, 37u);
        s.fake.mode = FakeState::Failure;
        QVERIFY(s.ui->exportHistory(filter, s.dir.filePath("fail.csv")));
        QTRY_COMPARE(s.result("exportHistory")["state"], "Error");
    }

    void extensionReports()
    {
        for (int scenario = 0; scenario < 6; ++scenario) {
            Session s;
            s.fake.withExtension = scenario != 0;
            auto &h = s.fake.initial;
            h.active_batch_id = {1};
            if (scenario == 2) {
                s.fake.reportJson = "{not-json";
            } else if (scenario == 3) {
                s.fake.reportJson = FakeState::validReport({1}).replace("version\":1", "version\":2");
            } else if (scenario == 4) {
                s.fake.mode = FakeState::Failure;
            } else if (scenario == 5) {
                s.fake.reportJson = FakeState::validReport({1});
            }
            s.begin();
            s.ui->setExtensionVisible(true);
            QTRY_VERIFY(s.initialized);
            if (!scenario) {
                QCOMPARE(s.result("extension")["state"], "Disabled");
                QCOMPARE(s.fake.reports.load(), 0);
            } else if (scenario < 5) {
                QTRY_COMPARE(s.result("extension")["state"], "Error");
                QVERIFY(s.result("extension")["error"].toString().contains("扩展不可用"));
            } else {
                QTRY_COMPARE(s.result("extension")["state"], "Ready");
                const auto report = s.result("extension")["details"].toMap();
                QCOMPARE(report.value("unknownDevices").toList().size(), 98);
                QCOMPARE(report.value("window").toMap()["sample_count"].typeId(), QMetaType::QString);
                QCOMPARE(report.value("generated_utc_ms"), "18446744073709551615");
                QVERIFY(s.fake.lastReport.filter_batch);
                QCOMPARE(s.fake.lastReport.run_batch_id, h.active_batch_id);
                QCOMPARE(s.fake.lastReport.to_utc_ms - s.fake.lastReport.from_utc_ms, 10000u);
                s.ui->setExtensionVisible(false);
                QCOMPARE(s.result("extension")["state"], "Disabled");
            }
            QVERIFY(s.ui->ready());
        }
    }

    void extensionThrottle()
    {
        Session s;
        s.fake.withExtension = true;
        s.fake.reportDelay = 1600;
        s.fake.reportJson = FakeState::validReport({1});
        s.begin();
        s.ui->setExtensionVisible(true);
        QTRY_VERIFY(s.initialized);
        QTest::qWait(250);
        QCOMPARE(s.fake.reports.load(), 0);
        auto h = s.fake.initial;
        h.active_batch_id = {1};
        s.fake.health(h);
        QTRY_COMPARE(s.fake.reports.load(), 1);
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        QTest::qWait(2200);
        QCOMPARE(s.fake.reports.load(), 1);
        h.active_batch_id = {2};
        s.fake.health(h);
        QTRY_COMPARE(s.result("extension")["state"], "Disabled");
        s.finish();
        QVERIFY(!s.fake.wrongThread);
    }

    void shutdownOrder()
    {
        Session s;
        s.fake.withExtension = true;
        s.fake.holdExport = s.fake.deferDetach = s.fake.slowClose = true;
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->exportHistory({}, s.dir.filePath("busy.csv")));
        QTRY_VERIFY(s.fake.readEntered.available());
        QVERIFY(s.ui->query("tasks", {}));
        int ticks = 0;
        QTimer heartbeat;
        connect(&heartbeat, &QTimer::timeout, this, [&] { ++ticks; });
        heartbeat.start(10);
        QSignalSpy done(s.ui.get(), &ConsoleBridge::closed);
        // Start a real delivery before closing. The fake detach waits for
        // that delivery and the query is held independently of either one.
        QSemaphore delivering;
        std::unique_ptr<QThread> delivery(QThread::create([&s, &delivering] {
            const auto callback = s.fake.visual;
            delivering.release();
            s.fake.detachEntered.tryAcquire(1, 3000);
            DeviceVisualState v;
            v.run_batch_id = {1};
            v.sample.device_id = 37;
            callback(v);
            s.fake.resumeDetach.release();
        }));
        delivery->start();
        QTRY_VERIFY(delivering.available());
        s.ui->requestExit();
        s.ui->requestExit();
        QVERIFY(!s.ui->query("rules", {}));
        QVERIFY(!s.ui->startSimulator());
        QTRY_VERIFY(s.fake.events().contains("health-"));
        QTRY_VERIFY(delivery->isFinished());
        QVERIFY(!s.fake.events().contains("~extension"));
        s.fake.resumeRead.release();
        QTRY_VERIFY(s.fake.events().contains("repo.close"));
        ticks = 0;
        QTRY_VERIFY(s.closed);
        QVERIFY(ticks >= 5);
        QCOMPARE(done.size(), 1);
        QCOMPARE(s.fake.stops.load(), 0);
        QCOMPARE(s.ui->devices()->rowCount(), 0);
        QVERIFY(!s.fake.events().contains("tasks"));
        const QStringList trace = s.fake.events();
        QCOMPARE(trace.mid(trace.indexOf("visual-")),
                 QStringList({"visual-", "command-", "health-", "readDone", "~extension",
                              "controller.close", "~controller", "repo.close", "~repo"}));
        QVERIFY(!s.fake.wrongThread);
    }

    void resumeGuard()
    {
        using State = SimulatorProcessState;
        for (int scenario = 0; scenario < 6; ++scenario) {
            Session s;
            s.options.autoStart = true;
            s.options.config = ConfigResolver::packagedPath(QCoreApplication::applicationDirPath());
            s.fake.initial.simulator_state = scenario == 3 ? State::CrashedExited
                : scenario == 4 ? State::LinkLostUnverified : State::RunningVerified;
            s.fake.initial.can_recover_simulator = scenario == 3;
            s.fake.startResult = false;
            QVERIFY(QDir().mkpath(s.options.directory));
            QFile runtime(s.options.runtimeConfig());
            if (scenario == 1) {
                QVERIFY(runtime.open(QIODevice::WriteOnly));
                runtime.write("{}");
                runtime.close();
            } else if (scenario >= 2) {
                QVERIFY(QFile::copy(s.options.config, runtime.fileName()));
                s.options.config = "does-not-exist";
                s.options.port = scenario == 2 ? 1024 : 18420;
            }
            s.begin();
            QTRY_VERIFY(s.initialized);
            QCOMPARE(s.fake.database, s.options.databasePath());
            if (scenario < 3) {
                QVERIFY(!s.ui->ready());
                QVERIFY(s.ui->message().contains("无法续接"));
                QVERIFY(!s.ui->startSimulator());
                QCOMPARE(runtime.exists(), scenario != 0);
                if (scenario == 1) {
                    QVERIFY(runtime.open(QIODevice::ReadOnly));
                    QCOMPARE(runtime.readAll(), "{}");
                }
            } else {
                QVERIFY(s.ui->ready());
                QCOMPARE(s.fake.startedPort, 18420u);
                if (scenario == 3) {
                    QVERIFY(s.ui->recoverSimulator());
                    QVERIFY(!s.ui->recoverSimulator());
                    QTRY_VERIFY(!s.ui->busy());
                    QCOMPARE(s.fake.recoveries.load(), 1);
                    QVERIFY(s.ui->message().contains("未恢复"));
                } else {
                    QVERIFY(!s.ui->recoverSimulator());
                }
            }
            s.finish();
            QCOMPARE(s.fake.starts.load(), scenario < 3 ? 0 : 1);
            QVERIFY(!s.fake.wrongThread);
        }
        Session locked;
        locked.options.autoStart = true;
        locked.fake.initial.storage_degraded = true;
        locked.fake.initial.status_summary = "instance locked";
        locked.begin();
        QTRY_VERIFY(locked.initialized);
        QVERIFY(!locked.ui->ready());
        QVERIFY(locked.ui->message().contains("instance locked"));
        QCOMPARE(locked.fake.starts.load(), 0);
    }

    void controlsAndAsyncStop()
    {
        Session s;
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->ready());
        QCOMPARE(s.fake.starts.load(), 0);
        QVERIFY(s.ui->startSimulator());
        QVERIFY(!s.ui->startSimulator());
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.starts.load(), 1);
        auto h = s.fake.initial;
        h.ctrl_handshake_ready = true;
        h.simulator_state = SimulatorProcessState::RunningVerified;
        s.fake.health(h);
        QTRY_VERIFY(s.ui->snapshot().ctrl_handshake_ready);
        QVERIFY(s.ui->stopSimulator());
        QTRY_VERIFY(s.ui->stopping());
        QCOMPARE(s.fake.stops.load(), 1);
        QVERIFY(s.ui->busy());
        QVERIFY(!s.ui->stopSimulator());
        h.simulator_state = SimulatorProcessState::Stopped;
        s.fake.health(h);
        QTRY_VERIFY(!s.ui->busy());
        QVERIFY(s.ui->message().contains("已确认"));
        s.finish();
        QCOMPARE(s.fake.stops.load(), 1);
        QVERIFY(!s.fake.wrongThread);
    }

    void commandGuards()
    {
        for (auto type : {CommandType::InjectFault, CommandType::ClearFault}) {
            for (auto bit : {FaultBit::HotendOverTemperature, FaultBit::HeaterFailure,
                             FaultBit::FilamentRunout, FaultBit::MotorStall}) {
                const auto command = makeCommand(type, 37, FaultCommandParams{bit});
                QVERIFY(verifyCommandParamDigest(command));
                QCOMPARE(command.target_scope, CommandScope::SingleDevice);
            }
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                     makeCommand(type, 37, FaultCommandParams{FaultBit::NozzleClog}));
        }
        const auto insert = makeCommand(CommandType::InsertJob, 1, InsertJobCommandParams{0, 2, 3, 4});
        CommandParams args;
        QVERIFY(decodeCommandParams(insert.cmd_type, insert.params, &args));
        QCOMPARE(std::get<InsertJobCommandParams>(args).job_id, 1u);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 makeCommand(CommandType::CancelJob, 1, CancelJobCommandParams{0}));
        const auto speed = makeCommand(CommandType::SetSpeedMultiplier, 0, SetSpeedCommandParams{1000});
        QCOMPARE(speed.target_scope, CommandScope::Fleet);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 makeCommand(CommandType::SetSpeedMultiplier, 1, SetSpeedCommandParams{100}));
        Session s;
        auto &h = s.fake.initial;
        h.active_batch_id = {1};
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        s.begin();
        QTRY_VERIFY(s.initialized);
        QTRY_COMPARE(s.ui->rules()->rowCount(), 1);
        DeviceVisualState v;
        v.run_batch_id = h.active_batch_id;
        v.offline = v.data_stale = false;
        v.sample.sample_seq = 1;
        v.sample.device_id = 37;
        v.sample.device_version = 11;
        v.sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
        v.sample.job_id = UINT64_MAX;
        s.fake.visual(v);
        QVERIFY(s.ui->cancelJob(37, "42"));
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.dispatches.load(), 0);
        QVERIFY(s.ui->message().contains("目标任务"));
        QVERIFY(s.ui->cancelJob(37, "18446744073709551615"));
        QVERIFY(!s.ui->setSpeed(100));
        QTRY_VERIFY(!s.ui->busy());
        QTRY_COMPARE(s.ui->commands()->get(1)["hasEvidence"], true);
        QCOMPARE(s.ui->commands()->get(1)["archiveStatus"], int(ArchiveStatus::Failed));
        QCOMPARE(s.ui->commands()->get(1)["evidence"].toMap()["deviceVersion"], 10);
        QCOMPARE(s.ui->devices()->get(0)["deviceVersion"], 11);
        QVERIFY(s.ui->updateRule("1", 37, {{"threshold", "23000"}}));
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.edits.load(), 1);
        const int before = s.fake.alarmReads;
        QVERIFY(s.ui->acknowledge(batchHex(h.active_batch_id), "123"));
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.acks.load(), 1);
        QTRY_VERIFY(s.fake.alarmReads > before);
        auto other = h;
        other.active_batch_id = {2};
        s.fake.health(other);
        QVERIFY(s.ui->setSpeed(1000));
        QTRY_VERIFY(!s.ui->busy());
        QVERIFY(s.ui->message().contains("批次"));
        QCOMPARE(s.fake.dispatches.load(), 1);
        s.finish();
        QVERIFY(!s.fake.wrongThread);
    }

    void batchAndFirstBeat()
    {
        Inbox inbox;
        FleetDeviceModel fleet;
        DeviceVisualState value;
        value.run_batch_id = {0xab, 1};
        value.sample.device_id = 37;
        value.offline = false;
        value.active_fault_mask = 8;
        value.unacknowledged_count = 2;
        inbox.post(value);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.rowCount(), 0);
        ConsoleHealthState health;
        health.active_batch_id = value.run_batch_id;
        inbox.post(health);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.rowCount(), 1);
        QCOMPARE(fleet.get(0)["batchId"], "ab010000000000000000000000000000");
        QCOMPARE(fleet.get(0)["connection"], "PendingFirstBeat");
        QCOMPARE(fleet.get(0)["hotend"].toMap()["valid"], false);
        QCOMPARE(fleet.get(0)["activeFaultMask"], 8);
        QCOMPARE(fleet.online(), 0);
        value.sample.sample_seq = 7;
        value.data_stale = false;
        inbox.post(value);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.online(), 1);
        value.data_stale = true;
        inbox.post(value);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.online(), 0);
        QCOMPARE(fleet.get(0)["connection"], "DataStale");
        fleet.curve.select(37);
        QCOMPARE(fleet.curve.rowCount(), 1);
        auto next = value;
        next.run_batch_id = {2};
        next.sample.sample_seq = 0;
        inbox.post(next);
        ConsoleHealthState nextHealth;
        nextHealth.active_batch_id = next.run_batch_id;
        inbox.post(nextHealth);
        inbox.post(value);
        inbox.post(health);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.get(0)["connection"], "PendingFirstBeat");
        QCOMPARE(fleet.curve.rowCount(), 0);
        next.data_stale = false;
        next.sample.sample_seq = 1;
        inbox.post(next);
        next.data_stale = true;
        inbox.post(next);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.get(0)["connection"], "DataStale");
    }

    void coalesceAndCurve()
    {
        Inbox inbox;
        FleetDeviceModel fleet;
        QSignalSpy changes(&fleet, &QAbstractItemModel::dataChanged);
        ConsoleHealthState health;
        health.active_batch_id = {1};
        inbox.post(health);
        DeviceVisualState value;
        value.run_batch_id = {1};
        value.offline = value.data_stale = false;
        auto &s = value.sample;
        s.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
        s.field_states.set(TelemetryFieldIndex::BedTemperature, FieldStatus::Invalid);
        s.field_states.set(TelemetryFieldIndex::HeaterPower, FieldStatus::Missing);
        s.job_id = UINT64_MAX;
        s.sample_seq = 9007199254740992ULL;
        fleet.curve.select(1);
        for (int tick = 0; tick < 10; ++tick) {
            for (int j = 0; j < 2; ++j) {
                ++s.sample_seq;
                for (s.device_id = 1; s.device_id <= 100; ++s.device_id) {
                    inbox.post(value);
                }
            }
            fleet.apply(inbox.take());
        }
        QCOMPARE(fleet.online(), 100);
        QCOMPARE(fleet.curve.rowCount(), 20);
        QCOMPARE(changes.size(), 9);
        s.device_id = 1;
        value.unacknowledged_count = 3;
        value.highest_unacknowledged = AlarmSeverity::Critical;
        inbox.post(value);
        QVERIFY(fleet.apply(inbox.take()));
        QCOMPARE(fleet.curve.rowCount(), 20);
        auto row = fleet.get(0);
        QCOMPARE(row["unacknowledgedCount"], 3);
        QCOMPARE(row["highestUnacknowledged"], 2);
        QCOMPARE(row["sampleSeq"].typeId(), QMetaType::QString);
        QCOMPARE(row["sampleSeq"], "9007199254741012");
        QCOMPARE(row["jobId"].toMap()["value"], "18446744073709551615");
        QCOMPARE(row["hotend"].toMap()["valid"], true);
        QCOMPARE(row["hotend"].toMap()["value"], 0);
        QCOMPARE(row["bed"].toMap()["valid"], false);
        QCOMPARE(row["heaterPower"].toMap()["value"], QString("—"));
        s.sample_seq += 2;
        inbox.post(value);
        fleet.apply(inbox.take());
        QCOMPARE(fleet.curve.get(20)["gapBefore"], true);
        for (int i = 0; i < 400; ++i) {
            ++s.sample_seq;
            inbox.post(value);
        }
        fleet.apply(inbox.take());
        QCOMPARE(fleet.curve.rowCount(), 360);
        QCOMPARE(fleet.curve.get(359)["sampleSeq"], QString::number(s.sample_seq));
    }

    void commandEvidenceAndRuleOverride()
    {
        CommandModel model;
        CommandDispatchRecord r;
        r.request_id = UINT64_MAX;
        r.run_batch_id = {1};
        model.merge(r);
        r.request.cmd_id = 78;
        r.lifecycle = CommandLifecycle::SentPending;
        r.archive_status = ArchiveStatus::Committed;
        auto terminal = r;
        terminal.lifecycle = CommandLifecycle::Concluded;
        terminal.has_evidence = true;
        terminal.exec_status = CommandExecStatus::Executed;
        terminal.evidence.exec_status = terminal.exec_status;
        terminal.evidence.cmd_id = terminal.request.cmd_id;
        terminal.evidence.applied_device_version = 10;
        terminal.evidence.applied_global_control_version = 3;
        terminal.archive_status = ArchiveStatus::Pending;
        auto mismatch = terminal;
        ++mismatch.evidence.cmd_id;
        model.merge(mismatch);
        QCOMPARE(model.get(0)["hasEvidence"], false);
        QCOMPARE(model.get(0)["lifecycle"], int(CommandLifecycle::NotSent));
        QVERIFY(!commandRow(mismatch)["hasEvidence"].toBool());
        model.merge(terminal);
        model.merge(r);
        QCOMPARE(model.get(0)["archiveStatus"], int(ArchiveStatus::Pending));
        terminal.archive_status = ArchiveStatus::Failed;
        model.merge(terminal);
        model.merge(r);
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.get(0)["hasEvidence"], true);
        QCOMPARE(model.get(0)["evidence"].toMap()["deviceVersion"], 10);
        QCOMPARE(model.get(0)["archiveStatus"], int(ArchiveStatus::Failed));
        QCOMPARE(model.get(0)["lifecycle"], int(CommandLifecycle::Concluded));
        r.run_batch_id = {2};
        model.merge(r);
        r.lifecycle = CommandLifecycle::UnknownStopped;
        model.merge(r);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.get(1)["lifecycle"], int(CommandLifecycle::UnknownStopped));
        RuleModel rules;
        AlarmRule base;
        base.rule_id = 42;
        auto overrideRule = base;
        overrideRule.device_id = 37;
        overrideRule.threshold_value = 0;
        rules.setRules({base, overrideRule});
        QCOMPARE(rules.effective("42", 37)["threshold"], "0");
        QCOMPARE(rules.effective("42", 38)["threshold"], "26500");
    }

    void realI10ExtensionReportAndLastDetails()
    {
        Session s;
        s.fake.withExtension = true;
        s.fake.initial.active_batch_id = {1};
        s.fake.reportJson = FakeState::validReport({1});
        s.begin();
        s.ui->setExtensionVisible(true);
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        const auto details = s.result("extension")["details"].toMap();
        QCOMPARE(details.value("zone_summaries").toList().size(), 4);
        QCOMPARE(details.value("heat_summary").toMap().value("alarm_count_range").toMap().value("valid_devices"), 2.0);
        QCOMPARE(details.value("refill_forecast").toList().at(0).toMap().value("remaining_mg"), "2000000");
        QCOMPARE(s.result("extension")["lastDetails"].toMap().value("batch_id_hex"), batchHex({1}));
        s.fake.reportDelay = 300;
        QTRY_COMPARE_WITH_TIMEOUT(s.result("extension")["state"], "Loading", 4000);
        QCOMPARE(s.result("extension")["lastDetails"].toMap().value("batch_id_hex"), batchHex({1}));
        auto next = s.fake.initial;
        next.active_batch_id = {2};
        s.fake.health(next);
        QTRY_COMPARE(s.result("extension")["state"], "Disabled");
        QVERIFY(!s.result("extension").contains("lastDetails"));
    }

    void speedGateNeedsFreshProjection_data()
    {
        QTest::addColumn<unsigned>("version");
        QTest::newRow("zero global") << 0u;
        QTest::newRow("no projection") << 3u;
    }

    void speedGateNeedsFreshProjection()
    {
        QFETCH(unsigned, version);
        Session s;
        auto &h = s.fake.initial;
        h.active_batch_id = {1};
        h.speed_multiplier_centi = 100;
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        s.fake.onReceipt = [version](auto &r) { r.evidence.applied_global_control_version = version; };
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->setSpeed(1000));
        QTRY_COMPARE(s.ui->commands()->get(0)["hasEvidence"], true);
        auto reached = h;
        reached.speed_multiplier_centi = 1000;
        s.fake.health(reached);
        QTRY_COMPARE(s.ui->snapshot().speed_multiplier_centi, 1000u);
        const auto locked = [&] { return s.ui->commandInFlight(0, int(CommandType::SetSpeedMultiplier)); };
        QCOMPARE(s.ui->devices()->rowCount(), 0);
        QVERIFY(locked());
        QVERIFY(!s.ui->setSpeed(100));
        DeviceVisualState v;
        v.run_batch_id = h.active_batch_id;
        v.sample.device_id = 1;
        v.sample.global_control_version = version;
        v.offline = v.data_stale = false;
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->devices()->rowCount(), 1);
        QVERIFY(locked()); // no first beat
        v.sample.sample_seq = 1;
        v.data_stale = true;
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->devices()->get(0)["sampleSeq"], "1");
        QVERIFY(locked());
        v.data_stale = false;
        v.sample.sample_seq = 2;
        s.fake.visual(v);
        QTRY_VERIFY(!locked());
    }

    void receiptLifecycle_data()
    {
        QTest::addColumn<int>("life");
        QTest::addColumn<int>("status");
        QTest::addColumn<bool>("manual");
        using L = CommandLifecycle;
        using S = CommandExecStatus;
        QTest::newRow("NotSent") << int(L::NotSent) << int(S::Unknown) << false;
        QTest::newRow("RejectedConflict") << int(L::Concluded) << int(S::RejectedConflict) << false;
        QTest::newRow("RejectedInvalid") << int(L::Concluded) << int(S::RejectedInvalid) << false;
        QTest::newRow("UnknownStopped") << int(L::UnknownStopped) << int(S::Unknown) << true;
        QTest::newRow("Expired") << int(L::Concluded) << int(S::Expired) << true;
        QTest::newRow("missing evidence") << int(L::Concluded) << int(S::Unknown) << true;
    }

    void receiptLifecycle()
    {
        QFETCH(int, life);
        QFETCH(int, status);
        QFETCH(bool, manual);
        Session s;
        s.fake.initial.active_batch_id = {1};
        s.fake.initial.ctrl_handshake_ready = s.fake.initial.can_dispatch_command = true;
        s.fake.onReceipt = [=](auto &r) {
            r.lifecycle = CommandLifecycle(life);
            r.evidence.exec_status = r.exec_status = CommandExecStatus(status);
            r.has_evidence = r.exec_status != CommandExecStatus::Unknown;
        };
        s.begin();
        QTRY_VERIFY(s.initialized);
        QVERIFY(s.ui->insertJob(37, 120, 45, 220000));
        QTRY_VERIFY(!s.ui->busy());
        QTRY_VERIFY(!s.ui->commandInFlight(37, int(CommandType::InsertJob)));
        QCOMPARE(s.ui->message().contains("人工核实"), manual);
        QCOMPARE(s.fake.dispatches.load(), 1);
    }

    void sameBatchReconnectAndLateReceipt()
    {
        CommandDispatchRecord first;
        Session s;
        auto &h = s.fake.initial;
        h.active_batch_id = {1};
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        s.fake.onReceipt = [&](auto &r) {
            if (r.request.cmd_id == 1) first = r;
            r.lifecycle = CommandLifecycle::SentPending;
            r.has_evidence = false;
        };
        s.begin();
        QTRY_VERIFY(s.initialized);
        auto running = h;
        running.simulator_state = SimulatorProcessState::RunningVerified;
        s.fake.health(running);
        QTRY_COMPARE(s.ui->snapshot().simulator_state, SimulatorProcessState::RunningVerified);
        const auto locked = [&] { return s.ui->commandInFlight(37, int(CommandType::InsertJob)); };
        QVERIFY(s.ui->insertJob(37, 120, 45, 220000));
        QTRY_COMPARE(s.ui->commands()->get(0)["cmdId"], "1");
        auto lost = h;
        lost.can_dispatch_command = lost.ctrl_handshake_ready = false;
        lost.simulator_state = SimulatorProcessState::LinkLostUnverified;
        s.fake.health(lost);
        QTRY_VERIFY(!s.ui->snapshot().ctrl_handshake_ready);
        QVERIFY(locked());
        s.fake.health(running);
        QTRY_VERIFY(s.ui->snapshot().ctrl_handshake_ready);
        QVERIFY(locked());
        QVERIFY(!s.ui->insertJob(37, 120, 45, 220000));
        auto stopped = first;
        stopped.lifecycle = CommandLifecycle::UnknownStopped;
        stopped.has_evidence = false;
        s.fake.command(stopped);
        QTRY_VERIFY(!locked());
        QVERIFY(s.ui->message().contains("人工核实"));
        QVERIFY(s.ui->insertJob(37, 120, 45, 220000));
        QTRY_COMPARE(s.ui->commands()->get(1)["cmdId"], "2");
        s.fake.command(first);
        s.fake.command(stopped);
        auto foreign = stopped;
        foreign.run_batch_id = {2};
        foreign.request.cmd_id = 2;
        s.fake.command(foreign);
        QTRY_COMPARE(s.ui->commands()->rowCount(), 3);
        QVERIFY(locked());
        auto next = h;
        next.active_batch_id = {2};
        s.fake.health(next);
        QTRY_VERIFY(!locked());
        QCOMPARE(s.fake.dispatches.load(), 2);
    }

    void zeroVersionShortInsert_data()
    {
        QTest::addColumn<int>("scenario");
        QTest::newRow("printing-completed-idle in one update") << 0;
        QTest::newRow("terminal fault then idle") << 1;
        QTest::newRow("same refresh as receipt") << 2;
        QTest::newRow("late receipt after job") << 3;
        QTest::newRow("unverified until confirmed stop") << 4;
        QTest::newRow("printing then idle without terminal") << 5;
    }

    void zeroVersionShortInsert()
    {
        QFETCH(int, scenario);
        using Field = TelemetryFieldIndex;
        constexpr quint64 job = UINT64_MAX - 7;
        CommandDispatchRecord receipt;
        Session s;
        auto &h = s.fake.initial;
        h.active_batch_id = {1};
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        h.speed_multiplier_centi = 1000;
        s.fake.onReceipt = [&](auto &r) {
            // 03 replaces the caller's placeholder job number before dispatch.
            r.request.params = encodeCommandParams(CommandType::InsertJob,
                InsertJobCommandParams{job, 1, 1, 100});
            r.request.param_digest = computeCommandParamDigest(r.request);
            r.evidence.applied_device_version = 0;
            receipt = r;
            if (scenario == 2 || scenario == 3) {
                r.lifecycle = CommandLifecycle::SentPending;
                r.has_evidence = false;
            }
        };
        s.begin();
        QTRY_VERIFY(s.initialized);
        auto running = h;
        running.simulator_state = SimulatorProcessState::RunningVerified;
        s.fake.health(running);
        DeviceVisualState v;
        v.run_batch_id = h.active_batch_id;
        v.source = SampleSource::Live;
        v.offline = v.data_stale = false;
        auto &beat = v.sample;
        beat.device_id = 37;
        if (scenario == 4) {
            // Even an exact ID match observed before submission is not proof.
            beat.sample_seq = 9;
            beat.device_state = DeviceState::Printing;
            beat.job_id = job;
            beat.field_states.set(Field::JobId, FieldStatus::Valid);
            s.fake.visual(v);
            beat.job_id = 0;
            beat.field_states.set(Field::JobId, FieldStatus::NotApplicable);
        }
        beat.sample_seq = 10;
        beat.device_state = DeviceState::Idle;
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->online(), 1);
        QVERIFY(s.ui->insertJob(37, 1, 1, 100));
        QTRY_VERIFY(!s.ui->busy());
        QTRY_COMPARE(s.ui->commands()->get(0)["cmdId"], "1");
        const auto locked = [&] { return s.ui->commandInFlight(37, int(CommandType::InsertJob)); };
        QVERIFY(locked());
        // No event processing between posts: one Inbox::take() / DeviceUpdates.
        if (scenario == 2) s.fake.command(receipt);
        const auto post = [&] { ++beat.sample_seq; s.fake.visual(v); };
        beat.job_id = job;
        beat.field_states.set(Field::JobId, FieldStatus::Valid);
        beat.device_state = DeviceState::Printing;
        beat.remaining_time_s = 1;
        if (scenario == 4) {
            beat.job_id = 1;
            post(); // unrelated job, including the original placeholder
            beat.job_id = job;
            v.data_stale = true;
            post();
            v.data_stale = false;
            v.offline = true;
            post();
            v.offline = false;
            v.source = SampleSource::Backfill;
            post();
            v.source = SampleSource::Live;
            beat.field_states.set(Field::JobId, FieldStatus::Missing);
            post();
            beat.field_states.set(Field::JobId, FieldStatus::Valid);
        } else if (scenario != 1) {
            post();
        }
        if (scenario != 5) {
            if (scenario == 1 || scenario == 4) beat.device_state = DeviceState::Fault;
            beat.progress_centi_pct = 10000;
            beat.remaining_time_s = 0;
            if (scenario == 4) beat.field_states.set(Field::Progress, FieldStatus::Invalid);
            post();
        }
        beat.device_state = DeviceState::Idle;
        beat.job_id = 0;
        beat.field_states.set(Field::JobId, FieldStatus::NotApplicable);
        beat.progress_centi_pct = 0;
        post();
        QTRY_COMPARE(s.ui->devices()->get(0)["sampleSeq"], QString::number(beat.sample_seq));
        QCOMPARE(s.ui->devices()->get(0)["deviceState"].toMap()["value"], int(DeviceState::Idle));
        if (scenario == 3) {
            QVERIFY(locked());
            s.fake.command(receipt);
        }
        if (scenario == 4) {
            for (int i = 0; i < 5; ++i) post();
            QTRY_COMPARE(s.ui->devices()->get(0)["sampleSeq"], QString::number(beat.sample_seq));
            QVERIFY(locked());
            QVERIFY(s.ui->message().contains("人工核实") && s.ui->message().contains(QString::number(job)));
            QVERIFY(!s.ui->insertJob(37, 1, 1, 100));
            QVERIFY(s.ui->requestStop());
            QVERIFY(s.ui->resolveConfirmation(s.ui->confirmation()["ticket"].toString(), false));
            QVERIFY(locked());
            QVERIFY(s.ui->requestStop());
            QVERIFY(s.ui->resolveConfirmation(s.ui->confirmation()["ticket"].toString(), true));
            QTRY_COMPARE(s.fake.stops.load(), 1);
            QVERIFY(locked());
            s.fake.health(h);
            QTRY_VERIFY(!locked());
            QVERIFY(s.ui->message().contains("人工核实"));
            QCOMPARE(s.fake.dispatches.load(), 1);
            return;
        }
        QTRY_VERIFY(!locked());
        QVERIFY(s.ui->insertJob(37, 1, 1, 100));
        QTRY_COMPARE(s.fake.dispatches.load(), 2);
    }

    void zeroVersionNeedsObservedState()
    {
        Session s;
        auto &h = s.fake.initial;
        h.active_batch_id = {1};
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        s.fake.onReceipt = [](auto &r) { r.evidence.applied_device_version = 0; };
        s.begin();
        QTRY_VERIFY(s.initialized);
        DeviceVisualState v;
        v.run_batch_id = h.active_batch_id;
        v.offline = v.data_stale = false;
        v.sample.device_id = 37;
        v.sample.sample_seq = 7;
        v.sample.device_state = DeviceState::Idle;
        v.sample.field_states.set(TelemetryFieldIndex::DeviceState, FieldStatus::Valid);
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->online(), 1);
        QVERIFY(s.ui->insertJob(37, 120, 45, 220000));
        QTRY_COMPARE(s.ui->commands()->get(0)["hasEvidence"], true);
        const auto locked = [&] { return s.ui->commandInFlight(37, int(CommandType::InsertJob)); };
        QVERIFY(locked());
        ++v.sample.sample_seq;
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->devices()->get(0)["sampleSeq"], "8");
        QVERIFY(locked());
        v.sample.device_state = DeviceState::Printing;
        v.sample.job_id = 1;
        v.sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
        v.source = SampleSource::Backfill;
        ++v.sample.sample_seq;
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->devices()->get(0)["sampleSeq"], "9");
        QVERIFY(locked());
        v.source = SampleSource::Live;
        ++v.sample.sample_seq;
        s.fake.visual(v);
        QTRY_VERIFY(!locked());
    }

    void commandInFlightBlocksUntilProjected()
    {
        Session s;
        auto &h = s.fake.initial;
        h.active_batch_id = {1};
        h.ctrl_handshake_ready = h.can_dispatch_command = true;
        s.begin();
        QTRY_VERIFY(s.initialized);
        DeviceVisualState v;
        v.run_batch_id = h.active_batch_id;
        v.offline = v.data_stale = false;
        v.sample.device_id = 37;
        v.sample.sample_seq = 1;
        v.sample.device_version = 1;
        v.sample.device_state = DeviceState::Idle;
        v.sample.field_states.set(TelemetryFieldIndex::DeviceState, FieldStatus::Valid);
        s.fake.visual(v);
        QTRY_COMPARE(s.ui->online(), 1);
        QVERIFY(s.ui->insertJob(37, 120, 45, 220000));
        QTRY_VERIFY(!s.ui->busy());
        QTRY_COMPARE(s.ui->commands()->get(0)["hasEvidence"], true);
        // Fake controller applied device_version=10, while projected device is still version 1.
        QVERIFY(s.ui->commandInFlight(37, int(CommandType::InsertJob)));
        QVERIFY(!s.ui->insertJob(37, 120, 45, 220000));
        QCOMPARE(s.fake.dispatches.load(), 1);
        v.sample.sample_seq = 2;
        v.sample.device_version = 10;
        v.sample.device_state = DeviceState::Printing;
        s.fake.visual(v);
        QTRY_VERIFY(!s.ui->commandInFlight(37, int(CommandType::InsertJob)));
        QVERIFY(s.ui->insertJob(37, 120, 45, 220000));
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.dispatches.load(), 2);
    }

    void optionsAndConfig()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto options = ClientOptions::parse({"console", "--data-dir", dir.path()});
        QCOMPARE(options.instance, "fdm-fleet-default");
        QCOMPARE(options.port, 0);
        QVERIFY(!options.autoStart);
        QVERIFY(options.databasePath().endsWith("/fdm_fleet_fdm-fleet-default.sqlite"));
        QVERIFY(options.simulator.endsWith("/fdm_simulator.exe"));
        QCOMPARE(ConfigResolver::load(options, false).devices.size(), 100u);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, ConfigResolver::packagedPath(dir.path()));
        for (const QString &bad : QStringList{"", "a/b", QString(129, 'a')}) {
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                     ClientOptions::parse({"app", "--instance", bad}));
        }
        for (const auto *bad : {"0", "1023", "65536", "oops"}) {
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument, ClientOptions::parse({"app", "--port", bad}));
        }
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ClientOptions::parse({"app", "--data-dir", "relative"}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ClientOptions::parse({"app", "--simulator-path", "relative"}));
        options = ClientOptions::parse({"app", "--instance", "机组-01.a_b", "--port", "65535",
                                       "--safe-2d", "--simulate-no-tray", "--auto-start"});
        QVERIFY(options.safe2d && options.simulateNoTray && options.autoStart);
        QVERIFY(!options.uiPreview);
        QCOMPARE(ConfigResolver::load(options, false).listen_port, 65535u);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, ClientOptions::parse({"app", "--ui-preview"}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, ClientOptions::parse({"app", "--ui-debug"}));
    }
};

QTEST_MAIN(ClientTests)
#include "test_client.moc"

#include "fakes.h"
#include "lifecycle.h"
#include "fleet_fonts.h"
#include <QSettings>

#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickWindow>
#include <QQuickItem>
#include <QtTest>

using namespace client_test;

namespace {
DeviceVisualState sample(unsigned device, BatchId batch = {1})
{
    DeviceVisualState v;
    v.run_batch_id = batch;
    v.sample.device_id = device;
    v.sample.sample_seq = 1;
    v.sample.job_id = UINT64_MAX;
    v.sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    v.offline = v.data_stale = false;
    return v;
}

void connected(Session &s)
{
    s.fake.initial.active_batch_id = {1};
    s.fake.initial.ctrl_handshake_ready = s.fake.initial.can_dispatch_command = true;
    s.begin();
}

QVariantMap alarm(BatchId batch, quint64 eventId, unsigned device, quint64 raised = 1'000'000)
{
    AlarmRecord record;
    record.run_batch_id = batch;
    record.event_id = eventId;
    record.device_id = device;
    record.raised_utc_ms = raised;
    return alarmRow(record);
}
struct Page {
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QObject *panel = nullptr;
    explicit Page(Session &session)
    {
        engine.rootContext()->setContextProperty("bridge", session.ui.get());
        engine.load(QUrl("qrc:/console/Safe2D.qml"));
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        if (window) {
            window->show();
            panel = window->findChild<QObject *>("consolePanel");
        }
    }
    QVariant eval(const QString &expression)
    {
        QQmlExpression js(engine.rootContext(), panel, expression);
        auto value = js.evaluate();
        if (js.hasError()) QTest::qFail(qPrintable(js.error().toString()), __FILE__, __LINE__);
        return value;
    }
};
} // namespace

class InteractionTests : public QObject {
    Q_OBJECT

    QTemporaryDir settings_;
private slots:
    void initTestCase()
    {
        QVERIFY(settings_.isValid());
        QCoreApplication::setOrganizationName("Fleet UI tests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        QVERIFY(registerFleetFonts());
    }

    void sharedSelectionAndStaleForms()
    {
        Session s;
        connected(s);
        QTRY_VERIFY(s.initialized);
        auto &b = *s.ui;
        s.fake.visual(sample(37));
        s.fake.visual(sample(18));
        QTRY_COMPARE(b.online(), 2);
        QVERIFY(b.setExpandedZone(0));
        QVERIFY(b.selectDevice(18));
        const auto form = b.commandTarget();
        QCOMPARE(form["deviceId"], 18);
        QCOMPARE(b.curve()->rowCount(), 1);
        QVERIFY(b.setExpandedZone(1));
        // Expanding another zone is not an implicit deselect operation.
        QCOMPARE(b.selectedDevice(), 18u);
        QCOMPARE(b.curve()->rowCount(), 1);
        QVERIFY(b.selectDevice(37));
        QCOMPARE(b.commandTarget()["deviceId"], 37);
        QVERIFY(b.requestInsertJob(form, 10, 20, 100));
        QVERIFY(!b.requestInsertJob(form, 10, 20, 100));
        QTRY_VERIFY(!b.busy());
        QCOMPARE(s.fake.dispatches.load(), 1);
        QTRY_COMPARE(b.commands()->get(0)["deviceId"], 18);
        QVERIFY(!b.setExpandedZone(4));
        QVERIFY(!b.selectDevice(101));
        QCOMPARE(b.selectedDevice(), 37u);
        QVERIFY(b.selectDevice(18));
        QCOMPARE(b.expandedZone(), 0);
        QVERIFY(b.setExpandedZone(-1));
        QCOMPARE(b.selectedDevice(), 18u);
        auto next = s.fake.initial;
        next.active_batch_id = {2};
        s.fake.health(next);
        QVERIFY(!b.requestInsertJob(form, 10, 20, 100));
        QTRY_COMPARE(b.selectedDevice(), 0u);
        QVERIFY(b.selectDevice(18));
        QVERIFY(!b.requestInsertJob(form, 10, 20, 100));
        QCOMPARE(s.fake.dispatches.load(), 1);
    }

    void explicitCommandTargetAndBatch()
    {
        Session s;
        connected(s);
        QTRY_VERIFY(s.initialized);
        auto &b = *s.ui;
        auto v = sample(18);
        s.fake.visual(v);
        QVERIFY(b.selectDevice(37));
        const QVariantMap target {{"deviceId",18}, {"batchId",batchHex({1})}};
        const auto bit = faultMask(FaultBit::MotorStall);
        QVERIFY(!b.requestInjectFault({}, bit));
        QVERIFY(!b.requestInjectFault(target, faultMask(FaultBit::NozzleClog)));
        QVERIFY(!b.requestCancelJob(target, "42"));
        QVERIFY(b.requestCancelJob(target, QString::number(UINT64_MAX)));
        QVERIFY(b.confirmation().isEmpty());
        QVERIFY(!b.requestInjectFault(target, bit));
        QTRY_VERIFY(!b.busy());
        QCOMPARE(s.fake.dispatches.load(), 1);
        v.sample.sample_seq++;
        v.offline = true;
        s.fake.visual(v);
        QVERIFY(!b.requestCancelJob(target, QString::number(UINT64_MAX)));
        auto next = s.fake.initial;
        next.active_batch_id = {2};
        s.fake.health(next);
        QVERIFY(!b.requestInjectFault(target, bit));
        QCOMPARE(s.fake.dispatches.load(), 1);
    }

    void alarmHistoryReplacesPreviousFilter()
    {
        Session s;
        connected(s);
        QTRY_VERIFY(s.initialized);
        QTRY_COMPARE(s.result("alarms")["state"], "Ready");
        const auto previous = batchHex({0xab});
        auto &b = *s.ui;
        const auto event = QString::number(UINT64_MAX);
        b.alarms()->refresh({alarm({1}, UINT64_MAX, 37), alarm({0xab}, UINT64_MAX, 18)});
        s.fake.holdHistory = true;
        QVERIFY(b.query("history", {{"batchId", batchHex({1})}, {"deviceId", 37}}));
        QTRY_VERIFY(s.fake.readEntered.available());
        QVERIFY(!b.queryAlarmHistory(batchHex({3}), event));
        QVERIFY(!b.queryAlarmHistory(previous, "0"));
        QVERIFY(b.queryAlarmHistory(previous.toUpper(), event));
        const auto filter = s.result("history")["filter"].toMap();
        QCOMPARE(filter["deviceId"], 18);
        QCOMPARE(filter["batchId"], previous);
        QCOMPARE(filter["fromUtcMs"], "400000");
        QCOMPARE(filter["toUtcMs"], "1600000");
        s.fake.resumeRead.release();
        QTRY_COMPARE(s.result("history")["state"], "Ready");
        QCOMPARE(s.result("history")["filter"].toMap(), filter);
        QCOMPARE(s.result("history")["rows"].toList().first().toMap()["deviceId"], 18);
        QVERIFY(s.fake.lastHistory.filter_batch);
        QCOMPARE(batchHex(s.fake.lastHistory.run_batch_id), previous);
        QCOMPARE(s.fake.lastHistory.device_id, 18u);
    }

    void alarmDiffPreservesIdentity()
    {
        AlarmModel alarms;
        QAbstractItemModelTester invariant(&alarms);
        const auto a = alarm({1}, 9, 18);
        const auto b = alarm({2}, 9, 37);
        auto updated = b;
        updated["acknowledged"] = true;
        const auto c = alarm({3}, 1, 42);
        alarms.refresh({a, b});
        const QPersistentModelIndex selected(alarms.index(1));
        alarms.refresh({updated, c});
        QCOMPARE(selected.row(), 0);
        QCOMPARE(alarms.get(selected.row()), updated);
        alarms.refresh({a, updated, c});
        QCOMPARE(selected.row(), 1);
        QCOMPARE(alarms.get(selected.row()), updated);
        alarms.refresh({c, updated, a});
        QCOMPARE(alarms.rowCount(), 3);
        QCOMPARE(selected.row(), 1);
        QCOMPARE(alarms.get(selected.row()), updated);
        QCOMPARE(alarms.get(0), c);
        QCOMPARE(alarms.get(2), a);
    }

    void sameAlarmSnapshotPreservesRow()
    {
        Session s;
        connected(s);
        QTRY_VERIFY(s.initialized);
        auto *alarms = s.ui->alarms();
        QTRY_COMPARE(alarms->rowCount(), 1);
        const QPersistentModelIndex selected(alarms->index(0));
        QVERIFY(s.ui->query("alarms", {}));
        QTRY_COMPARE(s.result("alarms")["state"], "Ready");
        QVERIFY(selected.isValid());
    }

    void onlyChangedTelemetryNotifies()
    {
        Inbox inbox;
        FleetDeviceModel fleet;
        ConsoleHealthState h;
        h.active_batch_id = {1};
        inbox.post(h);
        for (const auto device : {18u, 37u, 72u}) {
            inbox.post(sample(device));
        }
        fleet.apply(inbox.take());
        QSignalSpy changed(&fleet, &QAbstractItemModel::dataChanged);
        auto v = sample(37);
        inbox.post(v);
        fleet.apply(inbox.take());
        QCOMPARE(changed.size(), 0);
        v.sample.hotend_temperature_centi_c = 21860;
        inbox.post(v);
        fleet.apply(inbox.take());
        QCOMPARE(changed.size(), 1);
        const auto notification = changed.takeFirst();
        QCOMPARE(notification[0].value<QModelIndex>().row(), 1);
        QCOMPARE(notification[1].value<QModelIndex>().row(), 1);
        QCOMPARE(notification[2].value<QList<int>>(), QList<int>{fleet.roleNames().key("hotend")});
    }

    void severityChangeRefreshesAlarms()
    {
        Inbox inbox;
        FleetDeviceModel fleet;
        ConsoleHealthState h;
        h.active_batch_id = {1};
        inbox.post(h);
        auto v = sample(18);
        v.unacknowledged_count = 1;
        v.highest_unacknowledged = AlarmSeverity::Warning;
        inbox.post(v);
        QVERIFY(fleet.apply(inbox.take()));
        v.highest_unacknowledged = AlarmSeverity::Critical;
        inbox.post(v);
        QVERIFY(fleet.apply(inbox.take()));
    }

    void windowStopRequiresConfirmation()
    {
        Session s;
        connected(s);
        QTRY_VERIFY(s.initialized);
        auto h = s.fake.initial;
        h.simulator_state = SimulatorProcessState::RunningVerified;
        h.ctrl_handshake_ready = true;
        s.fake.health(h);
        QTRY_VERIFY(s.ui->health()["canStop"].toBool());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("bridge", s.ui.get());
        engine.load(QUrl("qrc:/console/Safe2D.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(window);
        TrayLifecycle tray(*window, *s.ui, true);
        auto *stop = window->findChild<QObject *>("stopSimulator");
        QVERIFY(stop);
        QVERIFY(QMetaObject::invokeMethod(stop, "clicked"));
        auto *dialog = window->findChild<QObject *>("confirmAction");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        const auto ticket = s.ui->confirmation()["ticket"].toString();
        QVERIFY(!s.ui->requestStop());
        QCOMPARE(s.fake.stops.load(), 0);
        QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(s.fake.stops.load(), 0);
        window->hide();
        tray.requestStop();
        QVERIFY(window->isVisible());
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(!s.ui->resolveConfirmation(ticket, true));
        window->close();
        QTRY_VERIFY(!s.ui->busy());
        QCOMPARE(s.fake.stops.load(), 0);
        tray.requestStop();
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "accept"));
        QTRY_COMPARE(s.fake.stops.load(), 1);
        QVERIFY(!s.ui->closing());
    }

    void qmlCommandsAndExit()
    {
        Session s;
        connected(s);
        QTRY_VERIFY(s.initialized);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("bridge", s.ui.get());
        engine.load(QUrl("qrc:/console/Safe2D.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(window);
        TrayLifecycle tray(*window, *s.ui, true);
        QVERIFY(s.ui->selectDevice(18));
        QQmlExpression command(engine.rootContext(), window,
            QString("bridge.requestInjectFault(bridge.commandTarget, %1)")
                .arg(faultMask(FaultBit::MotorStall)));
        QVERIFY2(command.evaluate().toBool(), qPrintable(command.error().toString()));
        QVERIFY(s.ui->confirmation().isEmpty());
        QTRY_COMPARE(s.fake.dispatches.load(), 1);
        QTRY_VERIFY(!s.ui->busy());
        auto *exitButton = window->findChild<QObject *>("exitConsole");
        QVERIFY(exitButton);
        QVERIFY(QMetaObject::invokeMethod(exitButton, "clicked"));
        QTRY_VERIFY(s.closed);
        QCOMPARE(s.fake.stops.load(), 0);
    }

    void topBarSpeedGate()
    {
        Session s;
        s.fake.initial.speed_multiplier_centi = 100;
        connected(s);
        QTRY_VERIFY(s.initialized);
        Page page(s);
        QVERIFY(page.panel);
        auto *strip = page.window->findChild<QObject *>("speed");
        QVERIFY(strip && strip->property("enabled").toBool());
        page.eval("speedTo(1000)");
        QTRY_COMPARE(s.ui->commands()->get(0)["hasEvidence"], true);
        QTRY_VERIFY(!s.ui->busy());
        QVERIFY(!strip->property("enabled").toBool());
        page.eval("go(2); currentPage.kind=5; speedTo(1000)");
        QVERIFY(page.eval("currentPage.inFlight(5,0,'') && !board.canChangeSpeed").toBool());
        auto h = s.fake.initial;
        h.speed_multiplier_centi = 1000;
        s.fake.health(h);
        QTRY_COMPARE(s.ui->snapshot().speed_multiplier_centi, 1000u);
        QVERIFY(!strip->property("enabled").toBool());
        auto v = sample(37);
        v.sample.global_control_version = 3;
        s.fake.visual(v);
        QTRY_VERIFY(strip->property("enabled").toBool());
        QCOMPARE(s.fake.dispatches.load(), 1);
    }

    void ruleDraftOwnershipAndReadback()
    {
        Session s;
        auto other = s.fake.storedRule(0);
        other.rule_id = 5;
        other.threshold_value = 500000;
        other.field = TelemetryFieldIndex::RemainingFilament;
        s.fake.ruleTable[{5,0}] = other;
        connected(s);
        QTRY_VERIFY(s.initialized);
        Page page(s);
        QVERIFY(page.panel);
        page.eval("go(5)");
        QTRY_VERIFY(page.eval("currentPage.rules.length===2 && currentPage.r!==null").toBool());
        page.eval("currentPage.chooseTarget('5',37); currentPage.bound=123; currentPage.severity=2; currentPage.hold=91");
        const auto old = page.eval("currentPage.editGeneration").toInt();
        page.eval("currentPage.chooseTarget('5',38)");
        QVERIFY(page.eval("currentPage.device===38 && currentPage.bound===500000 && "
                          "currentPage.severity===1 && currentPage.hold===30").toBool());
        // Re-click the highlighted fleet row without changing its index.
        auto *rules = page.eval("currentPage").value<QObject *>();
        QVERIFY(rules);
        QQmlExpression selected(qmlContext(rules), rules, "list.itemAtIndex(picked)");
        QTRY_VERIFY(page.window->isExposed());
        QTRY_VERIFY(page.eval("currentPage.parent.opacity===1 && currentPage.parent.y===0").toBool());
        QTRY_VERIFY(selected.evaluate().value<QQuickItem *>());
        auto *item = selected.evaluate().value<QQuickItem *>();
        QVERIFY(item->isVisible() && item->isEnabled());
        QTest::mouseClick(page.window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        QVERIFY(page.eval("currentPage.device===0 && !currentPage.changed").toBool());
        page.eval("currentPage.chooseTarget('5',37); currentPage.bound=499125");
        s.fake.holdRules = true;
        page.eval("currentPage.save()");
        QTRY_VERIFY(s.fake.readEntered.available());
        QVERIFY(page.eval("currentPage.locked && !currentPage.pickRow(0) && !currentPage.chooseTarget('5',38)").toBool());
        s.fake.resumeRead.release();
        QTRY_VERIFY(page.eval("!currentPage.locked && currentPage.r?.deviceId===37").toBool());
        page.eval("currentPage.chooseTarget('5',38); currentPage.bound=456123");
        page.eval(QString("currentPage.reconcileRules(%1)").arg(old));
        QVERIFY(page.eval("currentPage.device===38 && currentPage.bound===456123").toBool());
        page.eval("currentPage.chooseTarget('5',37)");
        QCOMPARE(page.eval("currentPage.bound").toInt(), 499125);
        s.fake.omitOverrides = true;
        QVERIFY(s.ui->query("rules", {}));
        QTRY_VERIFY(page.eval("currentPage.needsSelection && currentPage.picked===-1 && currentPage.readOnly").toBool());
        page.eval("currentPage.bound=321; currentPage.save()");
        QCOMPARE(s.fake.edits.load(), 1);
        QVERIFY(page.eval("currentPage.pickRow(0) && !currentPage.needsSelection && currentPage.r.ruleId==='1'").toBool());
    }

    void historyWindowBatchAndFrozenExport()
    {
        Session s;
        auto v = sample(37);
        v.sample.sample_seq = UINT64_MAX;
        v.sample.sample_real_utc_ms = QDateTime::currentMSecsSinceEpoch() - 1000;
        s.fake.historyData = {v};
        connected(s);
        QTRY_VERIFY(s.initialized);
        Page page(s);
        QVERIFY(page.panel);
        page.eval("go(3,{deviceId:37})");
        QTRY_COMPARE(page.eval("currentPage.activeRows.length").toInt(), 1);
        auto *history = page.eval("currentPage").value<QObject *>();
        QVERIFY(history);
        auto *canvas = history->findChild<QObject *>("historyCanvas");
        QVERIFY(canvas);
        QTRY_VERIFY(canvas->property("visible").toBool());
        s.fake.holdHistory = true;
        page.eval("currentPage.setTime(0)");
        QTRY_VERIFY(s.fake.readEntered.available());
        QVERIFY(page.eval("!currentPage.snapshotMatches && !currentPage.activeRows.length").toBool());
        QVERIFY(!canvas->property("visible").toBool());
        s.fake.resumeRead.release();
        QTRY_VERIFY(page.eval("currentPage.snapshotMatches && currentPage.loadedSnapshot.window===0").toBool());
        page.eval("currentPage.batch=board.batch; currentPage.live=false; currentPage.refresh()");
        QTRY_VERIFY(page.eval("currentPage.snapshotMatches && currentPage.loadedSnapshot.batchId===board.batch").toBool());
        auto h = s.fake.initial;
        h.active_batch_id = {2};
        s.fake.health(h);
        QTRY_VERIFY(page.eval("board.batch!==currentPage.batch && currentPage.availableBatches.includes(currentPage.batch)").toBool());
        QVERIFY(page.eval("currentPage.freezeExport()").toBool());
        const auto frozen = page.eval("currentPage.frozenExport.generation").toString();
        // A late insert in the very same selection must not get into this file.
        --v.sample.sample_seq;
        v.sample.sample_real_utc_ms -= 100;
        s.fake.historyData.push_back(v);
        page.eval("currentPage.refresh()");
        QTRY_COMPARE(page.eval("currentPage.activeRows.length").toInt(), 2);
        QCOMPARE(s.result("history")["rows"].toList().first().toMap()["sampleSeq"], "18446744073709551615");
        QCOMPARE(page.eval("currentPage.activeRows[0].sample_seq").toString(), "18446744073709551614");
        page.eval("currentPage.cursor=1");
        QCOMPARE(page.eval("currentPage.point.sample_seq").toString(), "18446744073709551615");
        QVERIFY(page.eval("currentPage.loadedSnapshot.generation").toString() != frozen);
        const auto path = s.dir.filePath("冻结快照.csv");
        page.engine.rootContext()->setContextProperty("destination", QUrl::fromLocalFile(path));
        QVERIFY(page.eval("currentPage.finishExport(destination)").toBool());
        QTRY_COMPARE(s.result("exportHistory")["state"], "Ready");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readLine().split(',').size(), 31);
        auto line = file.readLine();
        QCOMPARE(line.split(',').at(2), "18446744073709551615");
        QVERIFY(line.endsWith("\r\n") && file.atEnd());
        QCOMPARE(s.fake.exports.load(), 0);
        QVERIFY(page.eval("currentPage.freezeExport()").toBool());
        QVERIFY(s.ui->exportFrozenHistory(page.eval("currentPage.frozenExport.generation").toString(),
                                          QUrl::fromLocalFile(s.options.databasePath())));
        QTRY_COMPARE(s.result("exportHistory")["state"], "Error");
        QVERIFY(s.result("exportHistory")["error"].toString().contains("禁止覆盖"));
    }

    void idleLowStockWithoutEta()
    {
        Session s;
        s.fake.withExtension = true;
        auto doc = QJsonDocument::fromJson(FakeState::validReport({1}).toUtf8()).object();
        for (const auto *key : {"zones", "heat_map"}) {
            auto points = doc[key].toArray();
            auto machine = points[1].toObject();
            machine["latest_state"] = int(DeviceState::Idle);
            points[1] = machine;
            doc[key] = points;
        }
        auto zones = doc["zone_summaries"].toArray();
        auto zone = zones[1].toObject();
        zone["printing_count"] = 0;
        zone["idle_count"] = 1;
        zones[1] = zone;
        doc["zone_summaries"] = zones;
        auto rows = doc["refill_forecast"].toArray();
        auto low = rows[1].toObject();
        low["threshold_source"] = "device_override";
        low["threshold_mg"] = 2100000;
        low["threshold_g"] = 2100;
        low["eta_calculable"] = false;
        low["short_for_current_job"] = false;
        low["uncalculable_reason"] = "设备未在打印，不能按历史消耗外推";
        for (const auto *key : {"rate_source", "consumption_rate_g_per_process_h", "eta_to_empty_process_s"})
            low[key] = QJsonValue::Null;
        rows[1] = low;
        doc["refill_forecast"] = rows;
        s.fake.reportJson = QString::fromUtf8(QJsonDocument(doc).toJson());
        connected(s);
        QTRY_VERIFY(s.initialized);
        Page page(s);
        QVERIFY(page.panel);
        page.eval("openModule(1)");
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        QTRY_VERIFY(page.eval("currentPage.loadedModule?.rows?.length===1").toBool());
        QVERIFY(page.eval("!currentPage.loadedModule.hasForecast && currentPage.loadedModule.rows[0].id===37 && "
                          "currentPage.loadedModule.rows[0].below && currentPage.loadedModule.rows[0].thresholdG===2100 && "
                          "currentPage.loadedModule.forecast.every(r=>!Number.isFinite(r.early))").toBool());
        page.eval("openModule(5)");
        QTRY_VERIFY(page.eval("currentPage.loadedModule?.counts[3]===1 && currentPage.loadedModule.refillCountText==='1'").toBool());
        s.ui->setExtensionVisible(false);
        QTRY_COMPARE(page.eval("currentPage.loadedModule.refillCountText").toString(), "—");
    }

    void refillPrecisionClockAndMissingData()
    {
        Session s;
        s.fake.withExtension = true;
        s.fake.initial.speed_multiplier_centi = 1000;
        auto report = QJsonDocument::fromJson(FakeState::validReport({1}).toUtf8()).object();
        auto rows = report["refill_forecast"].toArray();
        auto idle = rows[0].toObject(), active = rows[1].toObject();
        // The idle spool must actually be above the 2100 g rule in this case.
        idle["remaining_mg"] = 2200000;
        idle["remaining_g"] = 2200;
        auto points = report["heat_map"].toArray();
        auto point = points[0].toObject();
        point["filament_remaining_g"] = 2200;
        points[0] = point;
        report["heat_map"] = points;
        auto summary = report["heat_summary"].toObject();
        auto range = summary["filament_remaining_g"].toObject();
        range["max"] = 2200;
        summary["filament_remaining_g"] = range;
        report["heat_summary"] = summary;
        auto summaries = report["zone_summaries"].toArray();
        auto area = summaries[0].toObject();
        area["mean_filament_remaining_g"] = 2200;
        summaries[0] = area;
        report["zone_summaries"] = summaries;
        idle["threshold_mg"] = 2100000;
        idle["threshold_g"] = 2100;
        active["threshold_mg"] = 499125;
        active["threshold_g"] = 499.125;
        active["threshold_source"] = "device_override";
        active["eta_to_empty_process_s"] = 288000;
        active["consumption_rate_g_per_process_h"] = 5.25;
        rows[0] = idle;
        rows[1] = active;
        report["refill_forecast"] = rows;
        s.fake.reportJson = QString::fromUtf8(QJsonDocument(report).toJson());
        s.fake.reportDelay = 350;
        connected(s);
        QTRY_VERIFY(s.initialized);
        Page page(s);
        QVERIFY(page.panel);
        const QString m = "currentPage.loadedModule.";
        page.eval("openModule(1)");
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        QTRY_COMPARE(page.eval(m + "forecast.length").toInt(), 2);
        const auto thresholds = page.eval(m + "thresholdText").toString();
        QVERIFY2(thresholds.contains("499.125 g") && thresholds.contains("2100 g")
                 && thresholds.contains("多阈值") && thresholds.contains("单机覆盖")
                 && thresholds.contains("037") && thresholds.contains("全场规则"), qPrintable(thresholds));
        QCOMPARE(page.eval(m + "rows[0].early").toDouble(), 8.);
        QCOMPARE(page.eval(m + "counts[7]").toInt(), 1);
        QCOMPARE(page.eval(m + "trackX(8,100,3)").toDouble(), 97.);
        const auto reference = page.eval(m + "referenceMs").toLongLong();
        const auto label = page.eval(m + "exhaustionTime(currentPage.loadedModule.rows[0])").toString();
        QCOMPARE(reference, s.result("extension")["toUtcMs"].toLongLong());
        QTRY_COMPARE_WITH_TIMEOUT(s.result("extension")["state"], "Loading", 4000);
        page.eval("board.now+=3600000");
        QCOMPARE(page.eval(m + "referenceMs").toLongLong(), reference);
        QCOMPARE(page.eval(m + "exhaustionTime(currentPage.loadedModule.rows[0])").toString(), label);
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        page.eval("openModule(5)");
        QTRY_VERIFY(page.eval("currentPage.loadedModule?.counts[3]===1").toBool());
        QCOMPARE(page.eval(m + "remainingText(3600)").toString(), "墙钟约 6 分");
        s.ui->setExtensionVisible(false);
        QTRY_COMPARE(page.eval(m + "refillCountText").toString(), "—");
        page.eval("openModule(1); bridge.setExtensionVisible(false)");
        QTRY_COMPARE(page.eval(m + "thresholdText").toString(), "规则阈值不可用");
        QVERIFY(page.eval(m + "demandText.includes('无有效预测')").toBool());

        // A structurally valid report can have zero calculable rows.
        active["threshold_mg"] = 399000;
        active["threshold_g"] = 399;
        active["eta_calculable"] = false;
        active["status"] = "uncalculable";
        active["uncalculable_reason"] = "样本不足";
        active["short_for_current_job"] = false;
        for (const auto *k : {"eta_to_empty_process_s","eta_to_threshold_process_s","rate_source",
                              "consumption_rate_g_per_process_h"}) active[k] = QJsonValue::Null;
        rows[1] = active;
        report["refill_forecast"] = rows;
        auto zones = report["zone_summaries"].toArray();
        auto b = zones[1].toObject();
        b["refill_urgent_count"] = 0;
        zones[1] = b;
        report["zone_summaries"] = zones;
        s.fake.reportJson = QString::fromUtf8(QJsonDocument(report).toJson());
        s.ui->setExtensionVisible(true);
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        QVERIFY(page.eval("!currentPage.loadedModule.hasForecast && !currentPage.loadedModule.counts.length").toBool());
        page.eval("openModule(5)");
        QTRY_COMPARE(page.eval(m + "refillCountText").toString(), "—");
        s.ui->setExtensionVisible(false);
        active["eta_calculable"] = true;
        active["eta_to_empty_process_s"] = 360000;
        active["eta_to_threshold_process_s"] = 18000;
        active["consumption_rate_g_per_process_h"] = 4.2;
        active["rate_source"] = "measured_consumption";
        active["status"] = "ok";
        active["uncalculable_reason"] = "";
        rows[1] = active;
        report["refill_forecast"] = rows;
        s.fake.reportJson = QString::fromUtf8(QJsonDocument(report).toJson());
        s.ui->setExtensionVisible(true);
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        QTRY_COMPARE(page.eval(m + "refillCountText").toString(), "0");
        page.eval("openModule(1)");
        QTRY_VERIFY(page.eval(m + "demandText.startsWith('0 盘')").toBool());
        s.fake.mode = FakeState::Failure;
        QTRY_COMPARE(s.result("extension")["state"], "Error");
        QTRY_VERIFY(page.eval(m + "demandText.includes('无有效预测')").toBool());
        page.eval("openModule(5)");
        QTRY_COMPARE(page.eval(m + "refillCountText").toString(), "—");
    }

    void p0AndExtensionUiRegressions()
    {
        Session s;
        s.fake.withExtension = true;
        s.fake.initial.active_batch_id = {1};
        s.fake.initial.ctrl_handshake_ready = s.fake.initial.data_handshake_ready = true;
        s.fake.initial.can_dispatch_command = true;
        s.fake.initial.speed_multiplier_centi = 100;
        s.fake.reportJson = FakeState::validReport({1});
        s.begin();
        QTRY_VERIFY(s.initialized);
        // Seed live 001 (Idle) and 037 (Idle -> then Printing after insertJob)
        auto d1 = sample(1);
        d1.sample.device_version = 1;
        d1.sample.device_state = DeviceState::Idle;
        d1.sample.field_states.set(TelemetryFieldIndex::DeviceState, FieldStatus::Valid);
        auto d37 = sample(37);
        d37.sample.device_version = 1;
        d37.sample.device_state = DeviceState::Idle;
        d37.sample.field_states.set(TelemetryFieldIndex::DeviceState, FieldStatus::Valid);
        s.fake.visual(d1);
        s.fake.visual(d37);
        QTRY_COMPARE(s.ui->online(), 2);

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("bridge", s.ui.get());
        engine.load(QUrl("qrc:/console/Safe2D.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        QVERIFY(window);
        auto *panel = window->findChild<QObject *>("consolePanel");
        QVERIFY(panel);
        auto eval = [&](const QString &expr) {
            QQmlExpression js(engine.rootContext(), panel, expr);
            const auto value = js.evaluate();
            if (js.hasError()) QTest::qFail(qPrintable(js.error().toString()), __FILE__, __LINE__);
            return value;
        };

        // Preview isolation: production resources have no preview.json and preview is false
        QVERIFY(!eval("bridge.preview").toBool());
        QVERIFY(!QFile::exists(":/console/preview.json"));
        QVERIFY(!QFile::exists(":/stage/preview.json"));

        // P0-1: rapid double insertJob on 037 while projected version is still 1 (< applied 10)
        eval("go(2,{deviceId:37}); currentPage.kind=3");
        QTRY_VERIFY(eval("currentPage && currentPage.device===37").toBool());
        eval("action(3,37,{layers:120,seconds:45,mg:220000},'commands')");
        QTRY_COMPARE(s.fake.dispatches.load(), 1);
        QTRY_VERIFY(!s.ui->busy());
        eval("action(3,37,{layers:120,seconds:45,mg:220000},'commands')");
        QTest::qWait(80);
        QCOMPARE(s.fake.dispatches.load(), 1);

        // P0-2: saving single-device override on Rules.qml keeps (ruleId=1, deviceId=37) selected
        eval("go(5)");
        QTRY_VERIFY(eval("currentPage && currentPage.rules.length>=1").toBool());
        eval("currentPage.chooseTarget('1',37); currentPage.bound=23000; currentPage.save()");
        QTRY_VERIFY(!s.ui->ruleEditLocked());
        QTRY_COMPARE(eval("currentPage.r.deviceId").toInt(), 37);
        QCOMPARE(eval("currentPage.r.ruleId").toString(), QString("1"));
        QCOMPARE(eval("currentPage.device").toInt(), 37);

        // P0-3: Stats.qml A-zone blocks query and clears top KPI summary
        eval("go(4)");
        QTRY_COMPARE(s.result("statistics")["state"], "Ready");
        QVERIFY(eval("Object.keys(currentPage.summary).length>0").toBool());
        const auto genBeforeZone = s.result("statistics")["generation"].toString();
        eval("currentPage.scope=1; currentPage.visit({})");
        QTest::qWait(80);
        QCOMPARE(s.result("statistics")["generation"].toString(), genBeforeZone);
        QCOMPARE(eval("Object.keys(currentPage.summary).length").toInt(), 0);
        QVERIFY(eval("currentPage.unsupportedScope").toBool());

        // P0-4: History.qml clears 037 rows immediately when switching to 038 and query fails
        eval("go(3,{deviceId:37})");
        QTRY_COMPARE(eval("currentPage.activeRows.length").toInt(), 1);
        s.fake.mode = FakeState::Failure;
        eval("currentPage.device=38; currentPage.refresh()");
        QTRY_COMPARE(s.result("history")["state"], "Error");
        QCOMPARE(eval("currentPage.activeRows.length").toInt(), 0);
        QVERIFY(!eval("currentPage.snapshotMatches").toBool());
        s.fake.mode = FakeState::Data;

        // P0-5 + 06: More / Heat / Refill / Bench / Predict consume real 06 report cleanly
        eval("openModule(0)");
        QTRY_COMPARE(s.result("extension")["state"], "Ready");
        QTRY_VERIFY(eval("currentPage.loadedModule && currentPage.loadedModule.dataPoints.length===100").toBool());
        QCOMPARE(eval("currentPage.loadedModule.dataPoints[0].value").toDouble(), -100.0);
        QCOMPARE(eval("currentPage.loadedModule.dataPoints[36].value").toDouble(), 100.0);
        QCOMPARE(eval("currentPage.loadedModule.zoneMean(0,[])").toDouble(), -100.0);
        QCOMPARE(eval("currentPage.loadedModule.zoneMean(1,[])").toDouble(), 100.0);

        eval("openModule(1)");
        QTRY_VERIFY(eval("currentPage.loadedModule && currentPage.loadedModule.forecast.length===2").toBool());
        // Idle 001 must NOT appear in default urgent rows and must NOT borrow fleet rate
        QCOMPARE(eval("currentPage.loadedModule.rows.length").toInt(), 1);
        QCOMPARE(eval("currentPage.loadedModule.rows[0].id").toInt(), 37);
        QVERIFY(eval("currentPage.loadedModule.forecast.find(x=>x.id===1).rate === null").toBool());
        QVERIFY(!eval("Number.isFinite(currentPage.loadedModule.forecast.find(x=>x.id===1).early)").toBool());

        eval("openModule(5)");
        QTRY_VERIFY(eval("currentPage.loadedModule && currentPage.loadedModule.counts[3]===1").toBool());

        eval("openModule(3)");
        QTRY_VERIFY(eval("currentPage.loadedModule !== null").toBool());
        QCOMPARE(eval("currentPage.loadedModule.output.length").toInt(), 0);
    }
};

QTEST_MAIN(InteractionTests)
#include "test_interactions.moc"

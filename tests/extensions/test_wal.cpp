#include "fixtures.h"

#include <QtTest>

using namespace fixtures;

namespace {

void committed(const PersistReceipt &receipt)
{
    QVERIFY2(receipt.status == ArchiveStatus::Committed, receipt.detail.c_str());
    QVERIFY(receipt.detail.empty());
}

QJsonObject readReport(const IExtensionProvider &provider, const IDataReadRepository &repo,
                       const HistoryQueryFilter &filter)
{
    const auto bytes = QByteArray::fromStdString(provider.report(repo, filter));
    return QJsonDocument::fromJson(bytes).object();
}

} // namespace

class ExtensionWalTest : public QObject {
    Q_OBJECT

    QString directory;

private slots:
    void init() { QTest::failOnWarning(); }
    void cleanup()
    {
        // A read-only connection closing last may leave WAL sidecars on disk.
        // After both workers exit, QTemporaryDir must be able to release the whole fixture.
        QVERIFY(!directory.isEmpty() && !QFileInfo::exists(directory));
    }
    void persistedWindow();
    void persistedThresholdRules();
    void hundredThousandSamples();
};

void ExtensionWalTest::persistedWindow()
{
    QTemporaryDir dir(QCoreApplication::applicationDirPath() + "/extensions-XXXXXX");
    QVERIFY(dir.isValid());
    directory = dir.path();
    const auto path = dir.filePath("车间 06.sqlite");
    auto repo = createDataRepository(path.toStdString());
    committed(repo->saveRule(lowRule(0, 8, 500000)));
    committed(repo->saveRule(lowRule(37, 2, 600000)));
    committed(repo->commit(point(37, 11, 4000, 798000)));
    committed(repo->commit(point(37, 10, 0)));
    committed(repo->commit(point(37, 12, 5000, 0)));
    committed(repo->commit(point(1, 10, 0, 0)));
    auto other = point(37, 11, 4000, 0);
    other.run_batch_id = otherBatch;
    committed(repo->commit(other));

    auto alarm = alarmEvent(37, UINT64_MAX, 10);
    committed(repo->commit(alarm));
    alarm.reminder_count = 55;
    alarm.phase = AlarmPhase::RecoveredPhysical;
    alarm.ended_utc_ms = 11;
    committed(repo->commit(alarm));
    committed(repo->commit(alarmEvent(37, 1, 12)));
    alarm.run_batch_id = otherBatch;
    committed(repo->commit(alarm));
    QVERIFY(QFileInfo(path + "-wal").size() > 0);

    auto filter = wholeBatch();
    filter.from_utc_ms = 10;
    filter.to_utc_ms = 11;
    auto provider = createExtensionProvider();
    auto report = readReport(*provider, *repo, filter);
    QCOMPARE(report["window"].toObject()["sample_count"].toInt(), 3);
    QCOMPARE(report["coverage"].toObject()["observed_devices"].toInt(), 2);
    const auto heat = deviceRow(report, "heat_map", 37);
    QCOMPARE(heat["sample_count"].toInt(), 2);
    QCOMPARE(heat["latest_sample_seq"].toString(), "11");
    QCOMPARE(heat["alarm_count"].toInt(), 1);
    QCOMPARE(heat["utilization_pct"].toDouble(), 100.0);
    const auto refill = deviceRow(report, "refill_forecast", 37);
    QCOMPARE(refill["threshold_rule_id"].toString(), "5");
    QCOMPARE(refill["threshold_source"].toString(), "device_override");
    QCOMPARE(refill["threshold_mg"].toInt(), 600000);
    QCOMPARE(refill["eta_to_threshold_process_s"].toDouble(), 396.0);
    QCOMPARE(refill["eta_to_empty_process_s"].toDouble(), 1596.0);
    QCOMPARE(deviceRow(report, "refill_forecast", 1)["status"].toString(), "dry");
    qInfo().noquote() << "SQLite refill sample" << QJsonDocument(refill).toJson(QJsonDocument::Compact);

    provider.reset();
    repo->close();
    repo = createDataRepository(path.toStdString());
    provider = createExtensionProvider();
    auto reopened = readReport(*provider, *repo, filter);
    report.remove("generated_utc_ms");
    reopened.remove("generated_utc_ms");
    QCOMPARE(reopened, report);
    QCOMPARE(repo->history(filter).size(), 3u);
    QCOMPARE(repo->alarms(filter).size(), 1u);
    QCOMPARE(repo->rules().size(), 2u);
    filter.device_id = 1;
    const auto single = readReport(*provider, *repo, filter);
    QCOMPARE(single["zones"].toArray().size(), 1);
    QCOMPARE(single["zones"].toArray().first().toObject()["device_id"].toInt(), 1);
    QCOMPARE(single["window"].toObject()["device_id"].toInt(), 1);
    QCOMPARE(single["coverage"].toObject()["configured_devices_hint"].toInt(), 1);
    QCOMPARE(single["coverage"].toObject()["unknown_devices"].toInt(-1), 0);
    filter.device_id = 126;
    const auto empty = readReport(*provider, *repo, filter);
    QCOMPARE(empty["window"].toObject()["device_id"].toInt(), 126);
    QCOMPARE(empty["coverage"].toObject()["configured_devices_hint"].toInt(), 1);
    QCOMPARE(empty["coverage"].toObject()["observed_devices"].toInt(-1), 0);
    QCOMPARE(empty["coverage"].toObject()["unknown_devices"].toInt(), 1);
    provider.reset();
    repo->close();
    repo.reset();
}

void ExtensionWalTest::persistedThresholdRules()
{
    QTemporaryDir dir(QCoreApplication::applicationDirPath() + "/rules-XXXXXX");
    QVERIFY(dir.isValid());
    directory = dir.path();
    const auto path = dir.filePath("rules.sqlite").toStdString();
    auto repo = createDataRepository(path);
    committed(repo->commit(point(37, 1, 0)));
    auto last = point(37, 2, 4000, 798000);
    last.sample.remaining_time_s = 100;
    committed(repo->commit(last));
    committed(repo->saveRule(rateRule(0, 1)));
    committed(repo->saveRule(rateRule(37, 2)));
    auto provider = createExtensionProvider();
    const auto fallback = deviceRow(readReport(*provider, *repo, wholeBatch()), "refill_forecast", 37);
    QCOMPARE(fallback["threshold_source"].toString(), "fallback_default");
    QCOMPARE(fallback["threshold_mg"].toInt(), 500000);
    committed(repo->saveRule(lowRule(0, 1, 500000)));
    provider.reset();
    repo->close();
    repo = createDataRepository(path);
    provider = createExtensionProvider();
    QCOMPARE(repo->rules().size(), 3u);
    const auto report = readReport(*provider, *repo, wholeBatch());
    const auto row = deviceRow(report, "refill_forecast", 37);
    QCOMPARE(row["threshold_rule_id"].toString(), "5");
    QCOMPARE(row["threshold_source"].toString(), "fleet_default");
    QCOMPARE(row["threshold_mg"].toInt(), 500000);
    QCOMPARE(row["eta_to_threshold_process_s"].toDouble(), 596.0);
    QCOMPARE(row["status"].toString(), "ok");
    QCOMPARE(report["zone_summaries"].toArray()[1].toObject()["refill_urgent_count"].toInt(-1), 0);
    provider.reset();
    repo->close();
}

void ExtensionWalTest::hundredThousandSamples()
{
    QTemporaryDir dir(QCoreApplication::applicationDirPath() + "/performance-XXXXXX");
    QVERIFY(dir.isValid());
    directory = dir.path();
    const auto path = dir.filePath("workshop.sqlite");
    auto repo = createDataRepository(path.toStdString());
    committed(repo->saveRule(lowRule(0, 1, 500000)));
    for (std::uint32_t id = 1; id <= 100; ++id) {
        committed(repo->commit(alarmEvent(id, id, 125000)));
        for (std::uint32_t seq = 1; seq <= 1000; ++seq) {
            const auto receipt = repo->commit(benchmarkPoint(id, seq));
            QVERIFY2(receipt.status == ArchiveStatus::Committed, receipt.detail.c_str());
            QVERIFY(receipt.detail.empty());
        }
    }
    QVERIFY(QFileInfo(path + "-wal").size() > 0);
    auto provider = createExtensionProvider();
    auto filter = wholeBatch();
    filter.from_utc_ms = 100050;
    filter.to_utc_ms = 150000;
    QElapsedTimer timer;
    timer.start();
    const auto json = provider->report(*repo, filter);
    const auto elapsedNs = timer.nsecsElapsed();
    qInfo() << "SQLite WAL 100 x 1000 report including repository reads (ms)" << elapsedNs / 1e6;
    const auto report = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
    QCOMPARE(report["window"].toObject()["sample_count"].toInt(), 100000);
    QCOMPARE(report["coverage"].toObject()["valid_telemetry_devices"].toInt(), 100);
    QCOMPARE(report["heat_summary"].toObject()["fleet_median_hotend_c"].toDouble(), 205.505);
    QCOMPARE(report["heat_map"].toArray().size(), 100);
    QCOMPARE(deviceRow(report, "heat_map", 100)["alarm_count"].toInt(), 1);
    QCOMPARE(deviceRow(report, "refill_forecast", 100)["consumption_rate_g_per_process_h"].toDouble(), 72.0);
    provider.reset();
    repo->close();
    repo.reset();
}

QTEST_GUILESS_MAIN(ExtensionWalTest)
#include "test_wal.moc"

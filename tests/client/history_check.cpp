#include "fakes.h"
#include "history_fixture.h"

using namespace client_test;

class HistoryCheck : public QObject {
    Q_OBJECT

private slots:
    void frozenCsvRepositoryOrder_data()
    {
        QTest::addColumn<int>("scenario");
        QTest::newRow("cross-batch ff at 1000 vs 01 at 2000") << 0;
        QTest::newRow("clock rollback seq 9 then 10") << 1;
        QTest::newRow("zero source time with receive fallback") << 2;
    }

    void frozenCsvRepositoryOrder()
    {
        QFETCH(int, scenario);
        auto earlier = mixedHistory().at(1);
        auto later = earlier;
        earlier.run_batch_id = {0x01};
        later.run_batch_id = {0x01};
        if (scenario == 0) later.run_batch_id = {0xff};
        earlier.sample.sample_seq = 9;
        later.sample.sample_seq = 10;
        earlier.sample.sample_real_utc_ms = 2000;
        later.sample.sample_real_utc_ms = scenario == 2 ? 0 : 1000;
        later.sample.recv_real_utc_ms = 1500;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ClientOptions options;
        options.directory = dir.path();
        FakeState fake;
        auto factories = fake.factories();
        factories.repository = [=](const std::string &path) {
            auto repo = createDataRepository(path);
            for (const auto &v : {later, earlier}) {
                if (repo->commit(v).status != ArchiveStatus::Committed)
                    throw std::runtime_error("history seed failed");
            }
            return repo;
        };
        ConsoleBridge bridge(options, std::move(factories));
        bridge.begin();
        QTRY_VERIFY(bridge.ready());
        const QVariantMap filter {{"deviceId", 37}, {"fromUtcMs", "900"}, {"toUtcMs", "2100"}};
        const auto native = dir.filePath("native.csv"), frozen = dir.filePath("frozen.csv");
        QVERIFY(bridge.query("history", filter));
        QTRY_COMPARE(bridge.results()["history"].toMap()["state"], "Ready");
        const auto snapshot = bridge.results()["history"].toMap();
        QCOMPARE(snapshot["rows"].toList().size(), 2);
        QVERIFY(bridge.freezeHistory(snapshot["generation"].toString()));
        QVERIFY(bridge.exportHistory(filter, native));
        QTRY_COMPARE(bridge.results()["exportHistory"].toMap()["state"], "Ready");
        QVERIFY(bridge.exportFrozenHistory(snapshot["generation"].toString(), QUrl::fromLocalFile(frozen)));
        QTRY_COMPARE(bridge.results()["exportHistory"].toMap()["state"], "Ready");
        QFile actual(frozen), expected(native);
        QVERIFY(actual.open(QIODevice::ReadOnly) && expected.open(QIODevice::ReadOnly));
        const auto bytes = expected.readAll();
        QCOMPARE(bytes.split('\n').at(1).split(',').at(2), "9");
        QCOMPARE(bytes.split('\n').at(2).split(',').at(2), "10");
        QCOMPARE(actual.readAll(), bytes);
        qInfo() << QTest::currentDataTag() << "04 CSV byte-for-byte PASS" << bytes.size();
        QSignalSpy closed(&bridge, &ConsoleBridge::closed);
        bridge.requestExit();
        QTRY_COMPARE(closed.size(), 1);
    }

    void realRepositoryCsv()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ClientOptions options;
        options.directory = dir.path();
        FakeState fake;
        auto factories = fake.factories();
        const auto original = mixedHistory();
        factories.repository = [original](const std::string &path) {
            auto repo = createDataRepository(path);
            for (const auto &row : original) {
                if (repo->commit(row).status != ArchiveStatus::Committed) {
                    throw std::runtime_error("Could not seed the isolated history database");
                }
            }
            return repo;
        };
        ConsoleBridge bridge(options, std::move(factories));
        QSignalSpy closed(&bridge, &ConsoleBridge::closed);
        bridge.begin();
        QTRY_VERIFY(bridge.ready());
        const QVariantMap filter {{"batchId", batchHex(original.front().run_batch_id)},
                                  {"deviceId", 37}, {"fromUtcMs", "900"}, {"toUtcMs", "2000"}};
        const QString path = dir.filePath("history.csv");
        QVERIFY(bridge.query("history", filter));
        QVERIFY(bridge.exportHistory(filter, path));
        QTRY_COMPARE(bridge.results()["history"].toMap()["state"], "Ready");
        QTRY_COMPARE(bridge.results()["exportHistory"].toMap()["state"], "Ready");
        verifyHistory(bridge.results()["history"].toMap()["rows"].toList(), original);
        QFile csv(path);
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QCOMPARE(csv.readLine().split(',').size(), 31);
        for (const auto &v : original) {
            const auto line = QString::fromUtf8(csv.readLine()).trimmed();
            QCOMPARE(line.split(','), expectedCells(v));
        }
        QVERIFY(csv.atEnd());
        QVERIFY(csv.seek(0));
        const auto originalBytes = csv.readAll();
        const auto generation = bridge.results()["history"].toMap()["generation"].toString();
        QVERIFY(bridge.freezeHistory(generation));
        QVERIFY(bridge.query("history", {{"deviceId", 38}}));
        QTRY_COMPARE(bridge.results()["history"].toMap()["state"], "Ready");
        QVERIFY(bridge.results()["history"].toMap()["rows"].toList().isEmpty());
        const auto frozen = dir.filePath("frozen.csv");
        QVERIFY(bridge.exportFrozenHistory(generation, QUrl::fromLocalFile(frozen)));
        QTRY_COMPARE(bridge.results()["exportHistory"].toMap()["state"], "Ready");
        QFile snapshot(frozen);
        QVERIFY(snapshot.open(QIODevice::ReadOnly));
        QCOMPARE(snapshot.readAll(), originalBytes);
        qInfo() << "Frozen CSV matches 04 byte-for-byte including BOM, CRLF and all 31 fields";
        bridge.requestExit();
        QTRY_COMPARE(closed.size(), 1);
    }
};

QTEST_MAIN(HistoryCheck)
#include "history_check.moc"

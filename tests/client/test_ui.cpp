#include "console_bridge.h"
#include "stage_graphics.h"
#include "fleet_fonts.h"
#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QtTest>
#include <QMutex>
#include <algorithm>
#include <memory>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace fdm::client;
FLEET_GPU_PREFERENCE

// Offscreen regression of the very same qrc tree as fdm_console. Optional
// development captures are written only to the supplied build directory.
class FrontendTests final : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
    QString capture_ = qEnvironmentVariable("FDM_CAPTURE_DIR");
    bool gpu_ = qEnvironmentVariableIsSet("FDM_TEST_GPU");
    QQuickWindow *window_ = nullptr;
    QQmlApplicationEngine engine_;
    std::unique_ptr<ConsoleBridge> bridge_;
    QStringList diagnostics_;

    QVariant run(const QString &expr)
    {
        QQmlExpression js(engine_.rootContext(), window_->findChild<QObject *>("consolePanel"), expr);
        auto value = js.evaluate();
        if (js.hasError()) QTest::qFail(qPrintable(js.error().toString()), __FILE__, __LINE__);
        return value;
    }
    void grab(const QString &name, int wait = 310)
    {
        QTest::qWait(wait);
        if (!capture_.isEmpty()) {
            const QImage image = window_->grabWindow();
            QVERIFY(!image.isNull());
            QVERIFY(image.save(QDir(capture_).filePath(name + ".png")));
        }
    }

private slots:
    void initTestCase()
    {
        QVERIFY(settings_.isValid());
        QCoreApplication::setOrganizationName("Fleet UI tests");
        QCoreApplication::setApplicationName("Preview");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        QQuickStyle::setStyle("Basic");
        QVERIFY(registerFleetFonts());
        ClientOptions options;
        options.uiPreview = true;
        options.safe2d = selectGraphics(!gpu_);
        QCOMPARE(options.safe2d, !gpu_);
        bridge_ = std::make_unique<ConsoleBridge>(options, Factories{});
        engine_.rootContext()->setContextProperty("bridge", bridge_.get());
        engine_.addImportPath(QCoreApplication::applicationDirPath()+"/../qml");
        connect(&engine_, &QQmlEngine::warnings, this, [this](const QList<QQmlError> &warnings) {
            for (const auto &w : warnings) {
                if (!w.toString().contains("This plugin does not support")) diagnostics_ << w.toString();
            }
        });
        auto path = gpu_ ? "Main.qml" : "Safe2D.qml";
        const auto source = qEnvironmentVariable("FDM_TEST_UI_SOURCE");
        engine_.load(source.isEmpty() ? QUrl(QString("qrc:/console/")+path) :
            QUrl::fromLocalFile(QDir(source).absoluteFilePath(path)));
        window_ = qobject_cast<QQuickWindow *>(engine_.rootObjects().value(0));
        QVERIFY(window_);
        guardSceneGraph(window_, options.safe2d);
        window_->show();
        bridge_->begin();
        if(!capture_.isEmpty()) QVERIFY(QDir().mkpath(capture_));
        window_->resize(qEnvironmentVariableIntValue("FDM_TEST_WIDTH")==1600 ? QSize(1600,900) : QSize(1366,768));
        QTRY_VERIFY(window_->isExposed());
        QTRY_COMPARE(run("board.fleet.count").toInt(),100);
        QVERIFY(!bridge_->ready());
        auto *panel = window_->findChild<QObject *>("consolePanel");
        QVERIFY(panel);
        auto *projection = panel->property("deviceView").value<QObject *>();
        QVERIFY(projection);
        QCOMPARE(projection->property("count").toInt(), 100);
        QCOMPARE(run("workshop.planeView.projectedSample(18)").toString(),
                 run("board.machine(18).sample_seq").toString());
    }

#ifdef Q_MOC_RUN
    void surfaceReview();
    void planeReview();
    void stageReview();
    void stageInteraction();
    void stageTiming();
    void reviewControls();
    void glassInteractions();
    void selectorMotion();
    void themeAndData();
    void barInteractions();
#else
#include "surface_checks.inc"
#include "plane_checks.inc"
#include "stage_checks.inc"
#include "review_checks.inc"
#include "glass_checks.inc"
#include "selector_checks.inc"
#include "theme_checks.inc"
#include "bar_checks.inc"
#endif
    void workshop()
    {
        if (gpu_) {
            QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage === 'stage' && workshop.sceneLoader.item.ready").toBool(), 30000);
            QCOMPARE(run("workshop.planeView.opacity").toDouble(),0.);
            QCOMPARE(run("workshop.sceneLoader.item.cameraMode").toString(),QString("pano"));
            grab("loading", 500);
            grab("ink", 450);
            QTRY_VERIFY_WITH_TIMEOUT(run("!workshop.sceneLoader.item.openingActive").toBool(),6000);
            grab("3d", 340);
            // This is a local preview timing, not a simulator throughput test.
            for (int rate : {100,1000}) {
                run(QString("speedTo(%1)").arg(rate));
                QSignalSpy frames(window_, &QQuickWindow::frameSwapped);
                QElapsedTimer elapsed;
                elapsed.start();
                QTest::qWait(1800);
                qInfo() << "Preview speed" << rate / 100 << "DPR" << window_->devicePixelRatio()
                        << "presentations/s" << 1000.0*frames.count()/elapsed.elapsed();
            }
            run("speedTo(100)");
            run("switchTheme()");
            grab("sun", 780);
            run("switchTheme()");
            QTest::qWait(750);
            run("bridge.selectDevice(18); workshop.focusDevice()");
            grab("close",1700);
            run("bridge.selectDevice(0); workshop.sceneLoader.item.changeScene(true,'pano')");
            grab("dial",4900);
            QTRY_COMPARE(run("workshop.sceneLoader.item.dial").toDouble(),1.);
            run("workshop.sceneLoader.item.changeScene(false,'pano')");
            QTest::qWait(400);
            run("workshop.sceneLoader.item.changeScene(true,'pano')");
            QTest::qWait(450);
            run("workshop.sceneLoader.item.changeScene(false,'pano')");
            QTRY_COMPARE(run("workshop.sceneLoader.item.dial").toDouble(),0.);
            QTest::qWait(1500);
            run("toggleView(0)");
            QTRY_VERIFY_WITH_TIMEOUT(run("workshop.sceneLoader.item.atTop").toBool(), 6000);
            grab("top");
            run("toggleView(0)");
            QTRY_VERIFY(run("workshop.sceneLoader.item.atTop === false").toBool());
            QTRY_VERIFY(run("workshop.sceneLoader.item.cameraMode === 'pano'").toBool());
            run("toggleView(1)");
            QTRY_COMPARE(run("workshop.stage").toString(),QString("plane"));
        }
        grab("plane", 450);
        run("bridge.selectDevice(18)");
        grab("inspector", 430);
        run("workshop.planeView.expand(0)");
        grab("zone", 650);
        QCOMPARE(bridge_->expandedZone(),0);
        run("toggleView(1)");
        QTRY_VERIFY(!run("workshop.planeView.moving").toBool());
        QCOMPARE(bridge_->expandedZone(),-1);
        run("bridge.selectDevice(0)");
        run("switchTheme()");
        window_->resize(1600,900);
        grab("day",760);
        run("switchTheme()");
        QTest::qWait(650);
    }

    void navigation()
    {
        run("go(0)");
        if (run("display3d").toBool()) run("toggleView(1)");
        QTRY_COMPARE(run("workshop.stage").toString(),QString("plane"));
        window_->resize(1366,768);
        QTest::qWait(380);
        const auto zone = run("workshop.planeView.zoneItem(0)").value<QQuickItem *>();
        QVERIFY(zone);
        const QPoint center = zone->mapToScene(zone->boundingRect().center()).toPoint();
        QTest::mouseMove(window_, center);
        QTRY_VERIFY(zone->scale() > 1);
        QTest::mouseClick(window_, Qt::LeftButton, {}, center);
        QTRY_COMPARE(bridge_->selectedDevice(), 13u);
        QCOMPARE(bridge_->expandedZone(), -1);
        QTest::qWait(320);
        const auto border = zone->mapToScene(QPointF(4, zone->height() / 2)).toPoint();
        QTest::mouseClick(window_, Qt::LeftButton, {}, border);
        QTRY_COMPARE(bridge_->expandedZone(),0);
        QTest::qWait(150);
        QTest::keyClick(window_,Qt::Key_Escape);
        QTRY_COMPARE(bridge_->expandedZone(),-1);
        QTRY_VERIFY(!run("workshop.planeView.moving").toBool());
        run("bridge.selectDevice(0)");
        QTest::qWait(300);
        run("workshop.planeView.expand(2)");
        QTest::qWait(520);
        if(gpu_){
            run("toggleView(0)");
            QTRY_COMPARE(bridge_->expandedZone(),-1);
            QTRY_COMPARE(run("workshop.stage").toString(),QString("stage"));
            QTRY_COMPARE(run("workshop.sceneLoader.item.cameraMode").toString(),QString("pano"));
        } else {
            run("toggleView(1)");
            QTRY_COMPARE(bridge_->expandedZone(),-1);
            QVERIFY(!run("workshop.sceneLoader.item !== null").toBool());
        }
        run("go(6)");
        QCOMPARE(run("module").toInt(),0);
        run("openModule(3)");
        run("go(0)");
        run("go(6)");
        QCOMPARE(run("module").toInt(),3);
    }

    void previewControls()
    {
        run("go(0)");
        run("bridge.selectDevice(37)");
        const int actions=run("board.commands.length").toInt();
        run("action(1,37,{fault:32},'commands')");
        QTRY_VERIFY(run("locked").toBool());
        run("actionPopup.submit()");
        QTRY_COMPARE(run("board.commands.length").toInt(),actions+1);
        QVERIFY(run("!!(board.machine(37).active_fault_mask & 32)").toBool());
        QVERIFY(bridge_->confirmation().isEmpty());
        QVERIFY(bridge_->commands()->rowCount()==0);
        for (int scenario=0;scenario<7;scenario++) {
            run(QString("board.setScenario(%1)").arg(scenario));
            QCOMPARE(run("board.canControl").toBool(),scenario==0||scenario==4);
        }
        run("board.setScenario(0)");
        run("bridge.selectDevice(0)");
    }

    void historyAndActions()
    {
        run("go(3,{deviceId:18})");
        QTRY_VERIFY(run("currentPage.activeRows.length>0").toBool());
        run("currentPage.zoom(.7,.5)");
        QVERIFY(!run("currentPage.live").toBool());
        const auto end=run("currentPage.end");
        run("board.advancePreview()");
        QCOMPARE(run("currentPage.end"),end);
        run("currentPage.setTime(1)");
        QVERIFY(run("currentPage.live").toBool());
        run("historyFor(board.alarms[0])");
        QCOMPARE(run("currentPage.batch").toString(),run("board.alarms[0].batchId").toString());
        // The selector and histogram tests can leave the filter set to all
        // records. Only the unacknowledged list loses an acknowledged row.
        run("go(1,{deviceId:0})");
        QCOMPARE(run("currentPage.ack").toInt(),1);
        QTRY_VERIFY(run("currentPage.list.length>0").toBool());
        const int before=run("currentPage.list.length").toInt();
        run("currentPage.acknowledge([currentPage.list[0]])");
        QTRY_COMPARE(run("currentPage.list.length").toInt(),before-1);
        run("board.setScenario(0)");
        run("go(2,{deviceId:37})");
        QCOMPARE(run("currentPage.device").toInt(),37);
        run("go(5)");
        const int version=run("currentPage.r.ruleVersion").toInt();
        run("currentPage.bound += 100");
        run("currentPage.save()");
        QCOMPARE(run("currentPage.r.ruleVersion").toInt(),version+1);
        run("board.setScenario(0)");
        run("go(0)");
        QTest::qWait(300);
    }

    void isolatedExport()
    {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        auto path=output.filePath("报警样本.csv");
        const auto rows=bridge_->previewData().value("alarms").toList().mid(0,2);
        QCOMPARE(rows.size(),2);
        QVERIFY(bridge_->exportPreview(QUrl::fromLocalFile(path), "alarms", rows));
        QVERIFY(!bridge_->exportPreview(QUrl::fromLocalFile(path), "alarms", rows));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes=file.readAll();
        QCOMPARE(bytes.count("simulated_preview,"), 2);
        QVERIFY(!bridge_->exportPreview(QUrl::fromLocalFile(output.filePath("bad.csv")),
                                       "history", {QVariantMap{{"sample_seq", "=1+1"}}}));
    }

    void pages()
    {
        // R4 preview keeps finite intervals even for a dry fault. Only a job
        // shortage changes the interval color, irrespective of the rule.
        run("board.setScenario(0); board.paused=true; openModule(1)");
        QTRY_VERIFY(run("currentPage.loadedModule?.forecast?.length===100").toBool());
        const QString refill = "currentPage.loadedModule.";
        QVERIFY(run(refill+"forecast.some(r=>r.id===29 && r.grams<500 && !r.short)").toBool());
        QVERIFY(run(refill+"forecast.some(r=>r.id===61 && r.dry && Number.isFinite(r.early) && r.early<8)").toBool());
        QCOMPARE(run(refill+"counts.reduce((a,b)=>a+b,0)").toInt(),
                 run(refill+"forecast.filter(r=>r.early>=0 && r.early<8).length").toInt());
        QVERIFY(run("currentPage.loadedModule.intervalVisible(currentPage.loadedModule.forecast.find(r=>r.id===61))").toBool());
        auto *module = run("currentPage.loadedModule").value<QObject *>();
        QVERIFY(module);
        QQmlExpression colors(qmlContext(module), module,
            "intervalColor(forecast.find(r=>r.id===29))===Theme.fill && "
            "taskColor(forecast.find(r=>r.id===29))===Theme.ink2");
        QVERIFY2(colors.evaluate().toBool(), qPrintable(colors.error().toString()));
        qInfo() << "R4 refill 029 fill/ink2 and 061 finite interval counted";
        run("board.paused=false");
        for (int page=1;page<=6;++page) {
            run(QString("go(%1)").arg(page));
            grab(QString("page%1").arg(page));
            QVERIFY(run("!!currentPage").toBool());
            QCOMPARE(run("page").toInt(),page);
        }
        for (int i=0;i<8;++i) {
            run(QString("openModule(%1)").arg(i));
            grab(QString("more%1").arg(i), i==7 && gpu_ ? 3500 : 340);
            QCOMPARE(run("currentPage.index").toInt(),i);
            QTRY_VERIFY(run("currentPage.loadedModule !== null").toBool());
        }
        run("go(0)");
        run("go(6)");
        QCOMPARE(run("module").toInt(),7);
        run("go(0)");
        QTest::qWait(300);
    }

    void cleanupTestCase()
    {
#ifdef Q_OS_WIN
        QVERIFY(!GetModuleHandleW(L"Qt6Quick3D.dll"));
        if (!gpu_) QVERIFY(!GetModuleHandleW(L"fleetstage3d.dll"));
#endif
        if(window_) { delete window_; window_=nullptr; }
        QVERIFY2(diagnostics_.isEmpty(),qPrintable(diagnostics_.mid(0,6).join('\n')));
    }
};

QTEST_MAIN(FrontendTests)
#include "test_ui.moc"

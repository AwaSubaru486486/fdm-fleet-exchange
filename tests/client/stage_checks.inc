// Opt-in cases included in FrontendTests. Keep capture and timing separate:
// grabWindow() forces a synchronous readback.
void stageReview()
{
    if (qEnvironmentVariableIntValue("FDM_STAGE_REVIEW") != 1) return;
    const QString stem = QString::number(window_->width()) + '-';
    run("go(0); bridge.selectDevice(0)");
    if (!gpu_) {
        QCOMPARE(window_->rendererInterface()->graphicsApi(), QSGRendererInterface::Software);
        run("toggleView(0); workshop.focusDevice()");
        QTRY_VERIFY(run("!display3d && !live3d && !workshop.sceneLoader.item").toBool());
        run("bridge.selectDevice(0); workshop.planeView.collapse()");
        QTRY_VERIFY(!run("workshop.planeView.moving").toBool());
        grab(stem + "safe-plane", 170);
        for (int i = 0; i < 8; ++i) {
            run(QString("openModule(%1)").arg(i));
            QTRY_VERIFY(run("currentPage && currentPage.loadedModule !== null").toBool());
            QTest::qWait(235);
#ifdef Q_OS_WIN
            QVERIFY(!GetModuleHandleW(L"fleetstage3d.dll"));
            QVERIFY(!GetModuleHandleW(L"fleetgeometry.dll"));
            QVERIFY(!GetModuleHandleW(L"Qt6Quick3D.dll"));
#endif
            QVERIFY(!run("workshop.sceneLoader.item !== null").toBool());
        }
        grab(stem + "safe-dial", 60);
        run("go(0)");
        return;
    }

    QCOMPARE(window_->rendererInterface()->graphicsApi(), QSGRendererInterface::OpenGL);
    if (!run("display3d").toBool()) run("toggleView(0)");
    QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage === 'stage' && workshop.sceneLoader.item.ready").toBool(), 30000);
    const QString s = "workshop.sceneLoader.item.";
    auto *stage = run("workshop.sceneLoader.item").value<QObject *>();
    QVERIFY(stage);
    auto *rig = run("workshop.sceneLoader.item.rigControl").value<QObject *>();
    QVERIFY(rig);
    if (stage->property("openingActive").toBool()) {
        const double progress=stage->property("drawing").toDouble();
        const auto startPose=run("JSON.stringify("+s+"rigControl.pose())").toString();
        QElapsedTimer elapsed;
        elapsed.start();
        QTRY_VERIFY_WITH_TIMEOUT(!stage->property("openingActive").toBool(),9000);
        qInfo()<<"Fixed-camera reveal, initial fraction"<<progress<<"remaining ms"<<elapsed.elapsed();
        QVERIFY(elapsed.elapsed()>5000*(1-progress)-300);
        QVERIFY(run(s+"rigControl.pose().every((v,i)=>Math.abs(v-"+
                    startPose+"[i])<1e-6)").toBool());
    }
    QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(), 8000);
#ifdef Q_OS_WIN
    QVERIFY(GetModuleHandleW(L"fleetstage3d.dll"));
    QVERIFY(!GetModuleHandleW(L"fleetgeometry.dll"));
    QVERIFY(!GetModuleHandleW(L"Qt6Quick3D.dll"));
#endif
    qInfo() << "Visual review" << window_->size() << "DPR" << window_->devicePixelRatio()
            << "tier" << stage->property("tier").toInt();
    // Compare actual laid-out card centres against the 100 projected deck
    // positions in logical pixels, independently of the camera's topMap().
    const auto alignment = QStringLiteral(R"JS(
        (function() {
            const plane = workshop.planeView, rig = workshop.sceneLoader.item.rigControl
            let seen = new Set(), peak = 0
            for (let z = 0; z < 4; ++z) {
                const list = plane.zoneItem(z).surface.children
                for (let j = 0; j < list.length; ++j) {
                    const item = list[j]
                    const i = item.device_id - 1
                    if (!(i >= 0 && i < 100) || Math.floor(i/25) !== z) continue
                    const x = (z % 2 ? 7.31 : -7.31) + (i % 5 - 2) * 2.3
                    const w = (z > 1 ? 5.16 : -5.16) + (Math.floor(i%25/5) - 2) * 1.5
                    const p = rig.project(x, .07, w)
                    const q = item.mapToItem(plane, item.width/2, item.height/2)
                    peak = Math.max(peak, Math.hypot(p.x - q.x, p.y - q.y))
                    seen.add(i)
                }
            }
            return seen.size === 100 ? peak : -1
        })()
    )JS");
    for (int day = 0; day <= 1; ++day) {
        const QString suffix = stem + (day ? "light-" : "dark-");
        if (run("prefs.night").toBool() == bool(day)) run("switchTheme()");
        grab(suffix + "3d-pano", 850);
        const double fitted=rig->property("focusDistance").toDouble();
        run(s+"rigControl.zoomAt((width+workshop.leftInset)/2,workshop.height/2,10)");
        QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(),3500);
        const double limit=rig->property("focusDistance").toDouble();
        qInfo()<<"Panorama and wheel limit in metres"<<fitted<<limit;
        QVERIFY(limit>=fitted-.01 && limit<=qMax(64.,fitted)+.01);
        grab(suffix+"3d-limit",150);
        run(s+"pano(0)");
        run("toggleView(0)");
        QTRY_VERIFY_WITH_TIMEOUT(stage->property("atTop").toBool(), 6500);
        grab(suffix + "3d-top", 140);
        const auto score = run(alignment);
        QVERIFY(score.isValid());
        qInfo() << "100 bay centres: peak logical pixel error" << score.toDouble();
        QVERIFY(score.toDouble() >= 0 && score.toDouble() <= 1.0);
        run("toggleView(0)");
        QTRY_VERIFY_WITH_TIMEOUT(run(s + "cameraMode === 'pano' && " + s + "rigControl.settled").toBool(), 6000);
        // Match the original close and fault reference camera targets.
        for (int id : {66, 18}) {
            run(QString("bridge.selectDevice(%1); workshop.focusDevice()").arg(id));
            QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(), 7000);
            QCOMPARE(bridge_->selectedDevice(), unsigned(id));
            QCOMPARE(rig->property("focusedId").toInt(), id);
            grab(suffix + (id == 66 ? "3d-close" : "3d-fault"), 260);
        }
        run("bridge.selectDevice(0); workshop.home()");
        QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(), 6500);
        QTest::qWait(300);
        // Sample invariants before each scene graph sync. Keep the image files
        // in memory until the camera is stationary to avoid file I/O in motion.
        for (bool entering : {true, false}) {
            const QString direction = entering ? "to-dial-" : "to-hall-";
            int blending = 0, forming = 0, overlap = 0, misplaced = 0;
            QObject scope;
            connect(window_, &QQuickWindow::afterAnimating, &scope, [&] {
                const double d = stage->property("dial").toDouble();
                const double b = stage->property("blend").toDouble();
                if (d > 0.00001 && d < 0.99999) ++forming;
                if (d > 0.00001 && b < 0.99999) ++overlap;
                if (b > 0.00001 && b < 0.99999) {
                    ++blending;
                    if (!stage->property("atTop").toBool()) ++misplaced;
                }
            });
            run(s + (entering ? "changeScene(true,'pano')" : "changeScene(false,'pano')"));
            QElapsedTimer deadline;
            deadline.start();
            QList<QPair<QString, QImage>> frames;
            int next = 0;
            bool handoff = false, done = false;
            do {
                QTest::qWait(12);
                const double d = stage->property("dial").toDouble();
                const double b = stage->property("blend").toDouble();
                const double progress = entering ? d : 1 - d;
                if (!capture_.isEmpty()) {
                    if (!handoff && b >= .15 && b <= .85) {
                        frames.append(qMakePair(suffix + direction + "handoff", window_->grabWindow()));
                        handoff = true;
                    }
                    if (next < 3 && progress >= .2 + next * .3 && progress < 1.) {
                        frames.append(qMakePair(suffix + direction + QString::number(20 + next * 30), window_->grabWindow()));
                        ++next;
                    }
                }
                done = progress >= .999999 && (entering ? b >= .999999 : b <= .000001)
                    && rig->property("settled").toBool()
                    && (entering || stage->property("cameraMode").toString() == "pano");
            } while (!done && deadline.elapsed() < 15000);
            qInfo() << direction << "blend frames" << blending << "morph frames" << forming
                    << "mixed scenes" << overlap << "off-axis handoff" << misplaced;
            for (const auto &frame : frames) {
                QVERIFY(!frame.second.isNull());
                QVERIFY(frame.second.save(QDir(capture_).filePath(frame.first + ".png")));
            }
            QVERIFY(done);
            QVERIFY(blending > 0 && forming > 0);
            QCOMPARE(overlap, 0);
            QCOMPARE(misplaced, 0);
            if (entering) grab(suffix + "dial", 350);
            else grab(suffix + "hall-return", 180);
        }
        run("switchTheme()");
        grab(suffix + "theme-early", 80);
        grab(suffix + "theme-mid", 125);
        QTest::qWait(650);
    }

    // The first frame of either handoff must retain the actual camera.
    for (int mode : {0, 1}) {
        run(s + "rigControl.fly({az:1.06,el:.69,dist:40},0)");
        const auto az = run(s + "rigControl.pose()[4]").toDouble();
        QVERIFY(qAbs(az - 1.06) < .001);
        run(QString("toggleView(%1)").arg(mode));
        QVERIFY(qAbs(run(s + "rigControl.pose()[4]").toDouble() - az) < .001);
        if (mode == 0) {
            QTRY_VERIFY_WITH_TIMEOUT(stage->property("atTop").toBool(), 5000);
            run("toggleView(0)");
        } else {
            QTRY_COMPARE_WITH_TIMEOUT(run("workshop.stage").toString(), QString("plane"), 6000);
            grab(stem + "dark-plane", 200);
            run("workshop.planeView.expand(2)");
            QTRY_VERIFY(!run("workshop.planeView.moving").toBool());
            run("toggleView(0)");
            QCOMPARE(run("workshop.stage").toString(), QString("collapse"));
            QTRY_COMPARE_WITH_TIMEOUT(run("workshop.stage").toString(), QString("stage"), 6500);
            QCOMPARE(bridge_->expandedZone(), -1);
        }
        QTRY_VERIFY_WITH_TIMEOUT(run(s + "cameraMode === 'pano' && " + s + "rigControl.settled").toBool(), 6000);
    }

    run(s + "changeScene(true,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(stage->property("dial").toDouble() > .23, 7500);
    run(s + "changeScene(false,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(stage->property("dial").toDouble() < .12, 4000);
    run(s + "changeScene(true,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(stage->property("dial").toDouble() > .32, 4000);
    run(s + "changeScene(false,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(stage->property("blend").toDouble() == 0. && rig->property("settled").toBool(), 6500);
    QTest::qWait(450);
    QCOMPARE(stage->property("dial").toDouble(), 0.);
    QCOMPARE(stage->property("blend").toDouble(), 0.);
    QCOMPARE(stage->property("cameraMode").toString(), QString("pano"));
    run("go(1)");
    QTest::qWait(420);
    QVERIFY(!stage->property("running").toBool());
    run("go(0)");
    QTRY_VERIFY(stage->property("running").toBool());
}

void stageTiming()
{
    if (!gpu_ || qEnvironmentVariableIntValue("FDM_STAGE_REVIEW") != 1) return;
    window_->requestActivate();
    run("go(0); bridge.selectDevice(0)");
    if (!run("display3d").toBool()) run("toggleView(0)");
    QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage === 'stage' && workshop.sceneLoader.item.ready && !workshop.sceneLoader.item.openingActive").toBool(), 30000);
    auto *stage = run("workshop.sceneLoader.item").value<QObject *>();
    auto *rig = run("workshop.sceneLoader.item.rigControl").value<QObject *>();
    QVERIFY(stage && rig);
    QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(), 8000);
    QTRY_VERIFY_WITH_TIMEOUT(!stage->property("throttled").toBool(), 5000);
    const int requested = qEnvironmentVariableIntValue("FDM_STAGE_TIMING_MS");
    const int steady = requested > 0 ? qBound(2000, requested, 120000) : 6000;
    qInfo() << "Window presentation benchmark" << window_->size()
            << "DPR" << window_->devicePixelRatio() << "steady sample ms" << steady;
    // DirectConnection measures swap timestamps before they pass through the
    // GUI queue. Copy the sample series only once the measurement has ended.
    struct Series {
        QElapsedTimer clock;
        QMutex mutex;
        QList<qint64> times;
    };
    QByteArray csv("phase,swap_index,elapsed_ns,interval_ns\n");
    auto sample = [&](const QString &phase, int duration, const QString &action = {}) {
        auto data = std::make_shared<Series>();
        data->times.reserve(4096);
        const auto initialTier = stage->property("tier").toInt();
        data->clock.start();
        auto connection = connect(window_, &QQuickWindow::frameSwapped, this, [data] {
            const qint64 time = data->clock.nsecsElapsed();
            QMutexLocker guard(&data->mutex);
            data->times.append(time);
        }, Qt::DirectConnection);
        if (!action.isEmpty()) run(action);
        QEventLoop loop;
        QTimer::singleShot(duration, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        loop.exec();
        const auto wallNs = data->clock.nsecsElapsed();
        disconnect(connection);
        QList<qint64> times;
        {
            QMutexLocker guard(&data->mutex);
            times = data->times;
        }
        QVERIFY2(times.size() > 3, qPrintable(phase + " has too few window swaps"));
        QList<qint64> deltas;
        int overBudget = 0, over33 = 0, over50 = 0;
        for (qsizetype i = 0; i < times.size(); ++i) {
            const qint64 dt = i == 0 ? 0 : times[i] - times[i-1];
            csv += phase.toUtf8() + ',' + QByteArray::number(i) + ',' + QByteArray::number(times[i]) +
                   ',' + QByteArray::number(dt) + '\n';
            if (!i) continue;
            deltas.append(dt);
            overBudget += dt > 16666667;
            over33 += dt > 33333333;
            over50 += dt > 50000000;
        }
        std::sort(deltas.begin(), deltas.end());
        const auto ms = [&deltas](int percentile) {
            return deltas[(percentile * deltas.size() + 99) / 100 - 1] / 1e6;
        };
        qInfo().nospace() << "PRESENT " << phase << " count=" << times.size()
            << " fps=" << 1e9 * times.size() / wallNs
            << " first_ms=" << times.first()/1e6
            << " p50_ms=" << ms(50) << " p95_ms=" << ms(95) << " p99_ms=" << ms(99)
            << " max_ms=" << ms(100) << " >16.67ms=" << overBudget
            << " >33.33ms=" << over33 << " >50ms=" << over50
            << " tier=" << initialTier << "->" << stage->property("tier").toInt()
            << " scene_fps_at_end=" << stage->property("fps").toDouble();
    };
    QTest::qWait(650);
    sample("pano-1x", steady);
    run("speedTo(1000)");
    sample("pano-10x", steady);
    run("speedTo(100)");
    sample("turn",1600,"workshop.sceneLoader.item.rigControl.fly({az:1.06,el:.69,dist:40},1500)");
    sample("zoom",1400,"workshop.sceneLoader.item.rigControl.zoomAt(width/2,workshop.height/2,.64)");
    run("workshop.home()");
    QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(),6500);
    sample("theme",800,"switchTheme()");
    sample("theme-return",800,"switchTheme()");
    sample("approach",1350,"workshop.selectFromPanel(66)");
    sample("focus",1450,"workshop.focusDevice()");
    QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(), 6500);
    QTest::qWait(350);
    sample("close", steady);
    run("bridge.selectDevice(0); workshop.home()");
    QTRY_VERIFY_WITH_TIMEOUT(rig->property("settled").toBool(), 6500);
    QTest::qWait(350);
    sample("hall-to-dial", 5100, "workshop.sceneLoader.item.changeScene(true,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(stage->property("dial").toDouble() == 1. && rig->property("settled").toBool(), 6500);
    sample("dial", steady);
    sample("dial-to-hall", 4100, "workshop.sceneLoader.item.changeScene(false,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(stage->property("blend").toDouble() == 0. && rig->property("settled").toBool(), 6500);
    if (!capture_.isEmpty()) {
        QFile results(QDir(capture_).filePath("window-intervals.csv"));
        QVERIFY(results.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(results.write(csv), csv.size());
    }
}

// Exercise the point where the GPU's projected geometry meets the mouse surface.
// No screenshot matching or synthetic device selection is used for the clicks.
void stageInteraction()
{
    if (!gpu_ || qEnvironmentVariableIntValue("FDM_STAGE_REVIEW")!=1) return;
    const QString s="workshop.sceneLoader.item.";
    window_->requestActivate();
    run("go(0);bridge.selectDevice(0)");
    if (!run("display3d").toBool()) run("toggleView(0)");
    QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && "+s+"ready && "+s+"rigControl.settled").toBool(),30000);
    auto *item=run("workshop.sceneLoader.item").value<QQuickItem*>();
    QVERIFY(item);
    if (item->property("openingActive").toBool()) {
        QTest::mouseClick(window_,Qt::RightButton,{},item->mapToScene(item->boundingRect().center()).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(!item->property("openingActive").toBool(),800);
        QCOMPARE(run(s+"cameraMode").toString(),QString("pano"));
    }
    auto hit=[&](double x,double y,double z) {
        const auto expr=s+QString("rigControl.project(%1,%2,%3)").arg(x).arg(y).arg(z);
        const auto p=run(expr).value<QVector3D>();
        return item->mapToScene(QPointF(p.x(),p.y())).toPoint();
    };
    run("toggleView(0)");
    QTRY_VERIFY_WITH_TIMEOUT(run(s+"atTop").toBool(),5000);
    // Machine 66, row four, column one in the southwest zone.
    constexpr double x=-7.31-4.60-.44,z=5.16+1.5;
    const auto top=hit(x,.7,z);
    QTest::mouseClick(window_,Qt::LeftButton,{},top);
    QTRY_COMPARE(bridge_->selectedDevice(),66u);
    QTRY_COMPARE(run(s+"cameraMode").toString(),QString("approach"));
    QTRY_VERIFY_WITH_TIMEOUT(run(s+"rigControl.settled").toBool(),5000);
    const double focus=run(s+"rigControl.focusDistance").toDouble();
    QVERIFY(focus>12. && focus<23.);
    grab("single-click",150);
    // Repeated outward wheel events at either limit must stay in the panel.
    for(const QPoint &point:{QPoint(31,window_->height()/2),QPoint(window_->width()-80,window_->height()/2)}) {
        for(int sign:{1,-1}) {
            for(int repeat=0;repeat<5;++repeat) {
                QWheelEvent wheel(point,window_->mapToGlobal(point),QPoint(),QPoint(0,sign*1200),
                                  Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QCoreApplication::sendEvent(window_,&wheel);
            }
            QTest::qWait(180);
            QCOMPARE(run(s+"cameraMode").toString(),QString("approach"));
            QVERIFY(std::abs(run(s+"rigControl.focusDistance").toDouble()-focus)<.01);
        }
    }
    run("workshop.focusDevice()");
    QTRY_VERIFY_WITH_TIMEOUT(run(s+"rigControl.settled").toBool(),6000);
    QTest::qWait(450);
    const auto door=hit(x,.72,z+.47);
    QTest::mouseClick(window_,Qt::LeftButton,{},door);
    QTRY_VERIFY(run(s+"door>.98").toBool());
    grab("door-open",650);
    // Positions are points on the mesh transformed independently of the picker.
    auto leaf=[&](double u,double v,double depth=.463) {
        const auto angle=item->property("door").toDouble()*1.92;
        return hit(x-.452+(u+.452)*qCos(angle)-(depth-.472)*qSin(angle),.07+v,
                   z+.472+(u+.452)*qSin(angle)+(depth-.472)*qCos(angle));
    };
    auto part=[&](const QPoint &p) {
        const auto local=item->mapFromScene(p);
        return run(QString("(function(h){return h.rigControl.hitTarget(%1,%2,h.occluded,h.door).part})(workshop.sceneLoader.item)")
                   .arg(local.x()).arg(local.y())).toString();
    };
    const auto frame=leaf(.438,.83,.47);
    const auto grip=leaf(.385,.64,.493);
    const auto glass=leaf(.09,.58);
    QCOMPARE(part(glass),QString("door"));
    QCOMPARE(part(frame),QString("door"));
    QCOMPARE(part(grip),QString("door"));
    QVERIFY(part(door)!="door");
    QVERIFY(part(leaf(.54,.83))!="door");
    QVERIFY(item->mapFromScene(grip).x()>run("workshop.leftInset").toDouble());
    auto clickPart=[&](const QPoint &p) {
        QTest::mouseClick(window_,Qt::LeftButton,{},p);
        QCOMPARE(bridge_->selectedDevice(),66u);
        QCOMPARE(run(s+"cameraMode").toString(),QString("focus"));
    };
    clickPart(door); // The old closed-door position is now an empty aperture.
    QCOMPARE(item->property("door").toDouble(),1.);
    clickPart(glass);
    QTRY_COMPARE(item->property("door").toDouble(),0.);
    grab("door-reclosed",140);
    clickPart(door);
    QTRY_COMPARE(item->property("door").toDouble(),1.);
    clickPart(leaf(.385,.64,.493));
    QTRY_COMPARE(item->property("door").toDouble(),0.);
    clickPart(door);
    QTRY_VERIFY(item->property("door").toDouble()>.06);
    clickPart(leaf(0,.7)); // reverse in flight, with no double-click zoom
    QTRY_COMPARE(item->property("door").toDouble(),0.);
    clickPart(door);
    QTRY_COMPARE(item->property("door").toDouble(),1.);
    QTest::mouseClick(window_,Qt::LeftButton,{},hit(x+1.08,.37,z-.16));
    QTRY_COMPARE(run(s+"spoolId").toInt(),66);
    QTRY_VERIFY(run(s+"spool>.90").toBool());
    QTest::mouseClick(window_,Qt::LeftButton,{},hit(x,.265,z+.18));
    QTRY_COMPARE(run(s+"bedId").toInt(),66);
    QTest::mousePress(window_,Qt::LeftButton,{},glass);
    QTest::mouseMove(window_,glass+QPoint(26,8),30);
    QTest::mouseRelease(window_,Qt::LeftButton,{},glass+QPoint(26,8));
    QTRY_VERIFY(run(s+"rigControl.settled").toBool());
    QCOMPARE(item->property("door").toDouble(),1.);
    QCOMPARE(part(leaf(.438,.83,.47)),QString("door"));
    clickPart(leaf(.438,.83,.47));
    QTRY_COMPARE(item->property("door").toDouble(),0.);
    run("bridge.selectDevice(0);"+s+"changeScene(true,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(run(s+"phase==='idle' && "+s+"dial===1").toBool(),9000);
    const auto tower=hit(0,5,0);
    QTest::mouseMove(window_,tower);
    QTRY_VERIFY(run(s+"mark!==null").toBool());
    QTest::mouseClick(window_,Qt::LeftButton,{},tower);
    QTRY_VERIFY(run(s+"pinned!==null").toBool());
    QTest::keyClick(window_,Qt::Key_Escape);
    QTRY_VERIFY(run(s+"pinned===null").toBool());
    run("toggleView(1)");
    QTRY_COMPARE_WITH_TIMEOUT(run("workshop.stage").toString(),QString("plane"),8500);
    run("toggleView(0)");
    QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && "+s+"rigControl.settled").toBool(),6000);
    run("switchTheme()");
    QTest::qWait(145);
    run("switchTheme()");
    QTest::qWait(740);
    QVERIFY(run("prefs.night && "+s+"phase==='idle'").toBool());
    // Change focus in the middle of flight, then interrupt motion with a manual orbit.
    run("bridge.selectDevice(18); workshop.focusDevice()");
    QTest::qWait(225);
    run("bridge.selectDevice(33); workshop.focusDevice()");
    QTest::qWait(280);
    run(s+"rigControl.grab(); "+s+"rigControl.turnBy(-1200,0)");
    QTest::qWait(620);
    QVERIFY(run(s+"rigControl.pose()[4] <= Math.PI/2+.001").toBool());
    run("bridge.selectDevice(0); workshop.home()");
    QTRY_VERIFY(run(s+"rigControl.settled").toBool());
    run(s+"startTour('zones')");
    QTest::qWait(170);
    run(s+"stopTour();workshop.home()");
    QTRY_VERIFY(run(s+"rigControl.settled").toBool());
    run("workshop.openZone(0);workshop.openZone(1)");
    QTRY_COMPARE_WITH_TIMEOUT(bridge_->expandedZone(),1,6000);
    QTRY_VERIFY(!run("workshop.planeView.moving").toBool());
    run("toggleView(0)");
    QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && "+s+"rigControl.settled").toBool(),6000);
    run("openModule(7)");
    QTRY_VERIFY_WITH_TIMEOUT(run("currentPage.loadedModule && currentPage.loadedModule.children[0].item && currentPage.loadedModule.children[0].item.ready").toBool(),15000);
    QTRY_VERIFY_WITH_TIMEOUT(run("currentPage.loadedModule.children[0].item.dial===1").toBool(),6000);
    QVERIFY(!run(s+"running").toBool());
    const auto clock=run(s+"clock").toDouble();
    QTest::qWait(370);
    QCOMPARE(run(s+"clock").toDouble(),clock);
    run("go(0)");
    QTRY_VERIFY(run(s+"running").toBool());
    run("prefs.motion=false;"+s+"changeScene(true,'pano')");
    QTRY_VERIFY(run(s+"phase==='idle' && "+s+"dial===1 && "+s+"blend===1").toBool());
    run(s+"changeScene(false,'pano');prefs.motion=true");
    QTRY_VERIFY(run(s+"phase==='idle' && "+s+"dial===0 && "+s+"blend===0").toBool());
    qInfo() << "STAGE_INTERACTION moving door, camera and interrupted transitions complete";
}

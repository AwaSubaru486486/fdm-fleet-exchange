// Optional on-device checks for the review, run against the packaged QML tree.
void reviewControls()
{
    if (qEnvironmentVariableIntValue("FDM_POLISH") != 1) return;
    const auto priorModule=run("module").toInt();
    auto find = [this](const QString &name) {
        auto visit = [&](auto &&self, QQuickItem *obj) -> QQuickItem * {
            if (obj->objectName() == name) return obj;
            for (auto *child : obj->childItems())
                if (auto *target = self(self,child)) return target;
            return nullptr;
        };
        return visit(visit,window_->contentItem());
    };
    auto center = [](QQuickItem *item) {
        return item->mapToScene(item->boundingRect().center()).toPoint();
    };
    auto click = [&](const QString &name) {
        auto *item = find(name);
        QVERIFY2(item && item->isVisible(), qPrintable(name));
        QTest::mouseClick(window_,Qt::LeftButton,{},center(item));
    };
    run("go(0);bridge.selectDevice(0);prefs.left=1");
    if (gpu_) {
        if (!run("display3d").toBool()) run("toggleView(0)");
        QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && !workshop.sceneLoader.item.openingActive").toBool(),30000);
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows") {
            QVERIFY(window_->property("frameController").value<QObject *>());
            const auto handle = reinterpret_cast<HWND>(window_->winId());
            const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
            QVERIFY((style & WS_OVERLAPPEDWINDOW) == WS_OVERLAPPEDWINDOW);
            QVERIFY(!(style & WS_POPUP));
            auto *controls = find("captionControls");
            QVERIFY(controls && controls->isVisible());
            auto hit = [&](QPoint position) {
                POINT p {qRound(position.x() * window_->devicePixelRatio()),
                         qRound(position.y() * window_->devicePixelRatio())};
                ClientToScreen(handle, &p);
                return SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
            };
            QCOMPARE(hit({200, 15}), LRESULT(HTCAPTION));
            QCOMPARE(hit(center(controls)), LRESULT(HTCLIENT));
            QCOMPARE(hit({200, 42}), LRESULT(HTCLIENT));
        }
        QVERIFY(!QGuiApplication::windowIcon().isNull());
#endif
    }
    QTRY_COMPARE(run("workshop.leftInset").toInt(),248);
    run("pointed=1");
    QTest::qWait(260);
    auto *field=find("footMetric0");
    QVERIFY(field);
    const QPoint pos=center(field);
    for(int id:{18,37,72,95,100}) {
        run(QString("pointed=%1").arg(id));
        QTest::qWait(40);
        QCOMPARE(center(field),pos);
    }
    grab("readout",90);
    run("pointed=0");
    click("railToggle");
    QTRY_COMPARE(run("workshop.leftInset").toInt(),56);
    click("railToggle");
    QTRY_COMPARE(run("workshop.leftInset").toInt(),248);
    click("settings");
    grab("settings",450);
    QTest::keyClick(window_,Qt::Key_Escape);
    QTest::qWait(400);
    run("go(1)");
    QTRY_VERIFY(run("currentPage.list.length>0").toBool());
    run("currentPage.checked=[currentPage.key(currentPage.list[0])]");
    QTest::qWait(360);
    auto *first=find("ackSelected"),*second=find("groupAlarms"),*third=find("exportAlarms");
    QVERIFY(first && second && third && first->isVisible());
    for(auto *item:{second,third}) {
        QCOMPARE(item->size(),first->size());
        QCOMPARE(center(item).y(),center(first).y());
    }
    auto *seg=find("acknowledgement_1");
    QVERIFY(seg);
    const auto before=center(seg);
    QTest::mouseMove(window_,before);
    QTest::qWait(180);
    QCOMPARE(center(seg),before);
    auto *bars=find("alarmDistribution");
    QVERIFY(bars);
    QTest::mouseMove(window_,center(bars));
    QTRY_VERIFY(bars->property("hovered").toInt()>=0);
    grab("bars");
    click("alarmRulePicker");
    auto *combo=find("alarmRulePicker");
    QVERIFY(combo);
    auto *popup=combo->property("popup").value<QObject *>();
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    grab("picker",200);
    QTest::keyClick(window_,Qt::Key_Escape);
    QTRY_VERIFY(!popup->property("visible").toBool());
    run("go(3)");
    QTest::qWait(410);
    click("historyRanges_4");
    grab("custom");
    QTest::keyClick(window_,Qt::Key_Escape);
    QTest::qWait(300);
    run("go(4)");
    QTest::qWait(480);
    auto *reading=find("statUtil");
    QVERIFY(reading);
    run("currentPage.period=0;currentPage.scope=1");
    QTRY_COMPARE(reading->property("amount").toDouble(),reading->property("target").toDouble());
    auto *hour=find("statByHour");
    QVERIFY(hour);
    QTest::mouseMove(window_,center(hour));
    grab("statistics");
    run("go(5)");
    QTest::qWait(350);
    auto *slot=find("durationSlot");
    QVERIFY(slot);
    run("currentPage.picked=1");
    QTRY_COMPARE(slot->property("alpha").toDouble(),1.);
    grab("duration",90);
    run("currentPage.picked=0");
    QTRY_COMPARE(slot->property("shift").toDouble(),0.);
    run("openModule(0)");
    QTRY_VERIFY(run("currentPage.loadedModule!==null").toBool());
    QTest::qWait(350);
    run("currentPage.loadedModule.byArea=true");
    QTRY_COMPARE(run("currentPage.loadedModule.areaMix").toDouble(),1.);
    grab("areas",120);
    run("openModule(5)");
    QTest::qWait(400);
    QTRY_VERIFY(run("currentPage.loadedModule.doneSoon.length>0").toBool());
    run("for(let i=0;i<6;i++)board.advancePreview()");
    QVERIFY(run("currentPage.loadedModule.doneSoon.every((d,i,a)=>!i || a[i-1].remaining_time_s<=d.remaining_time_s)").toBool());
    click("benchAdd");
    grab("parts");
    QTest::keyClick(window_,Qt::Key_Escape);
    QTest::qWait(300);
    run("openModule(6)");
    grab("energy");
    if (!gpu_) {
        const auto size=window_->size();
        window_->resize(960,560);
        run("go(0);prefs.left=1;bridge.selectDevice(18)");
        QTest::qWait(520);
        click("foldedLegend");
        grab("compact-key");
        QTest::keyClick(window_, Qt::Key_Escape);
        QTest::qWait(220);
        run("bridge.selectDevice(0)");
        window_->resize(size);
    }
    run(QString("prefs.left=0;go(0);module=prefs.lastModule=%1").arg(priorModule));
    QTest::qWait(300);
    qInfo() << "POLISH_CHECKS native frame, settings, rules and workbench complete";
}

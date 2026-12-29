// Run separately on an isolated desktop, including the glass preview's
// own frontend tree. Use pointer events rather than setting hover flags.
void glassInteractions()
{
    if (qEnvironmentVariableIntValue("FDM_GLASS_REVIEW") != 1) return;
    auto find = [this](const QString &name) {
        auto visit = [&](auto &&self, QQuickItem *obj) -> QQuickItem * {
            if (obj->objectName()==name) return obj;
            for (auto *child:obj->childItems()) if (auto *item=self(self,child)) return item;
            return nullptr;
        };
        return visit(visit,window_->contentItem());
    };
    auto center = [](QQuickItem *item) {
        return item->mapToScene(item->boundingRect().center()).toPoint();
    };
    run("go(0);prefs.left=1;bridge.selectDevice(0);board.setScenario(0)");
    if (gpu_) QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && !workshop.sceneLoader.item.openingActive").toBool(),30000);
    QTest::qWait(350);
    const auto size=window_->size();
    auto *nav=find("nav1"),*dot=find("alarmBadge"),*theme=find("theme"),*glyph=find("daylightIcon");
    QVERIFY(nav && dot && theme && glyph);
    const auto origin = center(dot);
    for (int i=0;i<7;++i) {
        auto *tab=find(QString("nav%1").arg(i));
        QVERIFY(tab);
        QCOMPARE(tab->size(),nav->size());
        QCOMPARE(center(tab).y(),center(dot).y());
    }
    QTest::mouseMove(window_,center(nav));
    QTRY_COMPARE(dot->property("progress").toReal(),1.);
    QCOMPARE(dot->property("diameter").toReal(),18.);
    QCOMPARE(center(dot),origin);
    grab("glass-count",560);
    QTest::mouseMove(window_,center(theme));
    QTest::qWait(70);
    QTest::mouseMove(window_,center(nav));
    QTRY_COMPARE(dot->property("progress").toReal(),1.);
    QTest::mouseMove(window_,center(theme));
    QTRY_COMPARE(dot->property("progress").toReal(),0.);
    QCOMPARE(center(dot),origin);
    grab("glass-theme-hover",550);
    const auto fixed=center(glyph);
    QTest::mouseClick(window_,Qt::LeftButton,{},center(theme));
    QTest::qWait(105);
    const double phase=glyph->property("phase").toDouble();
    QVERIFY(phase>0 && phase<1);
    QTest::mouseClick(window_,Qt::LeftButton,{},center(theme));
    QTRY_COMPARE(glyph->property("phase").toDouble(),0.);
    QCOMPARE(center(glyph),fixed);
    // Window-scoped shortcuts are routed only to the active Qt window.
    window_->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(),static_cast<QWindow *>(window_));
    QVERIFY(run("canShortcut()").toBool());
    QTest::keyClick(window_,Qt::Key_T);
    QTRY_COMPARE(glyph->property("phase").toDouble(),1.);
    for(int i:{0,1,2,1,3}){
        auto *row=find(QString("railZone%1").arg(i));
        QVERIFY(row);
        QTest::mouseMove(window_,center(row));
        QTest::qWait(30);
    }
    grab("glass-zone-hover",130);
    for(int i=0;i<4;++i){
        auto *zone=find(QString("railZone%1").arg(i));
        QVERIFY(zone && !zone->childItems().isEmpty());
        auto *wash=zone->childItems().first();
        QCOMPARE(wash->property("active").toBool(),i==3);
        if(i!=3) QCOMPARE(wash->opacity(),0.);
    }
    // Check every rendered second at 10x and preserve the fractional
    // remainder across the switch back. Local time must remain unscaled.
    run("speedTo(1000)");
    auto *board=run("board").value<QObject*>();
    QVERIFY(board);
    const double local=board->property("localTime").toDouble();
    auto value=[&](){return board->property("displayProcessTime").toLongLong();};
    qint64 previous=value();
    int steps=0;
    QElapsedTimer sweep;
    sweep.start();
    while(sweep.elapsed()<1450){
        QTest::qWait(8);
        if(value()==previous)continue;
        QCOMPARE(value()-previous,1000);
        previous=value();
        ++steps;
    }
    QVERIFY(steps>=13 && steps<=16);
    QVERIFY(board->property("localTime").toDouble()-local<=2000.);
    qInfo()<<"10x process seconds"<<steps<<"elapsed ms"<<sweep.elapsed();
    run("speedTo(100)");
    const auto slow=value();
    QTest::qWait(1120);
    QVERIFY(value()-slow>=1000 && value()-slow<=2000);
    run("board.paused=true");
    const auto frozen=value();
    QTest::qWait(230);
    QCOMPARE(value(),frozen);
    run("board.paused=false;switchTheme()");
    if (run("display3d").toBool())run("toggleView(1)");
    QTRY_COMPARE(run("workshop.stage").toString(),QString("plane"));
    QTest::qWait(650);
    for(int i=0;i<4;++i) {
        auto *arrow=find(QString("zoneExpand%1").arg(i));
        QVERIFY(arrow && arrow->isVisible());
        auto *zone=arrow->parentItem();
        QTest::mouseMove(window_,center(arrow));
        QTRY_VERIFY(arrow->property("reach").toReal()>.1);
        QVERIFY(qAbs(arrow->y()-(zone->width()-arrow->x()-arrow->width()))<.00001);
    }
    grab("glass-plane",250);
    for (int width:{960,1100,1260,1366,1480,1560,1760}) {
        window_->resize(width,768);
        run("prefs.pins=[6,1,2,3,4]");
        QTest::qWait(100);
        auto *health=find("healthButton");
        auto *view=find("viewSwitch");
        QVERIFY(health && view);
        const auto gap=health->mapToScene({0,0}).x()-view->mapToScene({view->width(),0}).x();
        QVERIFY2(gap>=0,qPrintable(QString("Top controls overlap by %1 at %2").arg(-gap).arg(width)));
    }
    window_->resize(size);
    run("prefs.pins=[];prefs.left=0;prefs.motion=false;switchTheme()");
    QCOMPARE(glyph->property("phase").toDouble(),1.);
    QTest::mouseMove(window_,center(nav));
    QTRY_COMPARE(dot->property("progress").toReal(),1.);
    run("switchTheme();prefs.motion=true;board.setScenario(0)");
}

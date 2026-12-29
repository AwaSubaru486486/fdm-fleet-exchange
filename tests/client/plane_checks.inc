// Drive the real card delegates with the mouse on either scene graph backend.
// Freeze only telemetry so a new sample cannot be mistaken for layout drift.
void planeReview()
{
    if (qEnvironmentVariableIntValue("FDM_GLASS_REVIEW") != 1) return;
    if (gpu_) {
        window_->requestActivate();
        QTRY_VERIFY(window_->isActive());
    }
    const auto priorSize = window_->size();
    const auto priorDevice = bridge_->selectedDevice();
    const auto priorZone = bridge_->expandedZone();
    const auto priorPage = run("page").toInt();
    const bool three = run("display3d").toBool();
    auto *prefs = run("prefs").value<QObject *>();
    auto *board = run("board").value<QObject *>();
    QVERIFY(prefs && board);
    const auto motion = prefs->property("motion"), night = prefs->property("night");
    const auto reading = prefs->property("reading"), left = prefs->property("left");
    const auto paused = board->property("paused"), speed = board->property("speed");
    const int scenario = board->property("scenario").toInt();
    auto restore = qScopeGuard([&] {
        prefs->setProperty("motion",false);
        window_->resize(priorSize);
        prefs->setProperty("night",night);
        prefs->setProperty("left",left);
        prefs->setProperty("reading",reading);
        run(QString("board.setScenario(%1);workshop.planeView.collapse();bridge.selectDevice(%2)")
            .arg(scenario).arg(priorDevice));
        board->setProperty("speed",speed);
        board->setProperty("paused",paused);
        if (priorZone>=0) run(QString("workshop.planeView.expand(%1)").arg(priorZone));
        if (three && !run("display3d").toBool()) run("toggleView(0)");
        if (priorPage) run(QString("go(%1)").arg(priorPage));
        prefs->setProperty("motion",motion);
    });
    run("go(0);prefs.motion=false;prefs.left=1;prefs.night=true;prefs.reading=0;"
        "bridge.selectDevice(0);board.setScenario(0);board.paused=true");
    if (run("display3d").toBool()) run("toggleView(1)");
    QTRY_COMPARE_WITH_TIMEOUT(run("workshop.stage").toString(),QString("plane"),10000);
    run("workshop.planeView.collapse();prefs.motion=true");
    window_->resize(1600,900);
    auto *plane = run("workshop.planeView").value<QQuickItem *>();
    QVERIFY(plane);
    auto find = [](QQuickItem *root, const QString &name) {
        auto visit = [&](auto &&self,QQuickItem *item) -> QQuickItem * {
            if (item->objectName()==name) return item;
            for (auto *child:item->childItems()) if (auto *hit=self(self,child)) return hit;
            return nullptr;
        };
        return visit(visit,root);
    };
    auto center = [](QQuickItem *item) { return item->mapToScene(item->boundingRect().center()); };
    auto move = [&](QQuickItem *item) { QTest::mouseMove(window_,center(item).toPoint()); };
    auto click = [&](QQuickItem *item) { QTest::mouseClick(window_,Qt::LeftButton,{},center(item).toPoint()); };
    auto leave = [&] { QTest::mouseMove(window_,QPoint(10,49)); };
    leave();
    grab("plane-100-night",450);

    struct Station {
        QQuickItem *card, *number, *track, *fill, *value, *dot, *printer;
        QList<qreal> anchors() const {
            const auto w=card->width(), h=card->height();
            return {number->x()/w,number->property("baseY").toReal()/h,
                    track->x()/w,(track->y()+track->height()/2)/h,
                    (dot->x()+dot->width()/2)/w,(dot->y()+dot->height()/2)/h};
        }
        qreal span() const { return track->width()/card->width(); }
        bool validTrack() const {
            if (!track->isVisible() || track->opacity()<=0 || track->width()<=0 || track->height()<=0 ||
                track->x()<0 || track->x()+track->width()>card->width()+.01 ||
                track->y()<0 || track->y()+track->height()>card->height()+.01) return false;
            const auto expected = card->property("hasProgress").toBool()
                ? qBound(0.,card->property("progress_centi_pct").toDouble()/10000.,1.) : 0.;
            return qAbs(expected-card->property("progress").toReal())<.0001 &&
                   qAbs(fill->width()-track->width()*expected)<.01 &&
                   (!card->property("inactive").toBool() || fill->width()==0);
        }
    };
    QList<Station> all;
    int idle=0;
    for (int id=1;id<=100;++id) {
        auto *card=find(plane,QString("device%1").arg(id));
        QVERIFY(card && card->isVisible());
        auto *track=find(card,"stationProgress");
        QVERIFY(track && !track->childItems().isEmpty());
        Station s{card,find(card,"stationId"),track,track->childItems().first(),
                  find(card,"stationReading"),find(card,"unacknowledgedDot"),find(card,"stationPrinter")};
        QVERIFY(s.number && s.value && s.dot && s.printer);
        QCOMPARE(s.number->property("text").toString(),QString::number(id).rightJustified(3,'0'));
        QVERIFY2(s.validTrack(),qPrintable(card->objectName()));
        QVERIFY(!s.printer->property("active").toBool());
        QCOMPARE(s.value->opacity(),0.);
        idle+=card->property("inactive").toBool();
        all.append(s);
    }
    QVERIFY(idle>0);
    const auto &printing=all.at(1), &fault=all.at(6), &critical=all.at(17);
    QVERIFY(critical.card->property("urgent").toBool());
    QVERIFY(fault.card->property("bad").toBool() && !fault.card->property("urgent").toBool());
    const auto fixed=printing.anchors();
    move(printing.card);
    QTRY_VERIFY(printing.value->isVisible() && printing.value->opacity()>.95);
    QVERIFY(printing.value->property("text").toString().endsWith('%'));
    QVERIFY(printing.validTrack());
    QCOMPARE(printing.anchors(),fixed);
    grab("plane-hover",45);
    leave();
    QTRY_COMPARE(printing.value->opacity(),0.);

    click(critical.card);
    QTRY_COMPARE(bridge_->selectedDevice(),18u);
    QTRY_COMPARE(plane->property("insetRight").toInt(),run("side").toInt());
    QTest::qWait(300);
    auto matches = [&](const char *property) {
        for (const auto &s:all) {
            const auto expected=(!property || s.card->property(property).toBool()) ? 1. : .24;
            if (qAbs(s.card->opacity()-expected)>.001) return false;
        }
        return true;
    };
    const struct { const char *label, *match; } filters[]={
        {"zoneFault1","bad"},{"zoneOffline1","offline"},{"zoneAlarm1","flagged"}
    };
    for (const auto &filter:filters) {
        auto *label=find(plane,filter.label);
        QVERIFY2(label && label->isVisible(),filter.label);
        move(label);
        QTRY_VERIFY2(matches(filter.match),filter.label);
        QCOMPARE(bridge_->selectedDevice(),18u);
        QCOMPARE(bridge_->expandedZone(),-1);
        grab(QString("plane-focus-")+filter.match,40);
        leave();
        QTRY_VERIFY(matches(nullptr));
    }
    auto *exceptions=find(window_->contentItem(),"focusExceptions");
    QVERIFY(exceptions && exceptions->isVisible());
    click(exceptions);
    QTRY_VERIFY(qAbs(printing.card->opacity()-.24)<.001);
    QCOMPARE(fault.card->opacity(),1.);
    QCOMPARE(all.at(28).card->opacity(),1.);
    click(exceptions);
    leave();
    QTRY_VERIFY(matches(nullptr));
    QCOMPARE(bridge_->selectedDevice(),18u);

    auto *outline=find(plane,"zoneSelection0"), *arrow=find(plane,"zoneExpand0");
    QVERIFY(outline && arrow && outline->isVisible());
    const auto anchors=critical.anchors();
    const qreal fullSpan=critical.span();
    auto lod=[&] { return plane->property("lod").toReal(); };
    auto moving=[&] { return plane->property("moving").toBool(); };
    auto aligned=[&] {
        if (QLineF(center(outline),center(critical.card)).length()>.1) return false;
        for (const auto *s:{&printing,&fault,&critical}) {
            const auto current=s->anchors();
            for (int n=0;n<anchors.size();++n) if (qAbs(current[n]-anchors[n])>.001) return false;
            if (!s->validTrack()) return false;
        }
        return true;
    };
    QVERIFY(aligned());
    click(arrow);
    QTRY_COMPARE(bridge_->expandedZone(),0);
    // Reverse in flight, then reverse again. The same delegates and anchors
    // must survive both input events with no jump back to either endpoint.
    QElapsedTimer timer;
    timer.start();
    while (moving() && lod()<.45 && timer.elapsed()<1500) QTest::qWait(5);
    QVERIFY(moving() && lod()>.01 && lod()<.999);
    QVERIFY(aligned());
    const qreal peak=lod(), partial=critical.span(), fade=critical.printer->opacity();
    run("workshop.planeView.collapse()");
    QVERIFY(qAbs(lod()-peak)<.001 && qAbs(critical.span()-partial)<.001);
    QVERIFY(qAbs(critical.printer->opacity()-fade)<.001);
    while (moving() && lod()>peak*.7 && timer.elapsed()<2200) QTest::qWait(5);
    const qreal turning=lod();
    QVERIFY(turning>0 && turning<peak && aligned());
    run("workshop.planeView.expand(0)");
    QVERIFY(qAbs(lod()-turning)<.001);
    bool sawFade=false, sawShrink=false;
    qreal previous=critical.span();
    while (moving() && timer.elapsed()<4000) {
        QVERIFY(aligned());
        const qreal alpha=critical.printer->opacity(), span=critical.span();
        sawFade|=alpha>.01 && alpha<.99;
        sawShrink|=span<previous-.001;
        QVERIFY(span<=previous+.001);
        previous=span;
        QTest::qWait(5);
    }
    QVERIFY(!moving() && aligned() && sawFade && sawShrink);
    QVERIFY(critical.span()<fullSpan-.1);
    for (int i=0;i<all.size();++i) {
        const auto &s=all.at(i);
        QCOMPARE(s.printer->property("active").toBool(),i<25);
        if (i>=25) continue;
        QTRY_VERIFY(s.printer->property("item").value<QQuickItem *>());
        QTRY_VERIFY(s.printer->isVisible() && s.printer->opacity()>.99);
        auto *mini=s.printer->property("item").value<QQuickItem *>();
        QCOMPARE(mini->property("deviceId").toInt(),i+1);
        QVERIFY(mini->property("modelIndex").toInt()>=0);
        QCOMPARE(mini->property("hasPart").toBool(),s.card->property("progress").toReal()>0.);
        QCOMPARE(mini->property("slice").toInt(),qRound(63*s.card->property("progress").toReal()));
        QVERIFY2(s.validTrack(),qPrintable(s.card->objectName()));
        QVERIFY(s.track->x()+s.track->width()<=s.printer->x()+.5);
    }
    grab("plane-25-night");
    run("prefs.night=false");
    QTRY_COMPARE(window_->color().name(),QString("#f4f2ee"));
    grab("plane-25-day",950);
    move(fault.card);
    QTRY_VERIFY(fault.value->opacity()>.95);
    QVERIFY(fault.validTrack() && aligned());
    grab("plane-fault-hover",65);
    leave();
    QTest::keyClick(window_,Qt::Key_Escape);
    QTRY_COMPARE(bridge_->expandedZone(),-1);
    timer.restart();
    previous=critical.span();
    while (moving() && timer.elapsed()<2200) {
        QVERIFY(aligned());
        QVERIFY(critical.span()>=previous-.001);
        previous=critical.span();
        QTest::qWait(5);
    }
    QVERIFY(!moving() && aligned() && qAbs(critical.span()-fullSpan)<.001);
    grab("plane-100-day");
    window_->resize(960,768);
    grab("plane-narrow-day",520);
    QVERIFY(plane->property("insetLeft").toReal()>200 && plane->property("insetRight").toReal()>300);
    for (const auto &s:all) QVERIFY2(s.validTrack(),qPrintable(s.card->objectName()));
    run("workshop.planeView.expand(2)");
    QTRY_VERIFY(!moving());
    grab("plane-narrow-zone");
    auto *faultCount=find(plane,"zoneFault2");
    QVERIFY(faultCount && faultCount->parentItem()->opacity()>.95);
    for (int i=50;i<75;++i) QVERIFY2(all.at(i).validTrack(),qPrintable(all.at(i).card->objectName()));
    if (!gpu_) QVERIFY(!run("workshop.sceneLoader.item!==null").toBool());
    qInfo() << "PLANE_CHECKS 100/25 alignment and narrow layout complete";
}

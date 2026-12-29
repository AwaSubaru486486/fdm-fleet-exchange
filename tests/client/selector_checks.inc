// Opt-in transition checks. Exercise the same navigation, badges, strips and
// module rail on the software and accelerated backends at fractional DPI.
void selectorMotion()
{
    if (qEnvironmentVariableIntValue("FDM_SELECTOR_REVIEW") != 1) return;
    auto find = [&](const QString &name, QQuickItem *root=nullptr) {
        auto visit = [&](auto &&self, QQuickItem *obj) -> QQuickItem * {
            if (obj->objectName()==name) return obj;
            for (auto *child:obj->childItems()) if(auto *item=self(self,child))return item;
            return nullptr;
        };
        return visit(visit,root ? root : window_->contentItem());
    };
    auto center=[](QQuickItem *obj){return obj->mapToScene(obj->boundingRect().center());};
    auto move=[&](QQuickItem *obj){QTest::mouseMove(window_,center(obj).toPoint());};
    auto click=[&](QQuickItem *obj){QTest::mouseClick(window_,Qt::LeftButton,{},center(obj).toPoint());};
    const auto module=run("module").toInt();
    run("prefs.motion=true;go(0);board.setScenario(0)");
    if (gpu_) {
        if(!run("display3d").toBool())run("toggleView(0)");
        QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && !workshop.sceneLoader.item.openingActive").toBool(),30000);
    }
    auto *home=find("nav0"), *alarm=find("nav1"), *more=find("nav6");
    auto *badge=find("alarmBadge"), *wash=find("navSelection"), *line=find("navUnderline");
    QVERIFY(home && alarm && more && badge && wash && line);
    auto *halo=find("pulseHalo",badge), *core=find("pulseCore",badge);
    QVERIFY(halo && core);
    move(home);
    QTRY_COMPARE(badge->property("progress").toDouble(),0.);
    const auto fixed=center(badge);
    qreal low=100, high=0;
    bool captured=false;
    QElapsedTimer clock;
    clock.start();
    while(clock.elapsed()<1930){
        QTest::qWait(16);
        if (QLineF(center(halo),fixed).length()>.0001 || QLineF(center(core),fixed).length()>.0001)
            qInfo()<<"Pulse centres"<<fixed<<center(core)<<center(halo)<<halo->position()<<halo->size()
                   <<core->parentItem()->position()<<core->parentItem()->size()<<badge->size();
        QVERIFY(QLineF(center(halo),fixed).length()<.0001);
        QVERIFY(QLineF(center(core),fixed).length()<.0001);
        const auto diameter=halo->width()*halo->scale();
        low=qMin(low,diameter);
        high=qMax(high,diameter);
        if(!captured && diameter>11 && diameter<14) {
            // Compare the centres of the red core and visible outer disc
            // after rasterization. Coordinates may start between pixels.
            const auto frame=window_->grabWindow();
            QVERIFY(!frame.isNull());
            const auto px=QPointF(fixed.x()*frame.width()/window_->width(),
                                  fixed.y()*frame.height()/window_->height());
            const int span=qCeil(9*window_->devicePixelRatio());
            auto centroid=[&](int threshold) {
                QPointF sum; int count=0;
                for(int y=qRound(px.y())-span;y<=qRound(px.y())+span;++y)
                    for(int x=qRound(px.x())-span;x<=qRound(px.x())+span;++x) {
                        auto rgb=frame.pixel(x,y);
                        if(qRed(rgb)-qGreen(rgb)>threshold) {sum+=QPointF(x+.5,y+.5);++count;}
                    }
                return count ? sum/count : QPointF{};
            };
            const auto outer=centroid(8), inner=centroid(100);
            qInfo()<<"DPR"<<window_->devicePixelRatio()<<"rendered halo and core"<<outer<<inner;
            QVERIFY(QLineF(outer,px).length()<.75 && QLineF(inner,px).length()<.75);
            QVERIFY(QLineF(outer,inner).length()<.6);
            if(!capture_.isEmpty()) QVERIFY(frame.save(QDir(capture_).filePath("selector-pulse.png")));
            captured=true;
        }
    }
    QVERIFY(captured);
    QVERIFY(high-low>5.);
    move(more);
    QTest::qWait(70);
    QVERIFY(wash->x()>home->x() && wash->x()<more->x());
    const auto partial=wash->x();
    move(alarm);
    QVERIFY(qAbs(wash->x()-partial)<home->width());
    QTRY_COMPARE(wash->x(),alarm->x());
    QCOMPARE(line->x(),home->x()+10);
    QTRY_COMPARE(badge->property("progress").toDouble(),1.);
    QCOMPARE(center(core),fixed);
    click(alarm);
    QTRY_COMPARE(line->x(),alarm->x()+10);
    const int priorAck=run("currentPage.ack").toInt();
    auto *strip=find("acknowledgement"), *first=find("acknowledgement_0"), *last=find("acknowledgement_2");
    auto *lens=find("acknowledgementLens"), *hover=find("acknowledgementHover");
    QVERIFY(strip && first && last && lens && hover);
    QTest::qWait(320);
    auto *content=last->property("contentItem").value<QQuickItem*>();
    QVERIFY(content && !content->childItems().isEmpty());
    auto *row=content->childItems().first();
    QVERIFY(!row->childItems().isEmpty());
    auto *label=row->childItems().last();
    QVERIFY(label);
    QCOMPARE(label->property("text"),last->property("text"));
    const auto labelCenter=center(label);
    move(first);
    QTRY_COMPARE(hover->x(),first->x());
    QTRY_VERIFY(hover->opacity()>.01);
    move(last);
    QTest::qWait(50);
    QVERIFY(hover->x()>first->x() && hover->x()<last->x());
    click(last);
    QTest::qWait(60);
    QVERIFY(lens->x()>first->x() && lens->x()<last->x());
    QCOMPARE(center(label),labelCenter);
    click(first);
    QTRY_COMPARE(lens->x(),first->x());
    QCOMPARE(center(label),labelCenter);
    run("prefs.motion=false");
    click(last);
    QCOMPARE(lens->x(),last->x());
    QVERIFY(!halo->isVisible());
    run(QString("currentPage.ack=%1; openModule(0); prefs.motion=true").arg(priorAck));
    QTest::qWait(330);
    auto *rail=find("moduleSelection"), *item=find("moreModule5");
    QVERIFY(rail && item);
    move(item);
    QTest::qWait(60);
    QVERIFY(center(rail).y()<center(item).y() && rail->y()>0);
    QTRY_COMPARE(center(rail),center(item));
    click(item);
    QTRY_COMPARE(run("module").toInt(),5);
    move(home);
    QTest::qWait(300);
    QCOMPARE(center(rail),center(item));
    run(QString("go(0);module=prefs.lastModule=%1").arg(module));
}

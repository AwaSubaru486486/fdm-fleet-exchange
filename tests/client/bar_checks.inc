// Run with FDM_BAR_REVIEW=1. Drive the production handlers through the
// window, including parent Flickables, clipping, page fades and hit tests.
void barInteractions()
{
    if (qEnvironmentVariableIntValue("FDM_BAR_REVIEW") != 1) return;
    const auto diagnosticsBefore = diagnostics_.size();
    auto charts = [this]() {
        QList<QQuickItem *> result;
        auto visit = [&](auto &&self, QQuickItem *item) -> void {
            if (!item->isVisible() || !item->isEnabled() || item->opacity() <= 0) return;
            if (item->metaObject()->indexOfProperty("barWidthPx") >= 0)
                result.append(item);
            else
                for (auto *child : item->childItems()) self(self, child);
        };
        visit(visit, window_->contentItem());
        return result;
    };
    auto find = [&](const QString &name) -> QQuickItem * {
        for (auto *item : charts())
            if (item->objectName() == name) return item;
        return nullptr;
    };
    auto column = [](QQuickItem *item, int index) {
        QQmlExpression query(QQmlEngine::contextForObject(item), item,
                             QStringLiteral("columnRect(%1)").arg(index));
        const QVariant value = query.evaluate();
        if (query.hasError()) QTest::qFail(qPrintable(query.error().toString()), __FILE__, __LINE__);
        return value.toRectF();
    };
    // Readouts belong in the reserved title row and must clear its label.
    auto checkHeading = [&](QQuickItem *chart) {
        auto visit = [&](auto &&self, QQuickItem *item) -> QQuickItem * {
            if (!item->isVisible())return nullptr;
            if (item->objectName()==chart->objectName()+"Heading")return item;
            for (auto *child:item->childItems())
                if (auto *found=self(self,child))return found;
            return nullptr;
        };
        auto *heading=visit(visit,window_->contentItem());
        QVERIFY2(heading,qPrintable(chart->objectName()));
        auto *title=heading->findChild<QQuickItem *>("barTitle");
        auto *output=heading->findChild<QQuickItem *>("barOutput");
        QVERIFY(title && output && output->isVisible());
        QVERIFY(output->x()>=title->implicitWidth());
        QVERIFY(output->x()+output->width()<=heading->width()+.01);
        const double bottom=output->mapToItem(chart,QPointF(0,output->height())).y();
        QVERIFY2(bottom<=chart->property("drawTop").toDouble()+.01,qPrintable(chart->objectName()));
    };
    const QPoint outside(6, 94);
    auto leave = [&] { QTest::mouseMove(window_, outside); QTest::qWait(245); };
    auto open = [&](const QString &call) {
        QTest::mouseMove(window_, outside);
        run(call);
        QTest::qWait(460);
    };
    auto click = [&](const QPoint &point) {
        QTest::mouseClick(window_, Qt::LeftButton, Qt::NoModifier, point);
    };

    // Stop the preview clock while comparing geometry and snapshots. No real
    // devices, database or simulator are involved in this test.
    auto *board = run("board").value<QObject *>();
    QVERIFY(board);
    struct RestoreClock {
        QObject *board;
        bool paused;
        ~RestoreClock() { board->setProperty("paused", paused); }
    } restore{board, board->property("paused").toBool()};
    board->setProperty("paused", true);

    // Probe every graph on the current page. The modes below describe the
    // intended interaction, independent of the name of the delegate.
    auto check = [&](QQuickItem *item, const QString &mode, const QString &label) {
        QVERIFY2(item, qPrintable(label));
        qInfo() << "Bar review" << label << mode;
        QCOMPARE(item->property("interaction").toString(), mode);
        const bool normal = mode == "default";
        const int count = item->property("count").toInt();
        const int width = item->property("barWidthPx").toInt();
        const int gap = item->property("gapPx").toInt();
        const int first = item->property("firstPx").toInt();
        const double dpr = item->property("dpr").toDouble();
        const double base = item->property("plotBase").toDouble();
        const double top = item->property("drawTop").toDouble();
        const double lift = item->property("liftPx").toDouble();
        QVERIFY(count > 0 && dpr > 0 && width > 0 && gap > 0 && base > top);
        QVERIFY(normal ? lift > 0 : lift == 0);
        QVERIFY(first >= 0 && first + count * (width + gap) - gap <= item->width() * dpr + 1);
        auto hovered = [&]() { return item->property("hovered").toInt(); };
        auto shown = [&]() { return item->property("readoutVisible").toBool(); };
        auto index = [&]() { return item->property("readoutIndex").toInt(); };
        auto text = [&]() { return item->property("readoutText").toString(); };
        auto scene = [&](QPointF p) { return item->mapToScene(p).toPoint(); };
        auto move = [&](QPoint p) { QTest::mouseMove(window_, p); };
        auto snapshot = [&]() {
            QList<QRectF> rects;
            for (int j=0;j<count;++j) rects.append(column(item,j));
            return rects;
        };
        const auto initial = snapshot();
        int focus = -1, second = -1, blank = -1;
        for (int j=0;j<count;++j) {
            const QRectF &r = initial[j];
            QVERIFY(qAbs(r.x()*dpr-(first+j*(width+gap))) < 1.01);
            QVERIFY(qAbs(r.width()*dpr-width) < .05);
            QVERIFY(qAbs(r.bottom()-base)*dpr < 1.01);
            if (blank < 0 || r.height() < initial[blank].height()) blank = j;
            if (r.height() < 3 || r.width() < 1.5) continue;
            if (focus < 0 || r.height() > initial[focus].height()) {
                second = focus;
                focus = j;
            } else if (second < 0 || r.height() > initial[second].height()) second = j;
        }
        QVERIFY2(focus >= 0, qPrintable(label));
        const auto &r = initial[focus];
        const auto point = scene(r.center());
        QVERIFY(QRect(QPoint(0,0),window_->size()).contains(point));
        QVERIFY(!shown());
        const auto before = window_->grabWindow();
        QVERIFY(!before.isNull());
        move(point);
        QTRY_COMPARE(hovered(),focus);
        grab(label + "-hover",355);
        QCOMPARE(shown(),normal);
        if (normal) { QCOMPARE(index(),focus); QVERIFY(!text().isEmpty()); checkHeading(item); }
        const auto settled = snapshot();
        constexpr double weight[] = {1.,.76,.50,.25,.09};
        for (int j=0;j<count;++j) {
            QCOMPARE(settled[j].x(),initial[j].x());
            QCOMPARE(settled[j].width(),initial[j].width());
            QCOMPARE(settled[j].bottom(),initial[j].bottom());
            if (!normal || qAbs(j-focus)>4 || initial[j].height()==0)
                QCOMPARE(settled[j].height(),initial[j].height());
            else {
                const int delta = qRound(dpr*(settled[j].height()-initial[j].height()));
                QCOMPARE(delta,qRound(dpr*lift*weight[qAbs(j-focus)]));
                QVERIFY(settled[j].top() >= top - .01);
            }
        }
        if (normal) {
            QVERIFY(settled[focus].height()>r.height());
            QCOMPARE(lift,qMin(10.,std::floor((base-top)/3.)));
        }
        // A colour-only graph must still react. Sample inside the original
        // body at several heights so a threshold rule cannot hide the change.
        const auto painted = window_->grabWindow();
        QVERIFY(!painted.isNull() && painted.size()==before.size());
        if (label=="statMachines") {
            // Sample the composited image, not just the QML geometry: a second
            // texture scaling at fractional DPI can add a pixel to a single gap.
            auto scan = [&](const QImage &image) {
                const QPoint origin=(item->mapToScene({0,base-4})*dpr).toPoint();
                const QRgb background=image.pixel(origin-QPoint(2,0));
                int x=origin.x()-1;
                const int stop=origin.x()+qRound(item->width()*dpr)+1;
                const auto matches=[&] {return x<stop && image.pixel(x,origin.y())==background;};
                while(matches())++x;
                for (int j=0;j<count;++j) {
                    const int left=x;
                    while(x<stop && !matches())++x;
                    QCOMPARE(x-left,width);
                    if (j+1==count)break;
                    const int right=x;
                    while(matches())++x;
                    QCOMPARE(x-right,gap);
                }
            };
            scan(before);
            scan(painted);
            qInfo() << "Rendered histogram" << dpr << count << "bars of" << width << "px, gap" << gap << "px";
        }
        bool changed = false;
        for (double f:{.32,.53,.72,.84}) {
            const auto p = item->mapToScene(QPointF(r.center().x(),r.y()+f*r.height()));
            const auto pixel = (p*window_->devicePixelRatio()).toPoint();
            if (painted.rect().contains(pixel) && painted.pixel(pixel)!=before.pixel(pixel)) changed=true;
        }
        QVERIFY2(changed,qPrintable(label+" did not highlight"));
        const auto originalText = text();
        for (double f:{.28,.75,.48}) {
            move(scene({r.left()+r.width()*f,r.top()+r.height()*(1-f)}));
            QCOMPARE(hovered(),focus);
        }
        QTest::qWait(110);
        QCOMPARE(snapshot(),settled);
        if (label=="statMachines" && focus+1<count) {
            const QPoint middle = scene({(r.right()+initial[focus+1].left())/2,r.center().y()});
            move(middle);
            QCOMPARE(hovered(),focus);
            move(scene(initial[focus+1].center()));
            QCOMPARE(hovered(),focus+1);
            move(middle);
            QCOMPARE(hovered(),focus+1);
            move(point);
            QTRY_COMPARE(hovered(),focus);
        }
        if (normal) QCOMPARE(text(),originalText);
        if (mode=="click") {
            QVERIFY(second>=0);
            const auto otherPoint = scene(initial[second].center());
            const auto &shortBar = initial[blank];
            QVERIFY2(shortBar.top()-top>3,qPrintable(label+" needs a blank sample"));
            const auto emptyPoint = scene({shortBar.center().x(),(shortBar.top()+top)/2});
            // Clicking the column's empty headroom cannot select that column.
            click(emptyPoint);
            QTest::qWait(80);
            QVERIFY(!shown());
            click(point);
            QTRY_VERIFY(shown());
            QCOMPARE(index(),focus);
            const auto pinned = text();
            QVERIFY(!pinned.isEmpty());
            grab(label+"-click",190);
            checkHeading(item);
            move(otherPoint);
            QTRY_COMPARE(hovered(),second);
            grab(label+"-locked",300);
            QVERIFY(shown());
            QCOMPARE(index(),focus);
            QCOMPARE(text(),pinned);
            click(point);
            QTRY_VERIFY(!shown());
            click(otherPoint);
            QTRY_VERIFY(shown());
            QCOMPARE(index(),second);
            click(emptyPoint);
            QTRY_VERIFY(!shown());
            click(point);
            QTRY_VERIFY(shown()); // Intentionally leave it pinned on navigation.
        } else if (mode=="quiet") {
            click(point);
            grab(label+"-click",210);
            QVERIFY(!shown());
            QCOMPARE(snapshot(),initial);
        } else if (label=="alarmDistribution") {
            click(point);
            QTRY_COMPARE(run("currentPage.timeBin").toInt(),focus);
            QVERIFY(run("currentPage.list.length>0 && currentPage.list.every(a=>currentPage.binIndex(a)===currentPage.timeBin)").toBool());
            grab("bars-filtered",180);
            click(point);
            QTRY_COMPARE(run("currentPage.timeBin").toInt(),-1);
        } else if (label=="heatPlayback") {
            click(point);
            QTRY_COMPARE(run("currentPage.loadedModule.frame").toInt(),focus*6);
            grab("bars-playback",160);
        }
        if (mode!="click") {
            leave();
            QTRY_COMPARE(hovered(),-1);
            QTRY_VERIFY(!shown());
            QCOMPARE(snapshot(),initial);
        }
    };

    for (const int module : {6,1}) {
        const QString name=module==6?"energyHours":"refillHours";
        const auto load=QString("openModule(%1)").arg(module);
        open(load);
        QTRY_VERIFY(find(name));
        check(find(name),"click",name);
        if (QTest::currentTestFailed())return;
        open(module==6?"go(4)":"openModule(2)");
        open(load);
        QTRY_VERIFY(find(name));
        QVERIFY(!find(name)->property("readoutVisible").toBool());
    }
    open("openModule(2)");
    for (const auto &name:QStringList{"shiftUtil","shiftJobs"}) {
        QTRY_VERIFY(find(name));
        check(find(name),"quiet",name);
        if (QTest::currentTestFailed())return;
    }
    open("go(4);currentPage.period=3;currentPage.scope=0");
    QTRY_VERIFY(find("statByHour") && find("statMachines"));
    QTRY_COMPARE(charts().size(),4);
    int serial=0;
    for (auto *item:charts()) {
        check(item,"default",item->objectName().isEmpty()?QString("bars-stats-%1").arg(++serial):item->objectName());
        if (QTest::currentTestFailed())return;
    }
    auto *hourly=find("statByHour");
    QVERIFY(hourly);
    const auto initialPitch=hourly->property("displayedPitch").toDouble();
    run("currentPage.period=1");
    QTest::qWait(100);
    const auto middlePitch=hourly->property("displayedPitch").toDouble();
    const auto targetPitch=hourly->property("pitchPx").toDouble();
    QVERIFY2(initialPitch<middlePitch && middlePitch<targetPitch,
             qPrintable(QString("Range change %1 / %2 / %3").arg(initialPitch).arg(middlePitch).arg(targetPitch)));
    run("currentPage.period=3");
    QCOMPARE(hourly->property("displayedPitch").toDouble(),middlePitch);
    QTRY_COMPARE(hourly->property("displayedPitch").toDouble(),initialPitch);
    run("currentPage.period=0");
    QTRY_COMPARE(hourly->property("displayedPitch").toDouble(),hourly->property("pitchPx").toDouble());
    QVERIFY(hourly->property("displayedPitch").toDouble()>targetPitch);
    run("currentPage.period=3");
    QTRY_COMPARE(hourly->property("displayedPitch").toDouble(),initialPitch);
    open("go(5);currentPage.picked=0");
    QTRY_VERIFY(find("ruleDistribution"));
    auto *ruleChart=find("ruleDistribution");
    check(ruleChart,"default","ruleDistribution");
    if(QTest::currentTestFailed())return;
    const auto originalBound=run("currentPage.bound");
    const auto startDrag=ruleChart->mapToScene(column(ruleChart,26).center()).toPoint();
    const auto endDrag=ruleChart->mapToScene(column(ruleChart,52).center()).toPoint();
    QTest::mousePress(window_,Qt::LeftButton,{},startDrag);
    const auto firstBound=run("currentPage.bound");
    QTest::mouseMove(window_,endDrag);
    QTest::mouseRelease(window_,Qt::LeftButton,{},endDrag);
    QVERIFY(firstBound.toDouble()<run("currentPage.bound").toDouble());
    run("currentPage.reset()");
    QCOMPARE(run("currentPage.bound"),originalBound);
    open("go(1);currentPage.ack=0;currentPage.timeBin=-1");
    QTRY_VERIFY(find("alarmDistribution"));
    check(find("alarmDistribution"),"default","alarmDistribution");
    if (QTest::currentTestFailed())return;
    open("openModule(0)");
    QTRY_VERIFY(find("heatPlayback"));
    check(find("heatPlayback"),"default","heatPlayback");
    if (QTest::currentTestFailed())return;
    open("openModule(5)");
    QTRY_VERIFY(run("!!currentPage.loadedModule").toBool());
    run("currentPage.loadedModule.preset=1");
    QTRY_COMPARE(charts().size(),3);
    QTest::qWait(420);
    for (auto *item:charts()) {
        check(item,"default",QString("bars-bench-%1").arg(++serial));
        if (QTest::currentTestFailed())return;
    }
    run("currentPage.loadedModule.preset=0;go(0)");
    const auto size=window_->size();
    window_->resize(960,560);
    run("switchTheme()");
    QTest::qWait(720);
    for(const auto &name:QStringList{"statByHour","refillHours","energyHours","heatPlayback"}) {
        open(name=="statByHour"?"go(4)":name=="refillHours"?"openModule(1)":
             name=="heatPlayback"?"openModule(0)":"openModule(6)");
        if (name=="heatPlayback")run("currentPage.loadedModule.frame=143");
        auto *item=find(name);
        QVERIFY(item);
        int barIndex=0;
        while(barIndex<item->property("count").toInt() && column(item,barIndex).height()<4)++barIndex;
        QVERIFY(barIndex<item->property("count").toInt());
        const auto point=item->mapToScene(column(item,barIndex).center()).toPoint();
        QTest::mouseMove(window_,point);
        if(item->property("interaction").toString()=="click")click(point);
        QTRY_VERIFY(item->property("readoutVisible").toBool());
        grab("small-"+name,350);
        checkHeading(item);
    }
    window_->resize(size);
    run("switchTheme();go(0)");
    QTest::qWait(680);
    QVERIFY2(diagnostics_.size()==diagnosticsBefore,qPrintable(diagnostics_.mid(diagnosticsBefore,6).join('\n')));
}

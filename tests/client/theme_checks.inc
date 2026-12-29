// Exercise the semantic palettes through the actual page controls. These
// checks catch a compressed tween, accidental recolouring and broken reversals.
void themeAndData()
{
    if (qEnvironmentVariableIntValue("FDM_THEME_REVIEW") != 1) return;
    const int previousModule=run("module").toInt();
    run("prefs.motion=false;prefs.night=true;go(4);prefs.motion=true");
    QTRY_VERIFY(run("currentPage && currentPage.period!==undefined").toBool());
    auto *scene=window_->contentItem();
    auto visit=[&](auto &&self,QQuickItem *obj,const QString &name)->QQuickItem*{
        if (obj->objectName()==name) return obj;
        for (auto *child:obj->childItems()) if(auto *item=self(self,child,name))return item;
        return nullptr;
    };
    auto *bars=visit(visit,scene,"statByHour");
    auto *accent=visit(visit,scene,"navUnderline");
    auto *sun=visit(visit,scene,"daylightIcon");
    QVERIFY(bars && accent && sun);
    QCOMPARE(bars->property("limit").toDouble(),0.);
    QCOMPARE(window_->color().name(),QString("#181817"));
    QCOMPARE(accent->property("color").value<QColor>().name(),QString("#f0764d"));
    auto daylight=[&] {return sun->property("phase").toDouble();};
    grab("graphite-stats",350);
    for(bool day:{true,false}) {
        const double start=daylight();
        QCOMPARE(start,day?0.:1.);
        QElapsedTimer timer;
        timer.start();
        run("switchTheme()");
        double prior=start;
        int changes=0;
        while(timer.elapsed()<1800){
            QTest::qWait(12);
            const double next=daylight();
            QVERIFY(day ? next>=prior : next<=prior);
            if(next!=prior)++changes;
            prior=next;
            if(next==(day?1.:0.))break;
        }
        qInfo()<<"Theme travel ms"<<timer.elapsed()<<"intermediate samples"<<changes;
        QVERIFY(changes>=10 && timer.elapsed()>=540);
        QCOMPARE(daylight(),day?1.:0.);
        QCOMPARE(window_->color().name(),day?QString("#f4f2ee"):QString("#181817"));
    }
    run("switchTheme()");
    QTRY_VERIFY(daylight()>.2 && daylight()<.85);
    const double at=daylight();
    run("switchTheme()");
    QVERIFY(qAbs(daylight()-at)<.02);
    QTRY_COMPARE(daylight(),0.);
    run("openModule(0)");
    QTRY_VERIFY(run("!!currentPage?.loadedModule").toBool());
    auto *playback=visit(visit,scene,"heatPlayback");
    QVERIFY(playback);
    auto sample=[&](int n){return run(QString("currentPage.loadedModule.tint(%1)").arg(n)).value<QColor>().name();};
    for(bool day:{false,true}){
        if(day){run("switchTheme()");QTRY_COMPARE(daylight(),1.);}
        const auto base=day?QString("#fbfaf8"):QString("#282420");
        QCOMPARE(playback->property("tone").value<QColor>().name(),day?QString("#476479"):QString("#a9b7c4"));
        for(int metric=0;metric<4;metric++){
            run(QString("currentPage.loadedModule.metric=%1").arg(metric));
            if(metric==0)QCOMPARE(sample(-8),QString("#93cbee"));
            QCOMPARE(sample(metric==2?2000:0),base);
            QCOMPARE(sample(metric==0?8:metric==1?100:metric==2?0:5),QString("#f0b182"));
            if(!day && metric==1)grab("graphite-heat",450);
        }
    }
    run(QString("prefs.motion=false;prefs.night=true;currentPage.loadedModule.metric=0;go(0);module=prefs.lastModule=%1;prefs.motion=true").arg(previousModule));
    QCOMPARE(daylight(),0.);
}

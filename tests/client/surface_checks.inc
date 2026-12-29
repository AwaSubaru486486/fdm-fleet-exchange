// Fixed poses for repeatable comparisons. GPU timing runs separately so that
// readback and PNG encoding never enter frame-time measurements.
void surfaceReview()
{
    if (!gpu_ || qEnvironmentVariableIntValue("FDM_STAGE_REVIEW") != 1) return;
    run("go(0);prefs.left=1;prefs.drift=false;bridge.selectDevice(0)");
    if (!run("display3d").toBool()) run("toggleView(0)");
    const QString s = "workshop.sceneLoader.item.";
    QTRY_VERIFY_WITH_TIMEOUT(run("workshop.stage==='stage' && "+s+"ready && !"+s+"openingActive").toBool(),30000);
    window_->requestActivate();
    auto *settings = window_->findChild<QQuickItem *>("settings");
    QVERIFY(settings);
    // Loader-managed pages have a visual parent separate from QObject ownership.
    auto visit=[](auto &&self,QQuickItem *root,const QString &name) -> QQuickItem * {
        if (root->objectName()==name) return root;
        for (auto *child:root->childItems())
            if (auto *result=self(self,child,name)) return result;
        return nullptr;
    };
    const auto pose = [&](const QString &p) { run(s+"rigControl.fly({"+p+"},0)"); };
    for (int light : {1,0}) {
        const QString prefix = light ? "day-" : "night-";
        run(light ? "prefs.night=false" : "prefs.night=true");
        QTRY_COMPARE_WITH_TIMEOUT(window_->color().name(),QString(light ? "#f4f2ee" : "#181817"),3000);
        run("bridge.selectDevice(34)");
        pose("x:0,y:1,z:0,dist:52,az:.57,el:.49,fov:.46");
        grab(prefix+"panels",880);
        auto *rail=visit(visit,window_->contentItem(),"railGlass");
        auto *inspector=visit(visit,window_->contentItem(),"inspectorGlass");
        QVERIFY(rail && inspector);
        const auto checkEdges=[&] {
            QVERIFY(rail->property("live").toBool() && inspector->property("live").toBool());
            QCOMPARE(rail->property("leftCorner").toReal(),0.);
            QCOMPARE(inspector->property("rightCorner").toReal(),0.);
            QCOMPARE(rail->property("rightCorner").toReal(),13.);
            QCOMPARE(inspector->property("leftCorner").toReal(),13.);
            QCOMPARE(rail->mapToScene({0.,0.}).x(),0.);
            QCOMPARE(inspector->mapToScene({inspector->width(),0.}).x(),qreal(window_->width()));
        };
        checkEdges();
        run("prefs.left=2");
        QTRY_COMPARE(rail->width(),56.);
        checkEdges();
        grab(prefix+"narrow-panels",200);
        run("prefs.left=1");
        QTRY_COMPARE(rail->width(),248.);
        QTest::mouseClick(window_, Qt::LeftButton, {}, settings->mapToScene(settings->boundingRect().center()).toPoint());
        QTRY_VERIFY(run("locked").toBool());
        grab(prefix+"preferences",440);
        QTest::keyClick(window_, Qt::Key_Escape);
        QTRY_VERIFY(!run("locked").toBool());
        run("bridge.selectDevice(0)");
        QTest::qWait(430);
        pose("x:6.8,y:.9,z:6.9,dist:9.3,az:.47,el:.676,fov:.46");
        grab(prefix+"roof");
        pose("x:6.8,y:.9,z:6.9,dist:7.7,az:-.32,el:.86,fov:.46");
        grab(prefix+"roof-oblique");
    }
    run(s+"changeScene(true,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(run(s+"dial===1 && "+s+"rigControl.settled").toBool(),9500);
    for (int light : {0,1}) {
        const QString prefix = light ? "day-" : "night-";
        run(light ? "prefs.night=false" : "prefs.night=true");
        QTRY_COMPARE_WITH_TIMEOUT(window_->color().name(),QString(light ? "#f4f2ee" : "#181817"),3000);
        run(s+"rigControl.dialPose('tower',0)");
        grab(prefix+"tower",850);
        pose("x:0,y:5.2,z:0,dist:3.8,az:.56,el:.12,fov:.419");
        grab(prefix+"tower-near");
        pose("x:0,y:5.2,z:0,dist:7.9,az:-.74,el:.18,fov:.419");
        grab(prefix+"tower-mid");
    }
    run("prefs.night=true;"+s+"changeScene(false,'pano')");
    QTRY_VERIFY_WITH_TIMEOUT(run(s+"blend===0 && "+s+"rigControl.settled").toBool(),7500);
    qInfo() << "SURFACE_CHECKS live glass, corners and both themes complete";
}

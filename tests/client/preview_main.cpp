#include "console_bridge.h"
#include "stage_graphics.h"
#include "fleet_fonts.h"

#include <QApplication>
#include <QDir>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace fdm::client;
FLEET_GPU_PREFERENCE

// Native sandbox entry point. No repository, controller, network or simulator
// factories are present in this target. It loads the exact same window as 05.
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("FDM-Fleet");
    QCoreApplication::setApplicationName("FDM-Fleet Preview");
    const auto dir = QCoreApplication::applicationDirPath();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/preferences");
    ClientOptions options;
    options.uiPreview = true;
    options.safe2d = app.arguments().contains("--safe-2d");
    const bool verify = app.arguments().contains("--verify");
    options.safe2d = selectGraphics(options.safe2d);
    QQuickStyle::setStyle("Basic");
    if (!registerFleetFonts()) return 2;
    ConsoleBridge bridge(options, {});
    QQmlApplicationEngine engine;
    engine.addImportPath(dir + "/qml");
    engine.rootContext()->setContextProperty("bridge", &bridge);
    engine.load(QUrl(options.safe2d ? "qrc:/console/Safe2D.qml" : "qrc:/console/Main.qml"));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    if (!window) return 3;
    guardSceneGraph(window, options.safe2d);
    window->show();
    QObject::connect(&bridge, &ConsoleBridge::closed, &app, &QCoreApplication::quit);
    bridge.begin();
    QTimer check;
    bool offscreenFrameRequested=false;
    if (verify) {
        QTimer::singleShot(30000, &app, [&] { app.exit(6); });
        check.setInterval(250);
        QObject::connect(&check, &QTimer::timeout, &app, [&] {
            auto *panel = window->findChild<QObject *>("consolePanel");
            auto *view = panel ? panel->property("deviceView").value<QObject *>() : nullptr;
            auto *workshop = panel ? panel->property("workshop").value<QObject *>() : nullptr;
            if (!workshop || !view || view->property("count").toInt() != 100) {
                app.exit(4);
                return;
            }
#ifdef Q_OS_WIN
            const bool loaded = GetModuleHandleW(L"Qt6Quick3D.dll") != nullptr;
            const bool plugin = GetModuleHandleW(L"fleetstage3d.dll") != nullptr;
            if (loaded || (plugin && options.safe2d)) {
                app.exit(5);
                return;
            }
#endif
            const auto stage = workshop->property("stage").toString();
            auto *loader=workshop->property("sceneLoader").value<QObject *>();
            auto *scene=loader ? loader->property("item").value<QObject *>() : nullptr;
            if (!options.safe2d && !window->isExposed() && scene && !offscreenFrameRequested) {
                // A Windows SW_HIDE launch has no presentation callbacks. Request a real
                // GL render once, then wait for the renderer's successful first frame.
                offscreenFrameRequested=true;
                if(window->grabWindow().isNull())app.exit(7);
                return;
            }
            const bool rendered=scene && scene->property("ready").toBool()
                                && !scene->property("rendererName").toString().isEmpty();
            if (options.safe2d ? stage == "plane" && !scene :
                rendered && (stage == "stage" || (offscreenFrameRequested && !window->isExposed()))) {
#ifdef Q_OS_WIN
                if (!options.safe2d && !plugin) { app.exit(5);return; }
#endif
                check.stop();
                QTimer::singleShot(1800, &app, [&]{ app.exit(0); });
            }
        });
        check.start();
    }
    const int status = app.exec();
    return status == 73 ? restartSafe() : status;
}

#include "console_bridge.h"
#include "stage_graphics.h"
#include "lifecycle.h"
#include "self_test.h"
#include "fleet_fonts.h"
#include <QQuickStyle>

#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTextStream>

using namespace fdm::client;
FLEET_GPU_PREFERENCE

static ClientOptions readOptions()
{
    QCoreApplication::setOrganizationName(QStringLiteral("FDM-Fleet"));
    QCoreApplication::setApplicationName(QStringLiteral("fdm_console"));
    return ClientOptions::parse(QCoreApplication::arguments());
}

int main(int argc, char **argv)
{
    try {
        if (supervisorRequested(argc, argv)) {
            QCoreApplication supervisor(argc, argv);
            return superviseSelfTest(readOptions());
        }
        QApplication app(argc, argv);
        QQuickStyle::setStyle("Basic");
        registerFleetFonts();
        auto options = readOptions();
        options.uiPreview = false;
        QApplication::setQuitOnLastWindowClosed(false);

        if (options.selfTest) {
            verifySelfTestChild(options);
        }
        if (options.noGui && !options.selfTest) {
            const auto config = ConfigResolver::load(options, false);
            QTextStream(stdout) << "CONFIG_OK devices=" << config.devices.size() << Qt::endl;
            return 0;
        }
        options.safe2d = selectGraphics(options.safe2d);
        if (options.selfTest) {
            options.autoStart = false; // Check rendering and window behavior before launching.
        }
        Factories factories;
        factories.repository = fdm::common::createDataRepository;
        factories.controller = fdm::common::createConsoleController;
#ifdef FDM_HAS_EXTENSIONS
        factories.extension = fdm::common::createExtensionProvider;
#endif
        ConsoleBridge bridge(options, std::move(factories));
        QQmlApplicationEngine engine;
        engine.addImportPath(QCoreApplication::applicationDirPath() + "/qml");
        engine.rootContext()->setContextProperty("bridge", &bridge);
        engine.load(QUrl(options.safe2d ? "qrc:/console/Safe2D.qml" : "qrc:/console/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
        if (!window) {
            QTextStream(stderr) << "Cannot create console window" << Qt::endl;
            return 2;
        }
        guardSceneGraph(window, options.safe2d);
        window->show();
        TrayLifecycle tray(*window, bridge, options.simulateNoTray);
        ShutdownCoordinator shutdown(bridge, &tray);
        bool closeFailed = false;
        QObject::connect(&bridge, &ConsoleBridge::closeError, &app, [&](const QString &message) {
            closeFailed = true;
            QTextStream(stderr) << message << Qt::endl;
        });
        std::unique_ptr<ConsoleSelfTest> test;
        if (options.selfTest) {
            test = std::make_unique<ConsoleSelfTest>(options, bridge, *window, tray);
        }
        bridge.begin();
        const int exitCode = app.exec();
        if (exitCode == 73 && !options.selfTest) return restartSafe();
        const int status = test ? test->result() : exitCode;
        return closeFailed ? 1 : status;
    } catch (const std::exception &e) {
        QTextStream(stderr) << QString::fromUtf8(e.what()) << Qt::endl;
        return 2;
    }
}

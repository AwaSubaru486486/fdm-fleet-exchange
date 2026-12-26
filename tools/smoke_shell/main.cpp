#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTextStream>
#include <QTimer>
#include <QUuid>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

QString graphicsApiName(QQuickWindow *window)
{
    if (window == nullptr || window->rendererInterface() == nullptr) {
        return QStringLiteral("unavailable");
    }

    const auto api = window->rendererInterface()->graphicsApi();
    switch (api) {
    case QSGRendererInterface::Software:
        return QStringLiteral("Software");
    case QSGRendererInterface::OpenGL:
        return QStringLiteral("OpenGL");
    case QSGRendererInterface::Direct3D11:
        return QStringLiteral("Direct3D11");
    case QSGRendererInterface::Vulkan:
        return QStringLiteral("Vulkan");
    case QSGRendererInterface::Metal:
        return QStringLiteral("Metal");
    case QSGRendererInterface::OpenVG:
        return QStringLiteral("OpenVG");
    case QSGRendererInterface::Null:
        return QStringLiteral("Null");
    case QSGRendererInterface::Unknown:
        return QStringLiteral("Unknown");
    }
    return QStringLiteral("GraphicsApi(%1)")
        .arg(static_cast<int>(api));
}

bool quick3dDllLoaded()
{
#ifdef Q_OS_WIN
    return GetModuleHandleW(L"Qt6Quick3D.dll") != nullptr;
#else
    return false;
#endif
}

class SmokeController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool safeMode READ safeMode CONSTANT)
    Q_PROPERTY(bool testMissingMesh MEMBER m_testMissingMesh CONSTANT)
    Q_PROPERTY(bool simulateNoTray READ simulateNoTray CONSTANT)
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY trayAvailabilityChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString defaultDbPath READ defaultDbPath CONSTANT)

public:
    SmokeController(bool safeMode, bool simulateNoTray, bool testMissingMesh, QObject *parent = nullptr)
        : QObject(parent)
        , m_safeMode(safeMode)
        , m_simulateNoTray(simulateNoTray)
        , m_testMissingMesh(testMissingMesh)
        , m_defaultDbPath(
              QDir(QCoreApplication::applicationDirPath())
                  .filePath(QStringLiteral("smoke_probe.sqlite")))
    {
    }

    ~SmokeController() override
    {
        if (m_tray) {
            m_tray->setContextMenu(nullptr);
        }
    }

    bool safeMode() const
    {
        return m_safeMode;
    }

    bool simulateNoTray() const
    {
        return m_simulateNoTray;
    }

    bool trayAvailable() const
    {
        return m_trayAvailable;
    }

    QString statusText() const
    {
        return m_statusText;
    }

    QString defaultDbPath() const
    {
        return m_defaultDbPath;
    }

    void attachWindow(QQuickWindow *window)
    {
        m_window = window;
        const bool available = !m_simulateNoTray
            && QSystemTrayIcon::isSystemTrayAvailable();
        if (available) {
            m_tray = new QSystemTrayIcon(this);
            QIcon icon = QApplication::style()->standardIcon(QStyle::SP_ComputerIcon);
            if (icon.isNull()) {
                icon = QIcon::fromTheme(QStringLiteral("applications-system"));
            }
            m_tray->setIcon(icon);
            m_tray->setToolTip(QStringLiteral("FDM-Fleet 01-A 冒烟探针"));

            QAction *restoreAction = m_menu.addAction(QStringLiteral("恢复主窗口"));
            connect(restoreAction, &QAction::triggered,
                    this, &SmokeController::restoreMainWindow);
            m_menu.addSeparator();
            QAction *quitAction = m_menu.addAction(QStringLiteral("彻底退出"));
            connect(quitAction, &QAction::triggered,
                    this, &SmokeController::quitApplication);
            m_tray->setContextMenu(&m_menu);
            connect(m_tray, &QSystemTrayIcon::activated,
                    this, [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::DoubleClick
                    || reason == QSystemTrayIcon::Trigger) {
                    restoreMainWindow();
                }
            });
            m_tray->show();
        }

        if (m_trayAvailable != available) {
            m_trayAvailable = available;
            emit trayAvailabilityChanged();
        }
        if (available) {
            setStatus(QStringLiteral("系统托盘可用"));
        } else if (m_simulateNoTray) {
            setStatus(QStringLiteral("已模拟托盘不可用，窗口将保持可见"));
        } else {
            setStatus(QStringLiteral("系统托盘不可用，窗口将保持可见"));
        }
    }

    Q_INVOKABLE bool runSqliteProbe(const QString &requestedPath)
    {
        const QString path = requestedPath.isEmpty()
            ? m_defaultDbPath
            : requestedPath;
        const QFileInfo fileInfo(path);
        if (!QDir().mkpath(fileInfo.absolutePath())) {
            setStatus(QStringLiteral("SQLite 目录创建失败：%1").arg(fileInfo.absolutePath()));
            return false;
        }
        if (!QSqlDatabase::drivers().contains(QStringLiteral("QSQLITE"))) {
            setStatus(QStringLiteral("SQLite 失败：QSQLITE 插件不可用"));
            return false;
        }

        const QString connectionName =
            QStringLiteral("smoke_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        bool ok = true;
        QString failure;
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(
                QStringLiteral("QSQLITE"), connectionName);
            database.setDatabaseName(path);
            if (!database.open()) {
                ok = false;
                failure = database.lastError().text();
            } else {
                QSqlQuery query(database);
                if (ok && !query.exec(
                        QStringLiteral("CREATE TABLE IF NOT EXISTS smoke_probe "
                                       "(id INTEGER PRIMARY KEY, value TEXT NOT NULL)"))) {
                    ok = false;
                    failure = query.lastError().text();
                }
                if (ok && !database.transaction()) {
                    ok = false;
                    failure = database.lastError().text();
                }
                if (ok && !query.exec(QStringLiteral("DELETE FROM smoke_probe"))) {
                    ok = false;
                    failure = query.lastError().text();
                }
                const QString expected = QStringLiteral("FDM-Fleet smoke ✓");
                if (ok) {
                    query.prepare(QStringLiteral(
                        "INSERT INTO smoke_probe (id, value) VALUES (1, ?)"));
                    query.addBindValue(expected);
                    if (!query.exec()) {
                        ok = false;
                        failure = query.lastError().text();
                    }
                }
                if (ok && !database.commit()) {
                    ok = false;
                    failure = database.lastError().text();
                }
                database.close();
            }
        }
        QSqlDatabase::removeDatabase(connectionName);

        if (ok) {
            const QString reopenConnection =
                QStringLiteral("smoke_reopen_%1")
                    .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
            {
                QSqlDatabase database = QSqlDatabase::addDatabase(
                    QStringLiteral("QSQLITE"), reopenConnection);
                database.setDatabaseName(path);
                if (!database.open()) {
                    ok = false;
                    failure = database.lastError().text();
                } else {
                    QSqlQuery query(database);
                    if (!query.exec(QStringLiteral(
                            "SELECT value FROM smoke_probe WHERE id = 1"))) {
                        ok = false;
                        failure = query.lastError().text();
                    } else if (!query.next()
                               || query.value(0).toString()
                                      != QStringLiteral("FDM-Fleet smoke ✓")) {
                        ok = false;
                        failure = QStringLiteral("关闭重开后的值不一致");
                    }
                    database.close();
                }
            }
            QSqlDatabase::removeDatabase(reopenConnection);
        }

        if (ok) {
            setStatus(QStringLiteral("SQLite 建表、事务提交、关闭、重开查回均通过"));
        } else {
            setStatus(QStringLiteral("SQLite 失败：%1").arg(failure));
        }
        return ok;
    }

    Q_INVOKABLE void requestMinimizeToTray()
    {
        if (m_window == nullptr) {
            return;
        }
        if (m_trayAvailable && m_tray != nullptr) {
            m_window->hide();
            setStatus(QStringLiteral("主窗口已最小化到托盘"));
        } else {
            m_window->show();
            m_window->raise();
            m_window->requestActivate();
            setStatus(QStringLiteral("托盘不可用，保留主窗口并维持可见"));
        }
    }

    Q_INVOKABLE void restoreMainWindow()
    {
        if (m_window == nullptr) {
            return;
        }
        m_window->showNormal();
        m_window->show();
        m_window->raise();
        m_window->requestActivate();
        if (m_tray != nullptr) {
            m_tray->show();
        }
        setStatus(QStringLiteral("主窗口已恢复"));
    }

    Q_INVOKABLE bool handleCloseRequest()
    {
        if (m_allowClose) {
            return false;
        }
        requestMinimizeToTray();
        return true;
    }

    Q_INVOKABLE void quitApplication()
    {
        m_allowClose = true;
        if (m_tray != nullptr) {
            m_tray->hide();
        }
        QCoreApplication::quit();
    }

    void setStatus(const QString &status)
    {
        if (m_statusText == status) {
            return;
        }
        m_statusText = status;
        emit statusTextChanged();
    }

signals:
    void trayAvailabilityChanged();
    void statusTextChanged();

private:
    bool m_safeMode = false;
    bool m_simulateNoTray = false;
    bool m_testMissingMesh = false;
    QMenu m_menu;
    bool m_trayAvailable = false;
    bool m_allowClose = false;
    QQuickWindow *m_window = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    QString m_statusText;
    QString m_defaultDbPath;
};

struct SelfTestResult
{
    bool ok = true;
    QStringList lines;
};

void addCheck(SelfTestResult *result, const QString &name, bool passed,
              const QString &detail)
{
    result->ok = result->ok && passed;
    result->lines.append(QStringLiteral("[%1] %2 — %3")
                             .arg(passed ? QStringLiteral("PASS")
                                         : QStringLiteral("FAIL"))
                             .arg(name, detail));
}

SelfTestResult runSelfTest(QQmlApplicationEngine *engine,
                           SmokeController *controller,
                           QQuickWindow *window,
                           QObject *root,
                           bool safeMode,
                           bool simulateNoTray,
                           const QString &dbPath,
                           const QString &screenshot,
                           const QStringList &qmlWarningTexts)
{
    SelfTestResult result;
    bool finished = false;
    bool checkScheduled = false;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);

    auto finish = [&]() {
        if (finished) {
            return;
        }
        finished = true;
        loop.quit();
    };

    QObject::connect(&timeout, &QTimer::timeout, &loop, [&]() {
        addCheck(&result, QStringLiteral("首帧渲染"),
                 false, QStringLiteral("等待首帧超过 8 秒"));
        finish();
    });

    QObject::connect(window, &QQuickWindow::afterRendering, &loop, [&]() {
        if (finished || checkScheduled) {
            return;
        }
        checkScheduled = true;
        QTimer::singleShot(150, &loop, [&]() {
            if (finished) {
                return;
            }

            addCheck(&result, QStringLiteral("首帧渲染"), true,
                     QStringLiteral("afterRendering 已到达"));
            if (!screenshot.isEmpty()) {
                const QImage image = window->grabWindow();
                addCheck(&result, QStringLiteral("窗口截图"),
                         !image.isNull() && image.save(screenshot, "PNG"), screenshot);
            }

            const bool shapeReady = root->property("shapeReady").toBool()
                && root->findChild<QObject *>(QStringLiteral("TemperatureShape")) != nullptr
                && root->findChild<QObject *>(QStringLiteral("ZoneBars")) != nullptr;
            addCheck(&result, QStringLiteral("Shape 图表组件"),
                     shapeReady,
                     shapeReady ? QStringLiteral("折线与柱形组件已就绪")
                                : QStringLiteral("未找到 Shape/柱形组件"));

            const QString backend = graphicsApiName(window);
            const auto api = window->rendererInterface()
                ? window->rendererInterface()->graphicsApi() : QSGRendererInterface::Unknown;
            const bool backendOk = safeMode ? api == QSGRendererInterface::Software
                : api != QSGRendererInterface::Unknown && api != QSGRendererInterface::Null
                    && api != QSGRendererInterface::Software;
            addCheck(&result, QStringLiteral("渲染后端"),
                     backendOk,
                     QStringLiteral("当前后端 %1").arg(backend));

            const bool sqliteOk = controller->runSqliteProbe(dbPath);
            addCheck(&result, QStringLiteral("SQLite 持久化"),
                     sqliteOk,
                     sqliteOk ? QStringLiteral("事务提交、关闭、重开查回一致")
                              : controller->statusText());

            const bool trayExpectedVisible = simulateNoTray || !controller->trayAvailable();
            controller->requestMinimizeToTray();
            QCoreApplication::processEvents();
            const bool visibleAfterMinimize = window->isVisible();
            const bool trayBehaviorOk = trayExpectedVisible
                ? visibleAfterMinimize
                : !visibleAfterMinimize;
            addCheck(&result, QStringLiteral("托盘生命周期"),
                     trayBehaviorOk,
                     trayExpectedVisible
                         ? QStringLiteral("托盘不可用路径保留主窗口")
                         : QStringLiteral("托盘可用路径已隐藏主窗口"));
            controller->restoreMainWindow();

            if (safeMode) {
                const bool safeNoQuick3d = !root->property("quick3dImported").toBool()
                    && !quick3dDllLoaded();
                addCheck(&result, QStringLiteral("--safe-2d"),
                         safeNoQuick3d,
                         safeNoQuick3d
                             ? QStringLiteral("未导入 QtQuick3D，进程未加载 Qt6Quick3D.dll")
                             : QStringLiteral("检测到 Quick3D 依赖"));
                addCheck(&result, QStringLiteral("安全模式图表与窗口"),
                         root->property("safe2dReady").toBool(),
                         root->property("safe2dReady").toBool()
                             ? QStringLiteral("独立 2D 根 QML 已就绪")
                             : QStringLiteral("独立 2D 根 QML 未就绪"));
            } else {
                const bool modelReady = root->property("modelReady").toBool();
                addCheck(&result, QStringLiteral("Quick3D 低模"),
                         modelReady,
                         modelReady ? QStringLiteral("三个离线 mesh 包围盒均有体积")
                                    : QStringLiteral("存在空或缺失的 mesh 包围盒"));
                addCheck(&result, QStringLiteral("默认 3D 优先"),
                         root->property("quick3dImported").toBool(),
                         root->property("quick3dImported").toBool()
                             ? QStringLiteral("主 QML 已导入 QtQuick3D")
                             : QStringLiteral("主 QML 未导入 QtQuick3D"));
            }

            finish();
        });
    }, Qt::QueuedConnection);

    window->show();
    window->requestUpdate();
    timeout.start(8000);
    loop.exec();
    addCheck(&result, QStringLiteral("QML 加载"),
             qmlWarningTexts.isEmpty() && !engine->rootObjects().isEmpty(),
             qmlWarningTexts.isEmpty() ? QStringLiteral("根对象已创建且无 QML warning")
                                       : qmlWarningTexts.join(QStringLiteral(" | ")));
    return result;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("fdm_smoke_shell"));
    application.setOrganizationName(QStringLiteral("FDM-Fleet"));
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("FDM-Fleet 01-A Qt 6.12 最小空壳冒烟探针"));
    parser.addHelpOption();
    const QCommandLineOption safeOption(
        QStringList() << QStringLiteral("safe-2d"),
        QStringLiteral("在构造 QQuickWindow 前启用软件渲染的独立 2D 根 QML"));
    const QCommandLineOption selfTestOption(
        QStringList() << QStringLiteral("self-test"),
        QStringLiteral("首帧完成后运行结构化自动自检并退出"));
    const QCommandLineOption dbPathOption(
        QStringList() << QStringLiteral("db-path"),
        QStringLiteral("SQLite 自检数据库路径"), QStringLiteral("path"));
    const QCommandLineOption noTrayOption(
        QStringList() << QStringLiteral("simulate-no-tray"),
        QStringLiteral("模拟系统托盘不可用并保持主窗口可见"));
    parser.addOption(safeOption);
    parser.addOption(selfTestOption);
    parser.addOption(dbPathOption);
    parser.addOption(noTrayOption);
    const QCommandLineOption screenshotOption(QStringLiteral("screenshot"),
        QStringLiteral("自检时保存首帧稳定后的窗口 PNG"), QStringLiteral("path"));
    const QCommandLineOption missingMeshOption(QStringLiteral("test-missing-mesh"),
        QStringLiteral("自检时注入缺失的 3D 网格"));
    parser.addOption(screenshotOption);
    parser.addOption(missingMeshOption);
    parser.process(application);

    const bool safeMode = parser.isSet(safeOption);
    const bool selfTest = parser.isSet(selfTestOption);
    const bool simulateNoTray = parser.isSet(noTrayOption);
    if (safeMode) {
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }

    const bool missingMesh = parser.isSet(missingMeshOption);
    if (missingMesh && (safeMode || !selfTest)) {
        QTextStream(stderr) << "--test-missing-mesh requires 3D --self-test\n";
        return 2;
    }
    SmokeController controller(safeMode, simulateNoTray, missingMesh);
    QStringList qmlWarningTexts;
    bool objectCreationFailed = false;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(
        QStringLiteral("controller"), &controller);

    QObject::connect(&engine, &QQmlApplicationEngine::warnings,
                     [&](const QList<QQmlError> &warnings) {
        for (const QQmlError &warning : warnings) {
            qmlWarningTexts.append(warning.toString());
            qWarning().noquote() << warning.toString();
        }
    });
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
                     [&](const QUrl &) {
        objectCreationFailed = true;
    });

    const QUrl rootUrl = safeMode
        ? QUrl(QStringLiteral("qrc:/FdmFleet/Smoke/MainSafe2D.qml"))
        : QUrl(QStringLiteral("qrc:/FdmFleet/Smoke/Main3D.qml"));
    engine.load(rootUrl);
    const QList<QObject *> roots = engine.rootObjects();
    if (roots.isEmpty() || objectCreationFailed) {
        QTextStream(stderr) << "SELF_TEST_ERROR: QML root creation failed\n";
        return 2;
    }

    QObject *root = roots.first();
    QQuickWindow *window = qobject_cast<QQuickWindow *>(root);
    if (window == nullptr) {
        QTextStream(stderr) << "SELF_TEST_ERROR: root is not a QQuickWindow\n";
        return 2;
    }
    controller.attachWindow(window);

    if (!selfTest) {
        return application.exec();
    }

    const QString dbPath = parser.value(dbPathOption).isEmpty()
        ? QDir(QCoreApplication::applicationDirPath())
              .filePath(QStringLiteral("self_test.sqlite"))
        : parser.value(dbPathOption);
    const SelfTestResult result = runSelfTest(
        &engine, &controller, window, root, safeMode, simulateNoTray,
        dbPath, parser.value(screenshotOption), qmlWarningTexts);

    QTextStream output(stdout);
    output << "FDM-FLEET 01-A SELF-TEST\n";
    output << "mode=" << (safeMode ? "safe-2d" : "default-3d")
           << " tray=" << (controller.trayAvailable() ? "available" : "unavailable")
           << " backend=" << graphicsApiName(window) << "\n";
    for (const QString &line : result.lines) {
        output << line << "\n";
    }
    output << "RESULT=" << (result.ok ? "PASS" : "FAIL") << "\n";
    output.flush();
    controller.quitApplication();
    return result.ok ? 0 : 1;
}

#include "main.moc"

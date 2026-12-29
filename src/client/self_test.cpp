#include "self_test.h"

#include "console_bridge.h"
#include "lifecycle.h"

#include <QQuickWindow>
#include <QQuickItem>
#include <QTextStream>
#include <cstdlib>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace fdm::client {
using namespace common;

// Loader delegates live in the visual tree, not necessarily in the
// QObject parent tree of the window. Follow the actual displayed plane.
static QObject *deviceView(QQuickWindow &window)
{
    const auto *panel = window.findChild<QObject *>("consolePanel");
    return panel ? panel->property("deviceView").value<QObject *>() : nullptr;
}

static bool loaded3D()
{
#ifdef Q_OS_WIN
    return GetModuleHandleW(L"Qt6Quick3D.dll") || GetModuleHandleW(L"fleetstage3d.dll")
        || GetModuleHandleW(L"fleetgeometry.dll");
#else
    return false;
#endif
}

ConsoleSelfTest::ConsoleSelfTest(const ClientOptions &options, ConsoleBridge &bridge,
                                 QQuickWindow &window, TrayLifecycle &tray)
    : options_(options), bridge_(bridge), window_(window), tray_(tray)
{
    QTextStream(stdout) << "SELF_TEST isolated=1 port=" << options.port
                        << " instance=" << options.instance << Qt::endl;
    clock_.start();
    connect(&timer_, &QTimer::timeout, this, &ConsoleSelfTest::step);
    timer_.start(50);
}

void ConsoleSelfTest::fail(const QString &message)
{
    failed_ = true;
    QTextStream(stderr) << "SELF_TEST FAIL " << message << " " << bridge_.message()
                        << " " << bridge_.health()["summary"].toString() << Qt::endl;
    if (stage_ != Stage::Drain && bridge_.snapshot().ctrl_handshake_ready && bridge_.stopSimulator()) {
        stage_ = Stage::Drain;
        clock_.restart();
        return;
    }
    timer_.stop();
    bridge_.requestExit();
}

void ConsoleSelfTest::step()
{
    if (bridge_.closing()) {
        return;
    }
    if (clock_.elapsed() > 20000) {
        if (stage_ == Stage::FirstBeat) {
            auto *view = deviceView(window_);
            QTextStream(stderr) << "FirstBeat: devices=" << bridge_.devices()->rowCount()
                                << " online=" << bridge_.online()
                                << " projected=" << (view ? view->property("count").toInt() : -1)
                                << " data=" << bridge_.snapshot().data_handshake_ready
                                << " dispatch=" << bridge_.snapshot().can_dispatch_command << Qt::endl;
        }
        fail("timeout stage=" + QString::number(int(stage_)));
        return;
    }
    const auto &h = bridge_.snapshot();
    if (stage_ == Stage::Window) {
        if (bridge_.busy() || !window_.isExposed()) {
            return;
        }
        const bool software = window_.rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
        QTextStream(stdout) << "RENDERER=" << (software ? "Software" : "normal")
                            << " 3D_MODULES=" << (loaded3D() ? "loaded" : "not-loaded") << Qt::endl;
        if (!bridge_.ready() || (options_.safe2d && (!software || loaded3D()))) {
            fail("render or initialization");
            return;
        }
        const bool available = tray_.available();
        window_.close();
        if ((options_.simulateNoTray && available) || window_.isVisible() == available) {
            fail("window close policy");
            return;
        }
        if (available) {
            tray_.restore();
        }
        if (!window_.isVisible()) {
            fail("window restore");
            return;
        }
        QTextStream(stdout) << "TRAY=" << (available ? "hidden-and-restored" : "kept-visible")
                            << " simulated=" << options_.simulateNoTray << Qt::endl;
        if (!bridge_.startSimulator()) {
            fail("start rejected");
            return;
        }
        stage_ = Stage::FirstBeat;
        clock_.restart();
    } else if (stage_ == Stage::FirstBeat) {
        if (!bridge_.busy() && h.simulator_state == SimulatorProcessState::Stopped
            && clock_.elapsed() > 2000) {
            fail("simulator did not start");
            return;
        }
        if (!h.can_dispatch_command || !h.data_handshake_ready || !bridge_.online() || bridge_.busy()) {
            return;
        }
        auto *view = deviceView(window_);
        if (!view || view->property("count").toInt() != bridge_.devices()->rowCount()) {
            return;
        }
        const auto first = bridge_.devices()->get(0);
        if (first.value("connection") != "Online" || first.value("sampleSeq") == "0") {
            return;
        }
        QString projected;
        if (!QMetaObject::invokeMethod(view, "projectedSample", Q_RETURN_ARG(QString, projected),
                                       Q_ARG(int, first.value("deviceId").toInt()))
            || projected != first.value("sampleSeq").toString()) {
            return;
        }
        QTextStream(stdout) << "FIRST_BEAT batch=" << batchHex(h.active_batch_id)
                            << " model=" << bridge_.devices()->rowCount() << " online=" << bridge_.online()
                            << " device=" << first.value("deviceId").toUInt()
                            << " seq=" << first.value("sampleSeq").toString() << Qt::endl;
        if (options_.failAfterBeat) {
            // Simulate loss of the verified child, including its Qt threads.
            // Only the outside supervisor may clean up the remaining job.
            QTextStream(stdout) << "INJECTED_FAILURE after_first_beat exit=73" << Qt::endl;
#ifdef Q_OS_WIN
            TerminateProcess(GetCurrentProcess(), 73);
#endif
            std::_Exit(73);
        }
        speed_ = h.speed_multiplier_centi == 100 ? 1000 : 100;
        if (!bridge_.setSpeed(speed_)) {
            fail("command rejected");
            return;
        }
        stage_ = Stage::Receipt;
        clock_.restart();
    } else if (stage_ == Stage::Receipt) {
        const auto row = bridge_.commands()->get(0);
        if (bridge_.busy() || row.value("lifecycle").toInt() != int(CommandLifecycle::Concluded)
            || h.speed_multiplier_centi != speed_) {
            return;
        }
        const auto evidence = row.value("evidence").toMap();
        if (!row.value("hasEvidence").toBool() || row.value("cmdId") != evidence.value("cmdId")
            || evidence.value("execStatus").toInt() != int(CommandExecStatus::Executed)
            || row.value("archiveStatus").toInt() != int(ArchiveStatus::Committed)) {
            fail("missing command evidence or archive receipt");
            return;
        }
        QTextStream(stdout) << "COMMAND cmd_id=" << row.value("cmdId").toString()
                            << " Executed Committed speed=" << h.speed_multiplier_centi << Qt::endl;
        if (!bridge_.stopSimulator()) {
            fail("stop rejected");
            return;
        }
        stage_ = Stage::Drain;
        clock_.restart();
    } else if (stage_ == Stage::Drain && !bridge_.busy()
               && h.simulator_state == SimulatorProcessState::Stopped) {
        QTextStream(stdout) << "STOP=Stopped drained=1" << Qt::endl;
        stage_ = Stage::Done;
        timer_.stop();
        bridge_.requestExit();
    }
}

int ConsoleSelfTest::result()
{
    const bool success = !failed_ && stage_ == Stage::Done && (!options_.safe2d || !loaded3D());
    QTextStream(stdout) << "SHUTDOWN=closed CHILD_TEST=" << (success ? "PASS" : "FAIL") << Qt::endl;
    return success ? 0 : 1;
}

} // namespace fdm::client

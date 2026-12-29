#include "lifecycle.h"

#include "console_bridge.h"

#include <QApplication>
#include <QEvent>
#include <QStyle>

namespace fdm::client {

TrayLifecycle::TrayLifecycle(QWindow &window, ConsoleBridge &bridge, bool simulateNoTray)
    : window_(window), bridge_(bridge)
{
    window.installEventFilter(this);
    if (!simulateNoTray && QSystemTrayIcon::isSystemTrayAvailable()) {
        tray_.setIcon(QApplication::windowIcon().isNull() ? QApplication::style()->standardIcon(QStyle::SP_ComputerIcon) : QApplication::windowIcon());
        menu_.addAction("恢复主窗口", this, &TrayLifecycle::restore);
        auto *stop = menu_.addAction("停止模拟器", this, &TrayLifecycle::requestStop);
        auto syncStop = [this, stop] {
            stop->setEnabled(!bridge_.busy() && bridge_.health().value("canStop").toBool());
        };
        connect(&bridge_, &ConsoleBridge::changed, this, syncStop);
        syncStop();
        menu_.addAction("仅退出控制台", &bridge_, &ConsoleBridge::requestExit);
        tray_.setContextMenu(&menu_);
        connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                restore();
            }
        });
        tray_.show();
    }
    connect(&bridge_, &ConsoleBridge::changed, this, [this] {
        if (bridge_.closing()) {
            menu_.setEnabled(false);
            window_.hide();
        }
    });
}

TrayLifecycle::~TrayLifecycle()
{
    shutdown();
}

void TrayLifecycle::shutdown()
{
    tray_.setContextMenu(nullptr);
    tray_.hide();
}

bool TrayLifecycle::available() const
{
    return tray_.isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
}

void TrayLifecycle::restore()
{
    if (!bridge_.closing()) {
        window_.showNormal();
        window_.raise();
        window_.requestActivate();
    }
}

void TrayLifecycle::requestStop()
{
    if (!bridge_.closing()) {
        restore();
        bridge_.requestStop();
    }
}

bool TrayLifecycle::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == &window_ && event->type() == QEvent::Close) {
        event->ignore();
        const auto ticket = bridge_.confirmation().value("ticket").toString();
        if (!ticket.isEmpty()) {
            bridge_.resolveConfirmation(ticket, false);
        }
        if (available() || bridge_.closing()) {
            window_.hide();
        } else {
            window_.showNormal();
        }
        return true;
    }
    return false;
}

ShutdownCoordinator::ShutdownCoordinator(ConsoleBridge &bridge, TrayLifecycle *tray)
    : bridge_(bridge)
{
    qApp->installEventFilter(this);
    connect(&bridge_, &ConsoleBridge::closed, this, [this, tray] {
        finished_ = true;
        if (tray) {
            tray->shutdown();
        }
        QCoreApplication::quit();
    });
}

bool ShutdownCoordinator::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == qApp && event->type() == QEvent::Quit && !finished_) {
        bridge_.requestExit();
        return true;
    }
    return false;
}

} // namespace fdm::client

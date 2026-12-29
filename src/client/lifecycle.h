#pragma once

#include <QMenu>
#include <QSystemTrayIcon>
#include <QWindow>

namespace fdm::client {

class ConsoleBridge;

class TrayLifecycle final : public QObject {
public:
    TrayLifecycle(QWindow &window, ConsoleBridge &bridge, bool simulateNoTray);
    ~TrayLifecycle() override;
    bool available() const;
    void restore();
    void requestStop();
    void shutdown();

private:
    bool eventFilter(QObject *watched, QEvent *event) override;

    QWindow &window_;
    ConsoleBridge &bridge_;
    QMenu menu_;
    QSystemTrayIcon tray_;
};

class ShutdownCoordinator final : public QObject {
public:
    ShutdownCoordinator(ConsoleBridge &bridge, TrayLifecycle *tray);

private:
    bool eventFilter(QObject *watched, QEvent *event) override;

    ConsoleBridge &bridge_;
    bool finished_ = false;
};

} // namespace fdm::client

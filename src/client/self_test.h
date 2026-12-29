#pragma once

#include "client_options.h"

#include <QElapsedTimer>
#include <QTimer>

class QQuickWindow;

namespace fdm::client {
class ConsoleBridge;
class TrayLifecycle;

bool supervisorRequested(int argc, char **argv);
QStringList isolatedArguments(const ClientOptions &options, const QString &directory,
                              const QString &instance);
int superviseSelfTest(const ClientOptions &options);
void verifySelfTestChild(const ClientOptions &options);

class ConsoleSelfTest final : public QObject {
public:
    ConsoleSelfTest(const ClientOptions &options, ConsoleBridge &bridge,
                    QQuickWindow &window, TrayLifecycle &tray);
    int result();

private:
    void step();
    void fail(const QString &message);

    ClientOptions options_;
    ConsoleBridge &bridge_;
    QQuickWindow &window_;
    TrayLifecycle &tray_;
    QElapsedTimer clock_;
    QTimer timer_;
    enum class Stage { Window, FirstBeat, Receipt, Drain, Done };
    Stage stage_ = Stage::Window;
    unsigned speed_ = 0;
    bool failed_ = false;
};

} // namespace fdm::client

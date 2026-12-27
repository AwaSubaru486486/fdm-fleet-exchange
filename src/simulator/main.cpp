#include "simulator.h"

#include "config_loader.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QtCore/qt_windows.h>

#include <algorithm>

namespace {

class InstanceLock {
public:
    explicit InstanceLock(const QByteArray &token)
    {
        // Local 命名空间按登录会话隔离。摘要只来自稳定实例名，不含 PID 或运行批次。
        const QString name = QStringLiteral("Local\\fdm-fleet-sim-") + QString::fromLatin1(token.toHex());
        handle_ = CreateMutexW(nullptr, FALSE, reinterpret_cast<LPCWSTR>(name.utf16()));
        already_exists_ = handle_ && GetLastError() == ERROR_ALREADY_EXISTS;
    }

    ~InstanceLock()
    {
        if (handle_) {
            CloseHandle(handle_);
        }
    }

    InstanceLock(const InstanceLock &) = delete;
    InstanceLock &operator=(const InstanceLock &) = delete;

    bool valid() const { return handle_ != nullptr; }
    bool alreadyExists() const { return already_exists_; }

private:
    HANDLE handle_ = nullptr;
    bool already_exists_ = false;
};

} // namespace

int main(int argc, char **argv)
{
    using namespace fdm::common;
    QCoreApplication app(argc, argv);
    HelloReqPayload identity;
    identity.pid_clue = QCoreApplication::applicationPid();
    identity.start_time_hint_utc_ms = QDateTime::currentMSecsSinceEpoch();

    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption config(QString::fromLatin1(kConfigArg + 2), "Fleet JSON", "file");
    const QCommandLineOption port(QString::fromLatin1(kPortArg + 2), "Loopback server", "port");
    const QCommandLineOption instance(QString::fromLatin1(kInstanceArg + 2), "Stable instance",
                                      "name", "default");
    const QCommandLineOption enable("enable-test-control", "Enable local test commands");
    const QCommandLineOption control("test-control-port", "Loopback test listener", "port");
    parser.addOptions({config, port, instance, enable, control});
    parser.process(app);

    const QString name = parser.value(instance);
    if (!parser.isSet(config) || name.trimmed().isEmpty() || !parser.positionalArguments().isEmpty()
        || parser.isSet(enable) != parser.isSet(control)) {
        qCritical() << "expected --config, a stable instance and paired test options";
        return 2;
    }
    const auto loaded = loadFleetInitConfig(parser.value(config));
    if (!loaded.ok || loaded.config.listen_host != kDefaultListenHost) {
        qCritical() << "invalid fleet configuration or non-loopback host" << loaded.errors;
        return 2;
    }
    const auto serverPort = parser.isSet(port) ? parser.value(port).toUInt() : loaded.config.listen_port;
    const auto testPort = parser.isSet(enable) ? parser.value(control).toUInt() : 0u;
    if (serverPort < 1024 || serverPort > 65535
        || (parser.isSet(enable) && (testPort < 1024 || testPort > 65535 || testPort == serverPort))) {
        qCritical() << "invalid port selection";
        return 2;
    }

    const QByteArray token = QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256).left(16);
    InstanceLock lock(token);
    if (!lock.valid()) {
        qCritical() << "cannot create instance mutex";
        return 3;
    }
    if (lock.alreadyExists()) {
        return 42;
    }
    std::copy(token.cbegin(), token.cend(), identity.instance_token.begin());
    fdm::simulator::Simulator simulator(loaded.config, identity);
    if (!simulator.start(static_cast<quint16>(serverPort), static_cast<quint16>(testPort))) {
        return 4;
    }
    return app.exec();
}

#include "self_test.h"

#include <QCoreApplication>
#include <QRandomGenerator>

namespace fdm::client {

bool supervisorRequested(int argc, char **argv)
{
    bool testing = false;
    for (int i = 1; i < argc; ++i) {
        const QByteArray arg(argv[i]);
        if (arg == "--self-test-child") {
            return false;
        }
        testing |= arg == "--self-test";
    }
    return testing;
}

QStringList isolatedArguments(const ClientOptions &options, const QString &directory,
                              const QString &instance)
{
    // The supervisor owns the temporary directory even if the host crashes.
    // 03 reads the exact same --data-dir, --instance and --port from argv.
    const int port = options.port ? options.port : QRandomGenerator::system()->bounded(20000, 49000);
    QStringList args {QCoreApplication::applicationFilePath(), "--self-test", "--self-test-child",
                      "--data-dir", directory, "--instance", instance, "--port", QString::number(port),
                      "--simulator-path", options.simulator};
    if (!options.config.isEmpty()) {
        args << "--config" << options.config;
    }
    if (options.safe2d) {
        args << "--safe-2d";
    }
    if (options.simulateNoTray) {
        args << "--simulate-no-tray";
    }
    if (options.failAfterBeat) {
        args << "--self-test-fail-after-beat";
    }
    return args;
}

} // namespace fdm::client

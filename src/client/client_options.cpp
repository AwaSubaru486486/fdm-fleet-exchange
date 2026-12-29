#include "client_options.h"

#include "config_loader.h"

#include <QCoreApplication>
#include <QDir>
#include <QSet>
#include <QStandardPaths>
#include <stdexcept>

namespace fdm::client {

QString ClientOptions::databasePath() const
{
    return QDir(directory).filePath("fdm_fleet_" + instance + ".sqlite");
}

QString ClientOptions::runtimeConfig() const
{
    return QDir(directory).filePath("runtime_fleet_config_" + instance + ".json");
}

QString ClientOptions::processMarker() const
{
    return QDir(directory).filePath("runtime_simulator_" + instance + ".json");
}

ClientOptions ClientOptions::parse(const QStringList &args)
{
    ClientOptions result;
    QSet<QString> seen;
    for (qsizetype i = 1; i < args.size(); ++i) {
        const QString key = args.at(i);
        if (seen.contains(key)) {
            throw std::invalid_argument(("重复参数 " + key).toStdString());
        }
        seen.insert(key);
        if (key == "--safe-2d") {
            result.safe2d = true;
        } else if (key == "--simulate-no-tray") {
            result.simulateNoTray = true;
        } else if (key == "--auto-start") {
            result.autoStart = true;
        } else if (key == "--self-test") {
            result.selfTest = true;
        } else if (key == "--self-test-child") {
            result.selfTestChild = true;
        } else if (key == "--self-test-fail-after-beat") {
            result.failAfterBeat = true;
        } else if (key == "--no-gui") {
            result.noGui = true;
        } else {
            if (++i == args.size() || args.at(i).isEmpty()
                || (key != "--instance" && args.at(i).startsWith("--"))) {
                throw std::invalid_argument(("参数无效或缺少值 " + key).toStdString());
            }
            const QString value = args.at(i);
            if (key == "--data-dir") {
                result.directory = value;
            } else if (key == "--simulator-path") {
                result.simulator = value;
            } else if (key == "--instance") {
                result.instance = value;
            } else if (key == "--config") {
                result.config = value;
            } else if (key == "--port") {
                result.port = value.toUShort();
                if (result.port < 1024) {
                    throw std::invalid_argument("--port 需要 1024 到 65535 之间的整数");
                }
            } else {
                throw std::invalid_argument(("未知参数 " + key).toStdString());
            }
        }
    }
    if (!result.selfTest && (result.selfTestChild || result.failAfterBeat)) {
        throw std::invalid_argument("内部自检参数只能用于 --self-test");
    }
    if (result.directory.isEmpty() && !result.selfTest) {
        result.directory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }
    if (result.simulator.isEmpty()) {
        result.simulator = QCoreApplication::applicationDirPath() + "/fdm_simulator.exe";
    }
    if ((!result.selfTest || !result.directory.isEmpty()) && !QDir::isAbsolutePath(result.directory)) {
        throw std::invalid_argument("--data-dir 需要绝对路径");
    }
    if (!QDir::isAbsolutePath(result.simulator)) {
        throw std::invalid_argument("--simulator-path 需要绝对路径");
    }
    if (result.instance.isEmpty() || result.instance.size() > 128) {
        throw std::invalid_argument("--instance 长度应为 1 到 128");
    }
    for (QChar c : result.instance) {
        if (!c.isLetterOrNumber() && c != '-' && c != '_' && c != '.') {
            throw std::invalid_argument("--instance 含不支持的字符");
        }
    }
    return result;
}

QString ConfigResolver::packagedPath(const QString &appDir)
{
    const QDir root(appDir);
    for (const auto *name : {"config/default_fleet.example.json",
                             "../config/default_fleet.example.json",
                             "../share/fdm-fleet/config/default_fleet.example.json"}) {
        if (QFileInfo(root.filePath(name)).isFile()) {
            return QDir::cleanPath(root.filePath(name));
        }
    }
    throw std::runtime_error("安装目录缺少 config/default_fleet.example.json，请指定 --config");
}

common::FleetInitConfig ConfigResolver::load(const ClientOptions &options, bool resume)
{
    QString path = resume ? options.runtimeConfig() : options.config;
    if (path.isEmpty()) {
        path = packagedPath(QCoreApplication::applicationDirPath());
    }
    auto loaded = common::loadFleetInitConfig(path);
    if (!loaded.ok) {
        const QString reason = resume ? "无法续接，运行配置无效 " : "设备配置无效 ";
        throw std::runtime_error((reason + path + " " + loaded.errors.join(" / ")).toStdString());
    }
    if (options.port) {
        if (resume && options.port != loaded.config.listen_port) {
            throw std::runtime_error("无法续接，--port 与运行配置的 listen_port 冲突");
        }
        loaded.config.listen_port = options.port;
    }
    return loaded.config;
}

} // namespace fdm::client

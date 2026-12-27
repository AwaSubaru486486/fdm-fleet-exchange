#include "runtime.h"

#include "config_loader.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

namespace fdm::server {

QString Options::configPath() const
{
    return QDir(directory).filePath("runtime_fleet_config_" + instance + ".json");
}

QString Options::processPath() const
{
    return QDir(directory).filePath("runtime_simulator_" + instance + ".json");
}

Options parseOptions(const QStringList &arguments)
{
    Options result;
    result.directory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    result.program = QCoreApplication::applicationDirPath() + "/fdm_simulator.exe";
    result.launch = [](const QString &program, const QStringList &args, qint64 *pid) {
        return QProcess::startDetached(program, args, QFileInfo(program).absolutePath(), pid);
    };
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString key = arguments.at(i);
        if (key != "--data-dir" && key != "--simulator-path"
            && key != kPortArg && key != kInstanceArg) {
            continue;
        }
        if (++i == arguments.size()) {
            result.valid = false;
            break;
        }
        const QString value = arguments.at(i);
        if (key == "--data-dir") {
            result.directory = value;
        } else if (key == "--simulator-path") {
            result.program = value;
        } else if (key == kPortArg) {
            result.port = value.toUShort();
            if (result.port < 1024) {
                result.valid = false;
            }
        } else {
            result.instance = value;
        }
    }
    if (!QDir::isAbsolutePath(result.directory) || !QDir::isAbsolutePath(result.program)
        || result.instance.isEmpty() || result.instance.size() > 128) {
        result.valid = false;
    }
    for (const QChar c : result.instance) {
        if (!c.isLetterOrNumber() && c != '-' && c != '_' && c != '.') {
            result.valid = false;
        }
    }
    return result;
}

static QJsonObject configJson(const FleetInitConfig &config)
{
    QJsonArray devices;
    for (const FleetDeviceConfig &device : config.devices) {
        devices.append(QJsonObject{
            {"device_id", qint64(device.device_id)}, {"name", QString::fromStdString(device.name)},
            {"endpoint", QString::fromStdString(device.endpoint)},
            {"model", QString::fromStdString(device.model)},
            {"hotend_limit_centi_c", qint64(device.hotend_limit_centi_c)},
            {"bed_limit_centi_c", qint64(device.bed_limit_centi_c)},
            {"initial_filament_mg", qint64(device.initial_filament_mg)},
            {"low_filament_threshold_mg", qint64(device.low_filament_threshold_mg)}
        });
    }
    const InitialRules &r = config.initial_rules;
    const QJsonObject rules {
        {"overtemp_duration_ms", qint64(r.overtemp_duration_ms)},
        {"temp_rate_limit_centi_c_per_s", qint64(r.temp_rate_limit_centi_c_per_s)},
        {"suppression_window_ms", qint64(r.suppression_window_ms)}
    };
    return {
        {"schema_version", qint64(config.schema_version)},
        {"listen_host", QString::fromStdString(config.listen_host)},
        {"listen_port", qint64(config.listen_port)},
        {"process_sample_interval_ms", qint64(config.process_sample_interval_ms)},
        {"offline_timeout_ms", qint64(config.offline_timeout_ms)},
        {"initial_rules", rules},
        {"heartbeat_interval_ms", qint64(config.heartbeat_interval_ms)},
        {"telemetry_interval_ms", qint64(config.telemetry_interval_ms)},
        {"max_devices", qint64(config.max_devices)},
        {"default_speed_multiplier_centi", qint64(config.default_speed_multiplier_centi)},
        {"devices", devices}
    };
}

bool writeConfig(const Options &options, const FleetInitConfig &config)
{
    const QJsonObject object = configJson(config);
    const QByteArray bytes = QJsonDocument(object).toJson();
    QSaveFile file(options.configPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        return false;
    }
    const ConfigLoadResult check = loadFleetInitConfig(options.configPath());
    return check.ok && configJson(check.config) == object;
}

} // namespace fdm::server

#include "config_loader.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSet>

#include <cmath>

namespace fdm::common {

namespace {

const QSet<QString> kConfigFields = {
    QStringLiteral("schema_version"),
    QStringLiteral("heartbeat_interval_ms"),
    QStringLiteral("telemetry_interval_ms"),
    QStringLiteral("max_devices"),
    QStringLiteral("default_speed_multiplier_centi"),
    QStringLiteral("devices")
};

const QSet<QString> kDeviceFields = {
    QStringLiteral("device_id"),
    QStringLiteral("name"),
    QStringLiteral("endpoint"),
    QStringLiteral("hotend_limit_centi_c"),
    QStringLiteral("bed_limit_centi_c"),
    QStringLiteral("low_filament_threshold_mg")
};

void checkUnknown(const QJsonObject &object, const QSet<QString> &known,
                  const QString &prefix, bool reject, QStringList *errors)
{
    if (!reject) {
        return;
    }
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (!known.contains(it.key())) {
            errors->append(prefix + QStringLiteral("unknown field: ") + it.key());
        }
    }
}

bool readUInt(const QJsonObject &object, const QString &key,
              std::uint32_t maximum, std::uint32_t *value,
              QStringList *errors)
{
    if (!object.contains(key)) {
        errors->append(QStringLiteral("missing field: ") + key);
        return false;
    }
    const QJsonValue jsonValue = object.value(key);
    if (!jsonValue.isDouble()) {
        errors->append(QStringLiteral("field is not numeric: ") + key);
        return false;
    }
    const double number = jsonValue.toDouble();
    if (!std::isfinite(number) || number < 0.0
        || number > static_cast<double>(maximum)
        || std::floor(number) != number) {
        errors->append(QStringLiteral("field is out of range: ") + key);
        return false;
    }
    *value = static_cast<std::uint32_t>(number);
    return true;
}

bool readString(const QJsonObject &object, const QString &key,
                QString *value, QStringList *errors)
{
    if (!object.contains(key)) {
        errors->append(QStringLiteral("missing field: ") + key);
        return false;
    }
    if (!object.value(key).isString()) {
        errors->append(QStringLiteral("field is not text: ") + key);
        return false;
    }
    *value = object.value(key).toString();
    if (value->isEmpty()) {
        errors->append(QStringLiteral("field is empty: ") + key);
        return false;
    }
    return true;
}

} // namespace

ConfigLoadResult parseFleetInitConfig(const QJsonObject &object,
                                      bool rejectUnknownFields)
{
    ConfigLoadResult result;
    checkUnknown(object, kConfigFields, QString(), rejectUnknownFields,
                 &result.errors);

    std::uint32_t schemaVersion = 0;
    std::uint32_t heartbeatInterval = 0;
    std::uint32_t telemetryInterval = 0;
    std::uint32_t maxDevices = 0;
    std::uint32_t speedMultiplier = 0;
    readUInt(object, QStringLiteral("schema_version"), 1,
             &schemaVersion, &result.errors);
    readUInt(object, QStringLiteral("heartbeat_interval_ms"), 60000,
             &heartbeatInterval, &result.errors);
    readUInt(object, QStringLiteral("telemetry_interval_ms"), 60000,
             &telemetryInterval, &result.errors);
    readUInt(object, QStringLiteral("max_devices"), 1000,
             &maxDevices, &result.errors);
    readUInt(object, QStringLiteral("default_speed_multiplier_centi"), 1000,
             &speedMultiplier, &result.errors);

    if (!object.contains(QStringLiteral("devices"))
        || !object.value(QStringLiteral("devices")).isArray()) {
        result.errors.append(QStringLiteral("devices must be an array"));
    } else {
        const QJsonArray devices = object.value(QStringLiteral("devices")).toArray();
        for (int index = 0; index < devices.size(); ++index) {
            const QJsonValue value = devices.at(index);
            if (!value.isObject()) {
                result.errors.append(
                    QStringLiteral("devices[%1] must be an object").arg(index));
                continue;
            }
            const QJsonObject deviceObject = value.toObject();
            const QString prefix =
                QStringLiteral("devices[%1].").arg(index);
            checkUnknown(deviceObject, kDeviceFields, prefix,
                         rejectUnknownFields, &result.errors);
            FleetDeviceConfig device;
            std::uint32_t id = 0;
            std::uint32_t hotend = 0;
            std::uint32_t bed = 0;
            std::uint32_t lowFilament = 0;
            QString name;
            QString endpoint;
            readUInt(deviceObject, QStringLiteral("device_id"), 1000000,
                     &id, &result.errors);
            readString(deviceObject, QStringLiteral("name"),
                       &name, &result.errors);
            readString(deviceObject, QStringLiteral("endpoint"),
                       &endpoint, &result.errors);
            readUInt(deviceObject, QStringLiteral("hotend_limit_centi_c"), 50000,
                     &hotend, &result.errors);
            readUInt(deviceObject, QStringLiteral("bed_limit_centi_c"), 50000,
                     &bed, &result.errors);
            readUInt(deviceObject, QStringLiteral("low_filament_threshold_mg"),
                     50000000u, &lowFilament, &result.errors);
            device.device_id = id;
            device.name = name.toStdString();
            device.endpoint = endpoint.toStdString();
            device.hotend_limit_centi_c = hotend;
            device.bed_limit_centi_c = bed;
            device.low_filament_threshold_mg = lowFilament;
            result.config.devices.push_back(device);
        }
    }

    result.config.schema_version = schemaVersion;
    result.config.heartbeat_interval_ms = heartbeatInterval;
    result.config.telemetry_interval_ms = telemetryInterval;
    result.config.max_devices = maxDevices;
    result.config.default_speed_multiplier_centi = speedMultiplier;
    const ValidationResult validation = validateFleetInitConfig(result.config);
    for (const std::string &error : validation.errors) {
        result.errors.append(QString::fromStdString(error));
    }
    result.ok = result.errors.isEmpty() && validation.ok;
    return result;
}

ConfigLoadResult loadFleetInitConfig(const QString &path,
                                     bool rejectUnknownFields)
{
    ConfigLoadResult result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.errors.append(QStringLiteral("cannot open config: ") + path);
        return result;
    }
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError
        || !document.isObject()) {
        result.errors.append(QStringLiteral("invalid JSON: ")
                             + parseError.errorString());
        return result;
    }
    return parseFleetInitConfig(document.object(), rejectUnknownFields);
}

} // namespace fdm::common

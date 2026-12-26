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
    QStringLiteral("listen_host"), QStringLiteral("listen_port"),
    QStringLiteral("process_sample_interval_ms"), QStringLiteral("offline_timeout_ms"),
    QStringLiteral("initial_rules"),
    QStringLiteral("heartbeat_interval_ms"),
    QStringLiteral("telemetry_interval_ms"),
    QStringLiteral("max_devices"),
    QStringLiteral("default_speed_multiplier_centi"),
    QStringLiteral("devices")
};

const QSet<QString> kRuleFields = {
    QStringLiteral("overtemp_duration_ms"), QStringLiteral("temp_rate_limit_centi_c_per_s"),
    QStringLiteral("suppression_window_ms")
};

const QSet<QString> kDeviceFields = {
    QStringLiteral("device_id"),
    QStringLiteral("name"),
    QStringLiteral("model"), QStringLiteral("initial_filament_mg"),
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
              std::uint32_t *value,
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
        || number > UINT32_MAX
        || std::floor(number) != number) {
        errors->append(QStringLiteral("field is out of range: ") + key);
        return false;
    }
    *value = static_cast<std::uint32_t>(number);
    return true;
}

bool readString(const QJsonObject &object, const QString &key,
                std::string *value, QStringList *errors)
{
    if (!object.contains(key)) {
        errors->append(QStringLiteral("missing field: ") + key);
        return false;
    }
    if (!object.value(key).isString()) {
        errors->append(QStringLiteral("field is not text: ") + key);
        return false;
    }
    *value = object.value(key).toString().toStdString();
    return true;
}

} // namespace

ConfigLoadResult parseFleetInitConfig(const QJsonObject &object,
                                      bool rejectUnknownFields)
{
    ConfigLoadResult result;
    checkUnknown(object, kConfigFields, QString(), rejectUnknownFields,
                 &result.errors);

    FleetInitConfig &config = result.config;
    auto *errors = &result.errors;
    readUInt(object, "schema_version", &config.schema_version, errors);
    readString(object, "listen_host", &config.listen_host, errors);
    readUInt(object, "listen_port", &config.listen_port, errors);
    readUInt(object, "process_sample_interval_ms", &config.process_sample_interval_ms, errors);
    readUInt(object, "offline_timeout_ms", &config.offline_timeout_ms, errors);
    readUInt(object, "heartbeat_interval_ms", &config.heartbeat_interval_ms, errors);
    readUInt(object, "telemetry_interval_ms", &config.telemetry_interval_ms, errors);
    readUInt(object, "max_devices", &config.max_devices, errors);
    readUInt(object, "default_speed_multiplier_centi", &config.default_speed_multiplier_centi, errors);

    if (!object.value("initial_rules").isObject()) {
        errors->append("initial_rules must be an object");
    } else {
        const QJsonObject rules = object.value("initial_rules").toObject();
        checkUnknown(rules, kRuleFields, "initial_rules.", rejectUnknownFields, errors);
        InitialRules &initial = config.initial_rules;
        readUInt(rules, "overtemp_duration_ms", &initial.overtemp_duration_ms, errors);
        readUInt(rules, "temp_rate_limit_centi_c_per_s",
                 &initial.temp_rate_limit_centi_c_per_s, errors);
        readUInt(rules, "suppression_window_ms", &initial.suppression_window_ms, errors);
    }

    if (!object.value("devices").isArray()) {
        errors->append("devices must be an array");
    } else {
        const QJsonArray devices = object.value("devices").toArray();
        for (int index = 0; index < devices.size(); ++index) {
            const QString prefix = QStringLiteral("devices[%1].").arg(index);
            if (!devices.at(index).isObject()) {
                errors->append(QStringLiteral("devices[%1] must be an object").arg(index));
                continue;
            }
            const QJsonObject obj = devices.at(index).toObject();
            checkUnknown(obj, kDeviceFields, prefix, rejectUnknownFields, errors);
            FleetDeviceConfig device;
            readUInt(obj, "device_id", &device.device_id, errors);
            readString(obj, "name", &device.name, errors);
            readString(obj, "model", &device.model, errors);
            readString(obj, "endpoint", &device.endpoint, errors);
            readUInt(obj, "hotend_limit_centi_c", &device.hotend_limit_centi_c, errors);
            readUInt(obj, "bed_limit_centi_c", &device.bed_limit_centi_c, errors);
            readUInt(obj, "initial_filament_mg", &device.initial_filament_mg, errors);
            readUInt(obj, "low_filament_threshold_mg", &device.low_filament_threshold_mg, errors);
            config.devices.push_back(device);
        }
    }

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

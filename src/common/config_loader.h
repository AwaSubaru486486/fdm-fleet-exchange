#pragma once

#include "models.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace fdm::common {

struct ConfigLoadResult {
    bool ok = false;
    FleetInitConfig config;
    QStringList errors;
};

ConfigLoadResult parseFleetInitConfig(const QJsonObject &object,
                                      bool rejectUnknownFields = true);
ConfigLoadResult loadFleetInitConfig(const QString &path,
                                     bool rejectUnknownFields = true);

} // namespace fdm::common

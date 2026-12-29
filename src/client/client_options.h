#pragma once

#include "console_contracts.h"

#include <QStringList>

namespace fdm::client {

struct ClientOptions {
    QString directory;
    QString simulator;
    QString instance = "fdm-fleet-default";
    QString config;
    quint16 port = 0;
    bool safe2d = false;
    bool uiPreview = false;
    bool simulateNoTray = false;
    bool autoStart = false;
    bool selfTest = false;
    bool selfTestChild = false;
    bool failAfterBeat = false;
    bool noGui = false;

    QString databasePath() const;
    QString runtimeConfig() const;
    QString processMarker() const;
    static ClientOptions parse(const QStringList &args);
};

struct ConfigResolver {
    static QString packagedPath(const QString &appDir);
    static common::FleetInitConfig load(const ClientOptions &options, bool resume);
};

} // namespace fdm::client

#pragma once

#include "console_contracts.h"

#include <QLockFile>
#include <QStringList>
#include <optional>

namespace fdm::server {

using namespace fdm::common;

struct Options {
    QString directory;
    QString program;
    QString instance = QStringLiteral("fdm-fleet-default");
    quint16 port = 0;
    bool valid = true;
    std::function<bool(const QString &, const QStringList &, qint64 *)> launch;

    QString configPath() const;
    QString processPath() const;
};

Options parseOptions(const QStringList &arguments);
bool writeConfig(const Options &options, const FleetInitConfig &config);
std::unique_ptr<IConsoleController> makeController(IDataRepository &repository, Options options);

class ProcessGuard {
public:
    explicit ProcessGuard(Options options);
    ~ProcessGuard();
    const Options &options() const { return options_; }
    bool acquire();
    bool ownsInstance() const { return lock_.isLocked(); }
    bool pendingStartClaim() const { return pendingStartClaim_; }
    bool start(quint16 port, bool recovery);
    bool bind(const HelloReqPayload &hello, const BatchId &batch, ChannelRole role, bool repeated);
    void normalStop();
    SimulatorProcessState poll(bool draining = false);

private:
    struct Binding {
        QString batch;
        QString fingerprint;
        std::uint32_t ctrlGen = 0;
        std::uint32_t dataGen = 0;
    };
    bool remember(const QString &state);
    bool remember(const QString &state, const Binding &binding);
    bool openIdentity(quint64 pid, quint64 expectedCreation, quint64 hintMs);
    void releaseHandle();

    Options options_;
    QLockFile lock_;
    void *handle_ = nullptr;
    quint64 pid_ = 0;
    quint64 creation_ = 0;
    Binding binding_;
    SimulatorProcessState state_ = SimulatorProcessState::Stopped;
    bool pendingStartClaim_ = false;
    std::optional<quint32> exitCode_;
    bool normal_ = false;
};

} // namespace fdm::server

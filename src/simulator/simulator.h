#pragma once

#include "channel.h"
#include "fleet.h"

#include <QElapsedTimer>
#include <QTcpServer>

namespace fdm::simulator {

class Simulator : public QObject {
public:
    Simulator(const common::FleetInitConfig &config, const common::HelloReqPayload &identity);
    bool start(quint16 port, quint16 testPort);

private:
    enum class Phase { Running, DrainingData, DrainingCtrl };

    void advance();
    void tick();
    void sendHeartbeat(qint64 now);
    void snapshot();
    void pump();
    void dataWritten(qint64 bytes);
    void handleControl(const common::TypedMessage &message);
    void acknowledgeShutdown(bool timedOut);
    void drainTimeout();
    void finishShutdown();
    void acceptTestClient();
    QByteArray testCommand(const QByteArray &line);

    common::BatchId batch_;
    Fleet fleet_;
    TelemetryOutbox outbox_;
    common::ChannelSessionTracker sessions_;
    Channel ctrl_;
    Channel data_;
    QTimer timer_;
    QElapsedTimer clock_;
    qint64 next_report_ms_ = 1000;
    qint64 last_heartbeat_ms_ = -1;
    qint64 last_heartbeat_utc_ms_ = 0;
    std::uint32_t last_heartbeat_gen_ = 0;
    Phase phase_ = Phase::Running;
    QTimer drain_limit_;
    std::uint64_t drain_started_ms_ = 0;
    bool drain_backfill_ = false;
    QTcpServer test_server_;
    std::uint64_t drop_ack_ = 0;
};

} // namespace fdm::simulator

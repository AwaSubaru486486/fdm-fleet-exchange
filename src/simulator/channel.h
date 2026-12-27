#pragma once

#include "contract_state.h"

#include <QTcpSocket>
#include <QTimer>

namespace fdm::simulator {

class Channel : public QObject {
    Q_OBJECT

public:
    Channel(common::ChannelRole role, const common::BatchId &batch,
            const common::HelloReqPayload &identity, common::ChannelSessionTracker &sessions);

    void start(quint16 port);
    void breakFor(int holdMs);
    void drain(bool timedOut = false);
    bool ready() const;
    bool idle() const { return socket_.bytesToWrite() == 0; }
    bool closed() const { return socket_.state() == QAbstractSocket::UnconnectedState; }
    bool send(const common::TypedMessage &message);
    bool sendRaw(const QByteArray &bytes);

signals:
    void opened();
    void lost();
    void received(const common::TypedMessage &message);
    void wrote(qint64 bytes);
    void drained();

private:
    void dial();
    void hello();
    void retry();
    void read();
    void receive(const common::Frame &frame);
    bool writeFrame(const common::TypedMessage &message);

    common::ChannelRole role_;
    common::BatchId batch_;
    common::HelloReqPayload identity_;
    common::ChannelSessionTracker &sessions_;
    common::FrameDecoder decoder_;
    quint16 port_ = 0;
    std::uint64_t next_sequence_ = 1;
    int delay_ms_ = 100;
    bool closing_ = false;
    QTimer reconnect_;
    QTimer handshake_limit_;
    QTcpSocket socket_;
};

} // namespace fdm::simulator

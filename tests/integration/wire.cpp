#include "control.h"

#include <QDateTime>
#include <algorithm>

namespace wave {

quint16 Wire::listen(quint16 target)
{
    clock.start();
    CHECK(listener_.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&listener_, &QTcpServer::newConnection, &listener_, [this, target] {
        while (listener_.hasPendingConnections()) {
            auto *device = listener_.nextPendingConnection();
            auto *service = new QTcpSocket(&listener_);
            service->connectToHost(QHostAddress::LocalHost, target);
            forward(device, service, fromSim);
            forward(service, device, fromServer);
        }
    });
    return listener_.serverPort();
}

void Wire::forward(QTcpSocket *src, QTcpSocket *dest, Direction direction)
{
    // 每个方向、每条 TCP 连接各有自己的解码器，重连后不会拼入旧连接的半帧。
    // 先原样转发，再旁读一份；不应答、不改代次/序号、不代替任何一端做业务判断。
    auto copy = [this, src, dest, direction, decoder = FrameDecoder{}]() mutable {
        const auto bytes = src->readAll();
        const auto ms = clock.elapsed();
        const auto utc = std::uint64_t(QDateTime::currentMSecsSinceEpoch());
        if (dest->write(bytes) != bytes.size()) {
            good = false;
        }
        const auto *data = reinterpret_cast<const std::uint8_t *>(bytes.constData());
        for (const auto &event : decoder.pushOnline({data, size_t(bytes.size())})) {
            if (event.issue.error != DecodeError::None) {
                good = false;
            } else {
                packets.push_back({direction, ms, utc, event.frame});
            }
        }
    };
    if (src->bytesAvailable()) {
        copy();
    }
    QObject::connect(src, &QTcpSocket::readyRead, dest, std::move(copy));
    QObject::connect(src, &QTcpSocket::disconnected, dest, &QTcpSocket::disconnectFromHost);
}

int Wire::count(Direction direction, MsgType type) const
{
    return std::count_if(packets.begin(), packets.end(), [=](const Packet &p) {
        return p.direction == direction && p.frame.header.msg_type == type;
    });
}

Packet Wire::last(Direction direction, MsgType type) const
{
    const auto it = std::find_if(packets.rbegin(), packets.rend(), [=](const Packet &p) {
        return p.direction == direction && p.frame.header.msg_type == type;
    });
    CHECK(it != packets.rend());
    return *it;
}

} // namespace wave

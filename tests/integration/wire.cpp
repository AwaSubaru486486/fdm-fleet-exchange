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
    // 原样转发并旁读，不应答、不改代次或序号。按已解出的 HELLO 标识连接，
    // 即使 TCP 分片也不需要猜测当前字节块是否以完整帧开头。
    auto copy = [this, src, dest, direction, decoder = FrameDecoder{}]() mutable {
        const auto bytes = src->readAll();
        const auto ms = clock.elapsed();
        const auto utc = std::uint64_t(QDateTime::currentMSecsSinceEpoch());
        const bool defer = (hold == Hold::CtrlAck && direction == fromServer && dest == ctrlDevice_)
            || (hold == Hold::CtrlAfterHello && direction == fromSim && src == ctrlDevice_);
        if (defer) {
            if (heldTarget_ && heldTarget_ != dest) {
                good = false;
            }
            heldTarget_ = dest;
            heldBytes_ += bytes;
        } else if (dest->write(bytes) != bytes.size()) {
            good = false;
        }
        const auto *data = reinterpret_cast<const std::uint8_t *>(bytes.constData());
        for (const auto &event : decoder.pushOnline({data, size_t(bytes.size())})) {
            if (event.issue.error != DecodeError::None) {
                good = false;
            } else {
                if (direction == fromSim && event.frame.header.msg_type == MsgType::HelloReq
                    && event.frame.header.channel_role == ChannelRole::Ctrl) {
                    ctrlDevice_ = src;
                }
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

qint64 Wire::releaseCtrl()
{
    CHECK(good && hold != Hold::None && heldTarget_ && !heldBytes_.isEmpty());
    CHECK(heldTarget_->state() == QAbstractSocket::ConnectedState);
    const auto when = clock.elapsed();
    CHECK(heldTarget_->write(heldBytes_) == heldBytes_.size() && heldTarget_->flush());
    heldBytes_.clear();
    heldTarget_ = nullptr;
    hold = Hold::None;
    return when;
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

#pragma once

#include "session.h"
#include "codec.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>

namespace wave {

enum class Direction { FromSimulator, FromServer };

struct Packet {
    Direction direction;
    qint64 ms;
    std::uint64_t utc;
    Frame frame;

    template<class T>
    T body() const
    {
        TypedMessage decoded;
        CHECK(decodeTypedMessage(frame.header.msg_type, frame.payload, &decoded));
        return std::get<T>(decoded.body);
    }
};

// 仅给测试控制口场景使用。两端收到的字节与对端写出的字节完全相同。
class Wire {
public:
    quint16 listen(quint16 target);
    int count(Direction direction, MsgType type) const;
    Packet last(Direction direction, MsgType type) const;
    QElapsedTimer clock;
    std::vector<Packet> packets;
    bool good = true;

private:
    QTcpServer listener_;
    void forward(QTcpSocket *src, QTcpSocket *dest, Direction direction);
};

struct Controlled {
    Wire wire;
    QProcess simulator;
    QTcpSocket control;
    Session s;
    QStringList args;

    void start();
    DeviceVisualState report(std::uint32_t globalVersion);
    void command(const QByteArray &line);
    void injectInvalid(FrameHeader header, const TypedMessage &message);
    void stop(bool expectDegradation = false);
};

inline constexpr auto fromSim = Direction::FromSimulator;
inline constexpr auto fromServer = Direction::FromServer;

} // namespace wave

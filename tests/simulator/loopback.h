#pragma once

#include "codec.h"

#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryFile>

#include <deque>

namespace fdm::simulator {

// 用同步的本机测试对端驱动真实子进程，测试端只复用公共编解码。
struct Peer {
    QTcpSocket *socket = nullptr;
    common::FrameDecoder decoder;
    std::deque<common::Frame> frames;
    common::FrameHeader hello;
    common::HelloReqPayload identity;
    std::uint64_t next_seq = 1;
    std::uint64_t last_received = 0;
    int nacks = 0;
    int acks = 0;
    int notices = 0;

    bool read(common::TypedMessage &message, int timeout = 4000);
    bool until(common::MsgType type, common::TypedMessage &message, int timeout = 4000);
    bool send(const common::TypedMessage &message);
    bool write(const std::vector<std::uint8_t> &bytes);
    bool acknowledge();
    bool capturedHello();
};

struct Loopback {
    QTcpServer listener;
    QTemporaryFile file {"simulator-test-XXXXXX.json"};
    QProcess process;
    QTcpSocket control;
    QStringList args;
    Peer ctrl;
    Peer data;
    quint16 test_port = 0;

    ~Loopback();
    bool launch(bool enableTest = true, bool hundred = false, int intervalMs = 500, int speed = 100);
    bool start();
    bool acceptChannel();
    bool handshake();
    bool test(const QByteArray &line);
    bool shutdown();
};

} // namespace fdm::simulator

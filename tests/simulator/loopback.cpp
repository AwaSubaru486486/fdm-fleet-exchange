#include "loopback.h"

#include "test_simulator.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QUuid>

namespace fdm::simulator {

using namespace common;

bool Peer::read(TypedMessage &message, int timeout)
{
    QElapsedTimer clock;
    clock.start();
    while (frames.empty()) {
        const int left = timeout - static_cast<int>(clock.elapsed());
        if (left <= 0 || (!socket->bytesAvailable() && !socket->waitForReadyRead(left))) {
            return false;
        }
        const auto bytes = socket->readAll();
        const auto *raw = reinterpret_cast<const std::uint8_t *>(bytes.constData());
        auto events = decoder.pushOnline({raw, static_cast<std::size_t>(bytes.size())});
        for (auto &event : events) {
            if (event.issue.error != DecodeError::None) {
                return false;
            }
            frames.push_back(std::move(event.frame));
        }
    }
    const Frame frame = std::move(frames.front());
    frames.pop_front();
    const FrameHeader &header = frame.header;
    if (!last_received) {
        hello = header;
    }
    if (header.channel_seq != ++last_received || header.run_batch_id != hello.run_batch_id
        || header.channel_gen != hello.channel_gen
        || !decodeTypedMessage(header.msg_type, frame.payload, &message)
        || !validateFrameAndBody(header, message, hello.channel_role)) {
        return false;
    }
    nacks += message.type == MsgType::ErrorNack;
    acks += message.type == MsgType::CmdAck;
    notices += message.type == MsgType::ShutdownNotice;
    return true;
}

bool Peer::until(MsgType type, TypedMessage &message, int timeout)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeout && read(message, timeout - static_cast<int>(clock.elapsed()))) {
        if (message.type == type) {
            return true;
        }
    }
    return false;
}

bool Peer::write(const std::vector<std::uint8_t> &bytes)
{
    const auto size = static_cast<qint64>(bytes.size());
    return size > 0 && socket->write(reinterpret_cast<const char *>(bytes.data()), size) == size
        && (socket->bytesToWrite() == 0 || socket->waitForBytesWritten(2000));
}

bool Peer::send(const TypedMessage &message)
{
    FrameHeader header = hello;
    header.msg_type = message.type;
    header.channel_seq = next_seq++;
    return write(encodeFrame(header, encodeTypedMessage(message)));
}

bool Peer::capturedHello()
{
    TypedMessage message;
    if (!read(message) || message.type != MsgType::HelloReq || hello.channel_seq != 1) {
        return false;
    }
    identity = std::get<HelloReqPayload>(message.body);
    return hello.channel_gen == identity.requested_gen && hello.channel_gen > 0
        && (hello.run_batch_id[6] >> 4) == 4 && (hello.run_batch_id[8] & 0xc0) == 0x80
        && identity.start_time_hint_utc_ms && identity.instance_token != BatchId{};
}

bool Peer::acknowledge()
{
    const HelloAckPayload ack {hello.channel_gen, identity.pid_clue,
                               identity.start_time_hint_utc_ms, identity.instance_token};
    return send({MsgType::HelloAck, ack});
}

Loopback::~Loopback()
{
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(3000);
    }
    const auto diagnostics = process.readAllStandardError();
    if (!diagnostics.isEmpty()) {
        qInfo().noquote() << diagnostics.trimmed();
    }
}

bool Loopback::acceptChannel()
{
    if (!listener.hasPendingConnections() && !listener.waitForNewConnection(5000)) {
        return false;
    }
    Peer incoming;
    incoming.socket = listener.nextPendingConnection();
    if (!incoming.socket || !incoming.capturedHello()
        || incoming.identity.pid_clue != static_cast<std::uint64_t>(process.processId())) {
        return false;
    }
    if (incoming.hello.channel_role == ChannelRole::Ctrl) {
        ctrl = std::move(incoming);
    } else {
        data = std::move(incoming);
    }
    return true;
}

bool Loopback::launch(bool enableTest, bool hundred, int intervalMs, int speed)
{
    QTcpServer portProbe;
    if (!listener.listen(QHostAddress::LocalHost) || !portProbe.listen(QHostAddress::LocalHost)) {
        return false;
    }
    test_port = portProbe.serverPort();
    portProbe.close();
    const QString instance = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    if (hundred) {
        args = {"--config", "fleet.json", "--port", QString::number(listener.serverPort())};
    } else {
        if (!writeSingleDevice(file, listener.serverPort(), intervalMs, speed)) {
            return false;
        }
        args = {"--config", QFileInfo(file.fileName()).absoluteFilePath()};
    }
    args << "--instance" << instance;
    if (enableTest) {
        args << "--enable-test-control" << "--test-control-port" << QString::number(test_port);
    } else {
        test_port = 0;
    }
    return start();
}

bool Loopback::start()
{
    ctrl = {};
    data = {};
    control.abort();
    process.start(FDM_SIMULATOR_EXE, args);
    if (!process.waitForStarted(3000) || !acceptChannel() || !acceptChannel()
        || !ctrl.socket || !data.socket || ctrl.hello.channel_gen != 1 || data.hello.channel_gen != 1
        || ctrl.hello.run_batch_id != data.hello.run_batch_id
        || ctrl.identity.instance_token != data.identity.instance_token
        || ctrl.identity.start_time_hint_utc_ms != data.identity.start_time_hint_utc_ms) {
        return false;
    }
    if (test_port) {
        control.connectToHost(QHostAddress::LocalHost, test_port);
        return control.waitForConnected(2000);
    }
    return true;
}

bool Loopback::test(const QByteArray &line)
{
    if (control.write(line + '\n') != line.size() + 1 || !control.waitForBytesWritten(2000)) {
        return false;
    }
    while (!control.canReadLine()) {
        if (!control.waitForReadyRead(2000)) {
            return false;
        }
    }
    return control.readLine() == "OK\n";
}

bool Loopback::handshake()
{
    TypedMessage message;
    return ctrl.acknowledge() && data.acknowledge()
        && ctrl.read(message) && message.type == MsgType::HeartbeatBatch
        && data.read(message) && message.type == MsgType::FreshSnapshot;
}

bool Loopback::shutdown()
{
    TypedMessage message;
    return ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{ShutdownReason::Normal, 1}})
        && ctrl.until(MsgType::ShutdownNotice, message)
        && std::get<ShutdownNoticePayload>(message.body).reason == ShutdownReason::Normal
        && process.waitForFinished(4000) && process.exitStatus() == QProcess::NormalExit
        && process.exitCode() == 0 && ctrl.notices == 1;
}

} // namespace fdm::simulator

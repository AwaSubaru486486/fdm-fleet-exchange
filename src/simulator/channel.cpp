#include "channel.h"

#include <QDebug>
#include <QHostAddress>

#include <algorithm>

namespace fdm::simulator {

using namespace common;

namespace {

bool validDiagnostic(const TypedMessage &message)
{
    if (message.type == MsgType::ErrorNack) {
        const auto &error = std::get<ErrorNackPayload>(message.body);
        if (error.error_code == ErrorCode::None || error.error_code > ErrorCode::InvalidPayload) {
            return false;
        }
        return error.error_code == ErrorCode::UnsupportedMessage
            || isMessageForRole(error.rejected_type, ChannelRole::Ctrl)
            || isMessageForRole(error.rejected_type, ChannelRole::Data);
    }
    if (message.type == MsgType::ShutdownNotice) {
        // 下行只有正常停机请求可以占用 CTRL 接收序号。
        return std::get<ShutdownNoticePayload>(message.body).reason == ShutdownReason::Normal;
    }
    return true;
}

} // namespace

Channel::Channel(ChannelRole role, const BatchId &batch, const HelloReqPayload &identity,
                 ChannelSessionTracker &sessions)
    : role_(role), batch_(batch), identity_(identity), sessions_(sessions)
{
    // 工程补充：Qt 在同一事件循环里调用这些成员函数，每条连接独立计时和解帧。
    reconnect_.setSingleShot(true);
    reconnect_.setTimerType(Qt::PreciseTimer);
    handshake_limit_.setSingleShot(true);
    socket_.setReadBufferSize(2 * kMaxDataFrameBytes);
    connect(&reconnect_, &QTimer::timeout, this, &Channel::dial);
    connect(&handshake_limit_, &QTimer::timeout, this, &Channel::retry);
    connect(&socket_, &QTcpSocket::connected, this, &Channel::hello);
    connect(&socket_, &QTcpSocket::disconnected, this, &Channel::retry);
    connect(&socket_, &QTcpSocket::errorOccurred, this, &Channel::retry);
    connect(&socket_, &QTcpSocket::readyRead, this, &Channel::read);
    connect(&socket_, &QTcpSocket::bytesWritten, this, &Channel::wrote);
}

void Channel::start(quint16 port)
{
    port_ = port;
    dial();
}

void Channel::dial()
{
    decoder_.reset();
    handshake_limit_.start(5000);
    socket_.connectToHost(QHostAddress::LocalHost, port_);
}

void Channel::hello()
{
    ++identity_.requested_gen;
    next_sequence_ = 1;
    writeFrame({MsgType::HelloReq, identity_});
}

bool Channel::ready() const
{
    return !closing_ && sessions_.connected(role_)
        && socket_.state() == QAbstractSocket::ConnectedState;
}

void Channel::breakFor(int holdMs)
{
    if (closing_) {
        return;
    }
    handshake_limit_.stop();
    // 先定重拨时间，避免 abort 同步触发的 disconnected 覆盖指定的保持时长。
    reconnect_.start(holdMs);
    if (sessions_.markDisconnected(role_, batch_, identity_.requested_gen)) {
        emit lost();
    }
    socket_.abort();
}

void Channel::retry()
{
    if (closing_) {
        if (closed()) {
            emit drained();
        }
        return;
    }
    if (!reconnect_.isActive()) {
        qInfo() << "channel retry" << int(role_) << identity_.requested_gen << delay_ms_;
        breakFor(delay_ms_);
        delay_ms_ = std::min(3000, delay_ms_ * 2);
    }
}

void Channel::drain(bool timedOut)
{
    closing_ = true;
    reconnect_.stop();
    handshake_limit_.stop();
    if (timedOut || socket_.state() == QAbstractSocket::ConnectingState) {
        socket_.abort();
    } else {
        socket_.disconnectFromHost();
    }
}

bool Channel::sendRaw(const QByteArray &bytes)
{
    return ready() && !bytes.isEmpty()
        && socket_.bytesToWrite() + bytes.size() <= kCandidateMaxInFlightBytes
        && socket_.write(bytes) == bytes.size();
}

bool Channel::send(const TypedMessage &message)
{
    return ready() && writeFrame(message);
}

bool Channel::writeFrame(const TypedMessage &message)
{
    FrameHeader header;
    header.channel_role = role_;
    header.msg_type = message.type;
    header.run_batch_id = batch_;
    header.channel_gen = identity_.requested_gen;
    header.channel_seq = next_sequence_++;
    const auto bytes = encodeFrame(header, encodeTypedMessage(message));
    const auto length = static_cast<qint64>(bytes.size());
    if (bytes.empty() || socket_.bytesToWrite() + length > kCandidateMaxInFlightBytes
        || socket_.write(reinterpret_cast<const char *>(bytes.data()), length) != length) {
        qWarning() << "frame write failed" << int(role_) << int(message.type);
        retry();
        return false;
    }
    return true;
}

void Channel::read()
{
    const QByteArray buffer = socket_.readAll();
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(buffer.constData());
    const auto events = decoder_.pushOnline({bytes, static_cast<std::size_t>(buffer.size())});
    for (const auto &event : events) {
        if (closing_ || reconnect_.isActive()) {
            break;
        }
        if (event.issue.error != DecodeError::None) {
            qWarning() << "frame rejected" << int(role_) << int(event.issue.error);
            if (event.disconnect) {
                retry();
                break;
            }
            continue;
        }
        receive(event.frame);
    }
}

void Channel::receive(const Frame &frame)
{
    const auto &header = frame.header;
    TypedMessage message;
    if (!decodeTypedMessage(header.msg_type, frame.payload, &message)
        || !validateFrameAndBody(header, message, role_)) {
        qWarning() << "invalid body or socket role" << int(header.msg_type);
        return;
    }
    if (message.type == MsgType::HelloAck) {
        // 代次必须属于本次 TCP 连接，重发握手不能重置序号或再次发快照。
        if (ready() || header.run_batch_id != batch_
            || header.channel_gen != identity_.requested_gen
            || !sessions_.confirmHandshake(role_, batch_, header.channel_gen)) {
            qWarning() << "unexpected HELLO acknowledgement" << int(role_);
            return;
        }
        sessions_.accept(role_, batch_, header.channel_gen, header.channel_seq);
        handshake_limit_.stop();
        delay_ms_ = 100;
        qInfo() << "channel ready" << int(role_) << header.channel_gen;
        emit opened();
        return;
    }

    // accept 会推进接收序号，非法诊断即使携带很大的序号也不能挤掉后续合法命令。
    if (!validDiagnostic(message)) {
        qWarning() << "invalid diagnostic" << int(message.type) << header.channel_seq;
        return;
    }
    const auto decision = sessions_.accept(role_, header.run_batch_id,
                                           header.channel_gen, header.channel_seq);
    if (!decision.accepted) {
        qWarning() << "rejected session or sequence" << int(role_) << header.channel_seq;
        return;
    }
    if (decision.sequenceGap) {
        qWarning() << "channel gap" << int(role_) << decision.missingFrom << decision.missingTo;
    }
    if (message.type == MsgType::ErrorNack) {
        // P2-1：错误码和被拒类型均来自线路，无论取值如何都只作诊断。
        const auto &error = std::get<ErrorNackPayload>(message.body);
        qWarning() << "peer NACK" << int(error.error_code) << int(error.rejected_type);
        return;
    }
    if (role_ == ChannelRole::Ctrl) {
        emit received(message);
    }
}

} // namespace fdm::simulator

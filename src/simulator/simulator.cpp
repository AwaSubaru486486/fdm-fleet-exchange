#include "simulator.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>

#include <algorithm>

namespace fdm::simulator {

using namespace common;

Simulator::Simulator(const FleetInitConfig &config, const HelloReqPayload &identity)
    : batch_(newId()), fleet_(config, batch_), outbox_(batch_),
      ctrl_(ChannelRole::Ctrl, batch_, identity, sessions_),
      data_(ChannelRole::Data, batch_, identity, sessions_)
{
    timer_.setTimerType(Qt::PreciseTimer);
    drain_limit_.setSingleShot(true);
    drain_limit_.setTimerType(Qt::PreciseTimer);
    connect(&drain_limit_, &QTimer::timeout, this, &Simulator::drainTimeout);
    connect(&timer_, &QTimer::timeout, this, &Simulator::tick);
    connect(&ctrl_, &Channel::opened, this, [this] {
        if (phase_ == Phase::Running) {
            advance();
            sendHeartbeat(clock_.elapsed());
        }
    });
    connect(&ctrl_, &Channel::received, this, &Simulator::handleControl);
    connect(&data_, &Channel::opened, this, &Simulator::snapshot);
    connect(&data_, &Channel::wrote, this, &Simulator::dataWritten);
    connect(&data_, &Channel::lost, this, [this] {
        outbox_.disconnected();
        if (phase_ == Phase::DrainingData) {
            // 新连接的 HELLO 写完就会触发 pump，此时快照可能尚未发送。
            drain_backfill_ = true;
        }
    });
    connect(&ctrl_, &Channel::drained, this, &Simulator::finishShutdown);
    connect(&data_, &Channel::drained, this, &Simulator::finishShutdown);
    connect(&test_server_, &QTcpServer::newConnection, this, &Simulator::acceptTestClient);
}

bool Simulator::start(quint16 port, quint16 testPort)
{
    if (testPort && !test_server_.listen(QHostAddress::LocalHost, testPort)) {
        qCritical() << "test control unavailable" << test_server_.errorString();
        return false;
    }
    if (testPort) {
        outbox_.enableReplay();
    }
    clock_.start();
    timer_.start(10);
    ctrl_.start(port);
    data_.start(port);
    return true;
}

void Simulator::advance()
{
    fleet_.advanceTo(clock_.elapsed(), QDateTime::currentMSecsSinceEpoch(), outbox_);
}

void Simulator::tick()
{
    if (phase_ != Phase::Running) {
        return;
    }
    advance();
    const qint64 now = clock_.elapsed();
    if (now < next_report_ms_) {
        return;
    }
    next_report_ms_ = (now / 1000 + 1) * 1000;
    sendHeartbeat(now);
    if (data_.ready()) {
        outbox_.schedule(false, now);
        pump();
    }
}

void Simulator::sendHeartbeat(qint64 now)
{
    if (!ctrl_.ready()) {
        return;
    }
    const auto generation = sessions_.currentGeneration(ChannelRole::Ctrl);
    // 首拍与周期上报同毫秒时只发一次，新代次仍须立即发首拍。
    if (generation == last_heartbeat_gen_ && now == last_heartbeat_ms_) {
        return;
    }
    const auto utc = std::max(last_heartbeat_utc_ms_, QDateTime::currentMSecsSinceEpoch());
    if (ctrl_.send({MsgType::HeartbeatBatch, fleet_.heartbeats(utc)})) {
        last_heartbeat_gen_ = generation;
        last_heartbeat_ms_ = now;
        last_heartbeat_utc_ms_ = utc;
    }
}

void Simulator::snapshot()
{
    if (phase_ == Phase::Running) {
        advance();
    }
    if (data_.send({MsgType::FreshSnapshot, fleet_.snapshot()})) {
        // 快照在前，已生成的样本全部位于 live_start_seq 之前。
        if (phase_ == Phase::DrainingData) {
            drain_backfill_ = true;
        } else {
            outbox_.schedule(true, clock_.elapsed());
        }
        pump();
    }
}

void Simulator::pump()
{
    if (phase_ == Phase::DrainingCtrl) {
        return;
    }
    std::uint64_t now = clock_.elapsed();
    if (phase_ == Phase::DrainingData) {
        // 冻结队列年龄，避免排空期间原本可交付的样本再次超时。
        now = drain_started_ms_;
        outbox_.schedule(drain_backfill_, now, true);
    }
    TypedMessage message;
    if (data_.ready() && data_.idle() && outbox_.beginNext(now, message)) {
        data_.send(message);
    } else if (phase_ == Phase::DrainingData && data_.idle() && outbox_.empty()) {
        acknowledgeShutdown(false);
    }
}

void Simulator::dataWritten(qint64 bytes)
{
    // 只有写缓冲为空才放入一个遥测帧。若测试字节追加在其后，仅核销帧内的字节。
    const auto completed = std::min<std::uint64_t>(bytes, outbox_.remainingBytes());
    if (outbox_.sending() && !outbox_.written(completed)) {
        qWarning() << "unexpected DATA write count" << bytes;
        data_.breakFor(100);
        return;
    }
    pump();
}

void Simulator::handleControl(const TypedMessage &message)
{
    if (phase_ != Phase::Running) {
        return;
    }
    if (message.type == MsgType::CmdRequest) {
        advance();
        const auto &request = std::get<CmdRequestPayload>(message.body);
        const auto ack = fleet_.command(request, QDateTime::currentMSecsSinceEpoch());
        if (drop_ack_ == ack.cmd_id) {
            drop_ack_ = 0;
            return;
        }
        ctrl_.send({MsgType::CmdAck, ack});
    } else if (message.type == MsgType::CmdQueryReq) {
        const auto &request = std::get<CmdQueryReqPayload>(message.body);
        ctrl_.send({MsgType::CmdQueryResp, fleet_.query(request)});
    } else if (message.type == MsgType::ShutdownNotice) {
        const auto &notice = std::get<ShutdownNoticePayload>(message.body);
        if (notice.reason != ShutdownReason::Normal) {
            qWarning() << "ignored shutdown reason" << int(notice.reason);
            return;
        }
        phase_ = Phase::DrainingData;
        timer_.stop();
        test_server_.close();
        drain_started_ms_ = clock_.elapsed();
        drain_backfill_ = !data_.ready();
        drain_limit_.start(3000);
        pump();
    }
}

void Simulator::acknowledgeShutdown(bool timedOut)
{
    // 先换阶段，防止断开回调或重复 Normal 导致二次确认。
    phase_ = Phase::DrainingCtrl;
    drain_limit_.start(3000);
    data_.drain(timedOut);
    ShutdownNoticePayload response;
    response.reason = ShutdownReason::Normal;
    response.shutdown_utc_ms = QDateTime::currentMSecsSinceEpoch();
    if (!ctrl_.send({MsgType::ShutdownNotice, response})) {
        qWarning() << "shutdown confirmation could not be sent";
    }
    ctrl_.drain();
    finishShutdown();
}

void Simulator::drainTimeout()
{
    if (phase_ == Phase::DrainingData) {
        qWarning() << "shutdown DATA drain incomplete after 3000 ms"
                   << "outbox pending" << !outbox_.empty() << "socket pending" << !data_.idle();
        acknowledgeShutdown(true);
    } else if (phase_ == Phase::DrainingCtrl) {
        qWarning() << "shutdown CTRL drain incomplete after 3000 ms";
        ctrl_.drain(true);
        QCoreApplication::exit(0);
    }
}

void Simulator::finishShutdown()
{
    if (phase_ == Phase::DrainingCtrl && ctrl_.closed() && data_.closed()) {
        QCoreApplication::exit(0);
    }
}

} // namespace fdm::simulator

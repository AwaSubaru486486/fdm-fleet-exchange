#include "control.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <algorithm>
#include <atomic>

namespace wave {

// 真实 02 的 Normal 路径固定返回 0，由 shutdownTail 覆盖。仅异常分支让
// 03 启动本测试程序作为 CTRL 对端，经公共编解码收发后由操作系统交付 70。
int exitPeer()
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, argument("--port").toUShort());
    CHECK(socket.waitForConnected(3000));
    FrameHeader header;
    header.channel_role = ChannelRole::Ctrl;
    header.channel_gen = 1;
    const auto uuid = QUuid::createUuid().toRfc4122();
    std::copy_n(uuid.begin(), header.run_batch_id.size(), header.run_batch_id.begin());
    const auto send = [&](const TypedMessage &msg) {
        header.msg_type = msg.type;
        ++header.channel_seq;
        const auto bytes = encodeFrame(header, encodeTypedMessage(msg));
        CHECK(!bytes.empty());
        CHECK(socket.write(reinterpret_cast<const char *>(bytes.data()), bytes.size()) == qint64(bytes.size()));
        while (socket.bytesToWrite()) {
            CHECK(socket.waitForBytesWritten(1500));
        }
    };
    const auto now = [] { return std::uint64_t(QDateTime::currentMSecsSinceEpoch()); };
    const auto pid = std::uint64_t(QCoreApplication::applicationPid());
    send({MsgType::HelloReq, HelloReqPayload{1, pid, now(), header.run_batch_id}});
    FrameDecoder decoder;
    bool ready = false;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 6000) {
        CHECK(socket.bytesAvailable() || socket.waitForReadyRead(3000));
        const auto data = socket.readAll();
        const auto *raw = reinterpret_cast<const std::uint8_t *>(data.constData());
        for (const auto &event : decoder.pushOnline({raw, size_t(data.size())})) {
            CHECK(event.issue.error == DecodeError::None);
            const auto &h = event.frame.header;
            CHECK(h.run_batch_id == header.run_batch_id && h.channel_gen == header.channel_gen);
            TypedMessage msg;
            CHECK(decodeTypedMessage(h.msg_type, event.frame.payload, &msg));
            CHECK(validateFrameAndBody(h, msg, ChannelRole::Ctrl));
            if (!ready) {
                CHECK(h.msg_type == MsgType::HelloAck);
                CHECK(std::get<HelloAckPayload>(msg.body).confirmed_gen == 1);
                ready = true;
                continue;
            }
            CHECK(h.msg_type == MsgType::ShutdownNotice);
            CHECK(std::get<ShutdownNoticePayload>(msg.body).reason == ShutdownReason::Normal);
            send({MsgType::ShutdownNotice, ShutdownNoticePayload{ShutdownReason::Normal, now()}});
            socket.disconnectFromHost();
            return 70;
        }
    }
    return 2;
}

void confirmedAbnormal()
{
    std::atomic_bool confirmed = false, crashed = false;
    Session s;
    s.open();
    CHECK(s.controller->startSimulator(s.config));
    CHECK(QTest::qWaitFor([&] { return s.health.ctrl_handshake_ready; }));
    const auto marker = [&] {
        QFile file(s.marker);
        CHECK(file.open(QIODevice::ReadOnly));
        return QJsonDocument::fromJson(file.readAll()).object();
    };
    const auto bound = marker();
    s.process.bind(bound["pid"].toString().toLongLong());
    CHECK(bound["creation"].toString().toULongLong() == s.process.creation);
    CHECK(s.health.simulator_state == SimulatorProcessState::RunningVerified);
    s.controller->observeHealth([&](const ConsoleHealthState &state) {
        if (state.status_summary.find("停机已确认") != std::string::npos) {
            confirmed = true;
        }
        if (confirmed && state.simulator_state == SimulatorProcessState::CrashedExited
            && state.can_recover_simulator) {
            crashed = true;
        }
    });
    s.controller->stopSimulator();
    CHECK(QTest::qWaitFor([&] { return crashed && !s.process.alive(); }, 6000));
    CHECK(s.process.exitCode() == 70 && marker()["state"] == "exited");
    s.close();
    log("R2-11 CTRL_test_child Normal=1 confirmed=1 pid=%1 os_exit=70 "
        "state=CrashedExited recover=1 marker=exited", s.process.pid);
}

} // namespace wave

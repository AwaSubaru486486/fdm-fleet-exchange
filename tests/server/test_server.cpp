#include "harness.h"

#include <thread>

namespace fdm::server::test {

void ServerTests::channelsAndSnapshot()
{
    Fixture f;
    QVERIFY(f.start());
    Wire bad;
    QVERIFY(bad.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(bad.beat());
    QTRY_COMPARE(bad.socket.state(), QAbstractSocket::UnconnectedState);
    QVERIFY(!f.health().ctrl_handshake_ready);
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat({1, 2}, 100, 3, 1200000));
    QVERIFY(f.ctrl.hello()); // Establish coverage before testing DATA ordering.
    QVERIFY(bad.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(!bad.hello({9}));
    QVERIFY(!f.health().data_handshake_ready);
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({1}));
    QVERIFY(f.data.live({reading(1, 1000, 30000)}));
    QVERIFY(f.data.hello()); // Same-socket barrier. No rewind of the DATA stream.
    QVERIFY(f.view().data_stale);
    QVERIFY(f.repo.history().empty());
    QVERIFY(f.data.snapshot({2}, 3, {{4}, 1, 2}));
    QVERIFY(f.data.snapshot({1}, 3, {{4}, 0, 2}));
    QTRY_VERIFY(!f.view().data_stale && !f.view(2).data_stale);
    QTRY_VERIFY(!f.view().offline);
    QVERIFY(f.data.live({reading(2, 20), reading(4, 2000), reading(4, 2000)}));
    QVERIFY(f.data.send({MsgType::BackfillBatch,
                         BackfillBatchPayload{{{8}, 0, 1}, {reading(2, 500, 30000)}}}));
    QTRY_COMPARE(f.repo.history().size(), 4u);
    const auto rows = f.repo.history();
    QCOMPARE(rows[2].source, SampleSource::Live);
    QCOMPARE(rows[2].sample.sample_real_utc_ms, 1202000u);
    QVERIFY(rows[2].sample.recv_real_utc_ms > rows[2].sample.sample_real_utc_ms);
    QCOMPARE(rows[3].source, SampleSource::Backfill);
    QVERIFY(rows[3].sample.recv_real_utc_ms > 1);
    QCOMPARE(f.view().sample.sample_seq, 4u);
    QVERIFY(f.repo.alarms().empty());

    // Sending a DATA header on CTRL must not rebind the physical socket.
    f.ctrl.header.channel_role = ChannelRole::Data;
    QVERIFY(f.ctrl.live({reading(5, 2500, 30000)}));
    f.ctrl.header.channel_role = ChannelRole::Ctrl;
    QVERIFY(f.ctrl.hello());
    QCOMPARE(f.view().sample.sample_seq, 4u);
    f.data.socket.abort();
    QTRY_VERIFY(f.view().data_stale);
    QVERIFY(f.health().ctrl_handshake_ready);
    QTRY_VERIFY(!f.health().data_handshake_ready);
    QVERIFY(f.ctrl.beat());
    QVERIFY(!f.view().offline);
    QVERIFY(!f.controller->recoverSimulator());
}

void ServerTests::generationsAndGaps()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(!f.view().data_stale);
    QVERIFY(f.data.live({reading(1, 0)}, {{6}, 0, 2}));
    Wire next;
    QVERIFY(next.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(next.hello());
    QTRY_VERIFY(f.view().data_stale);
    QTRY_COMPARE(f.data.socket.state(), QAbstractSocket::UnconnectedState);
    QVERIFY(f.health().data_handshake_ready);
    QVERIFY(next.snapshot());
    QVERIFY(next.live({reading(2, 1000)}, {{6}, 1, 2}));
    QVERIFY(next.hello());
    QTRY_VERIFY(!f.view().data_stale);
    QCOMPARE(f.view().sample.sample_seq, 0u);
    Wire other;
    QVERIFY(other.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(!other.hello());
    QVERIFY(other.connectTo(f.config.listen_port, ChannelRole::Ctrl, 3));
    QVERIFY(other.hello());
    QTRY_COMPARE(f.ctrl.socket.state(), QAbstractSocket::UnconnectedState);
    QVERIFY(f.health().ctrl_handshake_ready);
    QVERIFY(!f.view().data_stale);
    QVERIFY(next.live({reading(1, 10, 28000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 1u);
    QVERIFY(next.send({MsgType::TelemetryGapNotice,
                       TelemetryGapNoticePayload{batchA, 1, 2, 10, GapReason::QueueLimit, 9}}));
    QVERIFY(next.live({reading(5, 1000), reading(11, 5000, 28000)}));
    QTRY_COMPARE(f.view().sample.sample_seq, 11u);
    QCOMPARE(f.repo.alarms().size(), 1u);
    QVERIFY(next.live({reading(12, 5500)}));
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::RecoveredPhysical);
}

void ServerTests::halfDisconnectAndSlowWriter()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(!f.view().offline && !f.view(2).offline);
    QTRY_COMPARE(f.repo.history().size(), 2u);
    QElapsedTimer time;
    time.start();
    QVERIFY(f.ctrl.beat({1, 2}, 1000));
    QTRY_COMPARE(f.health().speed_multiplier_centi, 1000u);
    f.repo.delay = 6800;
    QVERIFY(f.data.live({reading(1, 10000)}));
    QTRY_VERIFY(f.repo.delay.load() == 0);
    QTest::qWait(1800);
    QVERIFY(f.ctrl.beat({2}, 1000));
    QVERIFY(f.ctrl.hello());
    f.ctrl.socket.abort();
    QTRY_VERIFY(!f.health().ctrl_handshake_ready);
    QVERIFY(f.health().data_handshake_ready);
    QVERIFY(!f.health().can_dispatch_command);
    QCOMPARE(f.controller->dispatch(1, insertJob()).lifecycle, Life::NotSent);
    QVERIFY(f.data.live({reading(2, 20000)}));
    QVERIFY(f.data.send({MsgType::BackfillBatch,
                         BackfillBatchPayload{{{4}, 0, 1}, {reading(9, 100, 30000)}}}));
    QTRY_COMPARE(f.view().sample.sample_seq, 2u);
    QVERIFY(!f.view().offline);
    QTRY_VERIFY_WITH_TIMEOUT(f.view().offline, 5000);
    QVERIFY(time.elapsed() >= 5000 && time.elapsed() < 6650);
    QVERIFY(!f.view(2).offline);
    QVERIFY(!f.view().data_stale);
    QCOMPARE(f.view().active_fault_mask, 0u);
    QCOMPARE(f.repo.history().size(), 2u); // The writer is still asleep.
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.beat());
    QTRY_VERIFY(!f.view().offline);
    QTRY_COMPARE(f.repo.history().size(), 5u);
    QTRY_COMPARE(f.repo.alarms().size(), 1u);
    const auto event = f.repo.alarms().front();
    QCOMPARE(event.clock, AlarmClock::Real);
    QCOMPARE(event.phase, Phase::RecoveredPhysical);
    QVERIFY(event.last_reminded_real_utc_ms > 0);
}

void ServerTests::observers()
{
    Fixture f;
    f.create();
    QCOMPARE(f.notifications.load(), 1);
    QVERIFY(f.controller->startSimulator(f.config));
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot());
    std::atomic_int delivered = 0;
    f.controller->observeHealth([&](const ConsoleHealthState &) {
        ++delivered;
        f.controller->observeHealth({});
    });
    QCOMPARE(delivered.load(), 1);
    for (unsigned i = 1; i <= 50; ++i) {
        f.controller->observe([&](const auto &) { ++delivered; });
        f.controller->observeCommand([&](const auto &) { ++delivered; });
        f.controller->observeHealth([&](const auto &) { ++delivered; });
        QVERIFY(f.data.live({reading(i, i * 1000)}));
        f.controller->observe({});
        f.controller->observeCommand({});
        f.controller->observeHealth({});
        const int detached = delivered;
        QVERIFY(f.ctrl.beat({1}, i % 2 ? 1000 : 100));
        const auto command = f.controller->dispatch(i, insertJob());
        QVERIFY(f.ctrl.read(MsgType::CmdRequest));
        f.ctrl.messages.pop_front();
        QVERIFY(f.ctrl.send({MsgType::CmdAck, executed(command.request.cmd_id)}));
        QVERIFY(f.ctrl.hello());
        QCOMPARE(delivered.load(), detached);
    }
    const int detached = delivered;
    f.controller->close();
    QCOMPARE(delivered.load(), detached);
    QCOMPARE(f.repo.commands().size(), 50u);
}

void ServerTests::reentrantDetach_data()
{
    QTest::addColumn<int>("slot");
    QTest::newRow("visual") << 0;
    QTest::newRow("command") << 1;
    QTest::newRow("health-initial") << 2;
}

void ServerTests::reentrantDetach()
{
    QFETCH(int, slot);
    Fixture f;
    QVERIFY(f.connectBoth());
    QTRY_COMPARE(f.repo.history().size(), 2u);
    auto rule = f.repo.rules().front();
    f.repo.blockRule = true;
    std::atomic_int calls = 0;
    std::atomic_bool completed = false, escaped = false;
    QSemaphore detachStarted, detached;
    auto callback = [&](const auto &) {
        if (++calls == 1) {
            const auto receipt = f.controller->updateRule(rule);
            completed = receipt.status == ArchiveStatus::Committed;
        }
    };
    std::jthread subscribing;
    if (slot == 0) {
        f.controller->observe(callback);
        QVERIFY(f.data.live({reading(1, 500)}));
    } else if (slot == 1) {
        f.controller->observeCommand(callback);
        const auto request = f.controller->dispatch(1, insertJob());
        QVERIFY(f.ctrl.read(MsgType::CmdRequest));
        f.ctrl.messages.pop_front();
        QVERIFY(f.ctrl.send({MsgType::CmdAck, executed(request.request.cmd_id)}));
    } else {
        subscribing = std::jthread([&] { f.controller->observeHealth(callback); });
    }
    QVERIFY(f.repo.writeEntered.tryAcquire(1, 2000));
    std::jthread detach([&] {
        detachStarted.release();
        if (slot == 0) {
            f.controller->observe({});
        } else if (slot == 1) {
            f.controller->observeCommand({});
        } else {
            f.controller->observeHealth({});
        }
        escaped = !completed;
        detached.release();
    });
    QVERIFY(detachStarted.tryAcquire(1, 1000));
    // The nested service loop can process more frames. It cannot make
    // an external unregister return while the callback's write is blocked.
    QVERIFY(f.ctrl.hello());
    const bool early = detached.tryAcquire(1, 150);
    f.repo.allowWrite.release();
    QVERIFY(!early);
    QVERIFY(detached.tryAcquire(1, 2000));
    QVERIFY(completed && !escaped);
    QVERIFY(f.data.live({reading(2, 1000)}));
    QVERIFY(f.ctrl.beat({1}, 1000));
    QVERIFY(f.ctrl.hello());
    f.controller->close();
    QCOMPARE(calls.load(), 1);
}

void ServerTests::diagnosticFrames()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(!f.view().offline);
    f.ctrl.header.channel_seq = 9;
    QVERIFY(f.ctrl.beat({1}, 1000)); // Last accepted sequence = 10.
    QTRY_COMPARE(f.health().speed_multiplier_centi, 1000u);
    const auto unknown = static_cast<MsgType>(254);
    for (const auto &nack : {ErrorNackPayload{ErrorCode::None},
                             ErrorNackPayload{static_cast<ErrorCode>(65535)},
                             ErrorNackPayload{ErrorCode::BadCrc, unknown, 1}}) {
        f.ctrl.header.channel_seq = 99;
        QVERIFY(f.ctrl.send({MsgType::ErrorNack, nack}));
    }
    for (auto reason : {ShutdownReason::Normal, ShutdownReason::Fault, ShutdownReason::Restart,
                        static_cast<ShutdownReason>(255)}) {
        f.ctrl.header.channel_seq = 99;
        QVERIFY(f.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{reason, 1}}));
    }
    f.ctrl.header.channel_seq = 10;
    QVERIFY(f.ctrl.beat({1}, 100)); // Valid 11 must still take effect.
    QTRY_COMPARE(f.health().speed_multiplier_centi, 100u);
    QVERIFY(!f.ctrl.read(MsgType::ErrorNack, 100));
    QVERIFY(f.ctrl.messages.empty());
    QVERIFY(!f.view().offline);
    QVERIFY(f.ctrl.send({MsgType::ErrorNack, ErrorNackPayload{ErrorCode::BadCrc}}));
    QVERIFY(f.ctrl.send({MsgType::ErrorNack,
                         ErrorNackPayload{ErrorCode::UnsupportedMessage, unknown, 1}}));
    f.controller->stopSimulator();
    QVERIFY(f.ctrl.read(MsgType::ShutdownNotice));
    QCOMPARE(std::get<ShutdownNoticePayload>(f.ctrl.messages.front().body).reason, ShutdownReason::Normal);
    f.ctrl.messages.pop_front();
    for (auto reason : {ShutdownReason::Fault, ShutdownReason::Restart, static_cast<ShutdownReason>(255)}) {
        f.ctrl.header.channel_seq = 99;
        QVERIFY(f.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{reason, 1}}));
    }
    f.ctrl.header.channel_seq = 13;
    QVERIFY(f.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{ShutdownReason::Normal, 2}}));
    QTRY_VERIFY(f.health().status_summary.find("停机已确认") != std::string::npos);
    QVERIFY(!f.ctrl.read(MsgType::ShutdownNotice, 100));
    QVERIFY(f.health().simulator_state != State::Stopped); // The test PID is still alive.
    QVERIFY(!f.controller->recoverSimulator());
    f.data.socket.abort();
}

} // namespace fdm::server::test

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(fdm::common::kConfigArg)) {
        return fdm::server::test::runPeer(app.arguments());
    }
    fdm::server::test::ServerTests tests;
    return QTest::qExec(&tests, argc, argv);
}

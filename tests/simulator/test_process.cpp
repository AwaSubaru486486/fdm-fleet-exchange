#include "test_simulator.h"

#include "loopback.h"

#include <QElapsedTimer>
#include <QTest>

namespace fdm::simulator {

using namespace common;

namespace {

bool readOpeningHeartbeat(Peer &ctrl, TypedMessage &message)
{
    constexpr int timeoutMs = 400;
    QElapsedTimer wait;
    wait.start();
    if (!ctrl.acknowledge() || !ctrl.read(message, timeoutMs)
        || message.type != MsgType::HeartbeatBatch) {
        return false;
    }
    const auto elapsedUs = wait.nsecsElapsed() / 1000;
    qInfo() << "CTRL generation" << ctrl.hello.channel_gen << "first heartbeat (us)" << elapsedUs;
    return elapsedUs < timeoutMs * 1000;
}

int exitCode(const QStringList &arguments)
{
    QProcess process;
    process.start(FDM_SIMULATOR_EXE, arguments);
    if (!process.waitForStarted(2000) || !process.waitForFinished(3000)
        || process.exitStatus() != QProcess::NormalExit) {
        return -1;
    }
    return process.exitCode();
}

} // namespace

void SimulatorTests::startupAndSingleInstance()
{
    QTemporaryFile invalid("invalid-XXXXXX.json");
    QVERIFY(invalid.open());
    QVERIFY(invalid.write("{}") == 2 && invalid.flush());
    QCOMPARE(exitCode({"--config", invalid.fileName()}), 2);
    QCOMPARE(exitCode({"--config", "fleet.json", "--port", "65536"}), 2);
    QCOMPARE(exitCode({"--config", "fleet.json", "--test-control-port", "18421"}), 2);
    QCOMPARE(exitCode({"--config", "fleet.json", "--enable-test-control"}), 2);
    Loopback sim;
    QVERIFY(sim.launch(false, true));
    QCOMPARE(exitCode(sim.args), 42);
    QVERIFY(sim.ctrl.acknowledge());
    QVERIFY(sim.data.acknowledge());

    TypedMessage message;
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::FreshSnapshot);
    const auto snapshot = std::get<FreshSnapshotPayload>(message.body);
    QCOMPARE(snapshot.items.size(), 100u);
    QVERIFY(snapshot.chunk.chunk_set_id != sim.data.hello.run_batch_id);
    for (const auto &item : snapshot.items) {
        QVERIFY(validateFreshSnapshotItem(item).ok);
        QCOMPARE(item.latest_sample.recv_real_utc_ms, 0ull);
        QCOMPARE(item.latest_sample.device_state, DeviceState::Idle);
    }
    QVERIFY(sim.ctrl.until(MsgType::HeartbeatBatch, message));
    const auto beats = std::get<HeartbeatBatchPayload>(message.body);
    QCOMPARE(beats.items.size(), 100u);
    for (const auto &beat : beats.items) {
        QVERIFY(beat.alive_flag);
        QCOMPARE(beat.last_sample_seq, beats.process_time_ms / 500);
    }
    for (unsigned id = 1; id <= 100; ++id) {
        QVERIFY(sim.data.until(MsgType::TelemetryBatch, message));
        const auto &samples = std::get<TelemetryBatchPayload>(message.body).samples;
        QVERIFY(!samples.empty());
        auto seq = snapshot.items[id - 1].live_start_seq;
        for (const auto &sample : samples) {
            QCOMPARE(sample.device_id, id);
            QCOMPARE(sample.sample_seq, seq++);
            QCOMPARE(sample.recv_real_utc_ms, 0ull);
        }
    }
    QVERIFY(sim.shutdown());
}

void SimulatorTests::coldStartHeartbeat()
{
    Loopback sim;
    QVERIFY(sim.launch());
    // 暂不确认 DATA，首拍不能依赖快照或下一秒的上报定时器。
    TypedMessage message;
    QVERIFY(readOpeningHeartbeat(sim.ctrl, message));
    const auto first = std::get<HeartbeatBatchPayload>(message.body);
    QVERIFY(first.real_send_utc_ms > 0);
    QCOMPARE(first.items.size(), 1u);
    QCOMPARE(first.items.front().device_id, 37u);
    QCOMPARE(first.items.front().device_state, DeviceState::Idle);
    QCOMPARE(first.items.front().last_sample_seq, 0ull);
    QVERIFY(first.items.front().alive_flag);

    QVERIFY(sim.data.acknowledge());
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::FreshSnapshot);
    QVERIFY(sim.ctrl.read(message, 1500));
    QCOMPARE(message.type, MsgType::HeartbeatBatch);
    const auto &periodic = std::get<HeartbeatBatchPayload>(message.body);
    QVERIFY(periodic.real_send_utc_ms >= first.real_send_utc_ms);
    QVERIFY(periodic.monotonic_send_ms > first.monotonic_send_ms);
    QCOMPARE(periodic.items.size(), 1u);
    QVERIFY(periodic.items.front().last_sample_seq > 0);
    QVERIFY(sim.shutdown());
}

void SimulatorTests::reconnectHeartbeat_data()
{
    QTest::addColumn<bool>("silent");
    QTest::newRow("printing") << false;
    QTest::newRow("silenced") << true;
}

void SimulatorTests::reconnectHeartbeat()
{
    QFETCH(bool, silent);
    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    const auto batch = sim.ctrl.hello.run_batch_id;
    const auto job = request(1, CommandType::InsertJob, InsertJobCommandParams{9, 12, 20, 30000});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, job}));
    TypedMessage message;
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, message));
    QCOMPARE(std::get<CmdAckPayload>(message.body).exec_status, CommandExecStatus::Executed);
    if (silent) {
        QVERIFY(sim.test("SILENCE 37 1"));
    }
    QVERIFY(sim.test("BREAK_CHANNEL ctrl 100"));
    QVERIFY(sim.acceptChannel());
    QCOMPARE(sim.ctrl.hello.run_batch_id, batch);
    QCOMPARE(sim.ctrl.hello.channel_gen, 2u);
    QCOMPARE(sim.data.hello.channel_gen, 1u);
    QVERIFY(readOpeningHeartbeat(sim.ctrl, message));
    const auto &first = std::get<HeartbeatBatchPayload>(message.body);
    if (silent) {
        QVERIFY(first.items.empty());
    } else {
        QCOMPARE(first.items.size(), 1u);
        QCOMPARE(first.items.front().device_id, 37u);
        QCOMPARE(first.items.front().device_state, DeviceState::Printing);
        QVERIFY(first.items.front().alive_flag);
    }
    QVERIFY(sim.shutdown());
}

void SimulatorTests::liveAndBackfill()
{
    Loopback sim;
    QVERIFY(sim.launch());
    const auto batch = sim.ctrl.hello.run_batch_id;
    auto wrong = sim.data.hello;
    wrong.run_batch_id = newId();
    wrong.msg_type = MsgType::HelloAck;
    QVERIFY(sim.data.write(encodeFrame(wrong, encodeTypedMessage({MsgType::HelloAck, HelloAckPayload{1}}))));
    QVERIFY(!sim.data.socket->waitForReadyRead(150));
    QVERIFY(sim.ctrl.acknowledge());
    QVERIFY(sim.data.acknowledge());
    TypedMessage message;
    QVERIFY(sim.ctrl.read(message));
    QCOMPARE(message.type, MsgType::HeartbeatBatch);
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::FreshSnapshot);
    const auto initial = std::get<FreshSnapshotPayload>(message.body).items.at(0);
    QVERIFY(validateFreshSnapshotItem(initial).ok);
    QCOMPARE(initial.heartbeat.device_id, 37u);
    QVERIFY(sim.data.until(MsgType::TelemetryBatch, message));
    const auto live = std::get<TelemetryBatchPayload>(message.body).samples;
    QCOMPARE(live.front().sample_seq, initial.live_start_seq);

    QElapsedTimer hold;
    hold.start();
    QVERIFY(sim.test("BREAK_CHANNEL data 1150"));
    QVERIFY(sim.ctrl.until(MsgType::HeartbeatBatch, message));
    QVERIFY(sim.acceptChannel());
    QVERIFY(hold.elapsed() >= 1100);
    QCOMPARE(sim.data.hello.channel_gen, 2u);
    QCOMPARE(sim.ctrl.hello.channel_gen, 1u);
    QCOMPARE(sim.data.hello.run_batch_id, batch);
    QVERIFY(sim.data.acknowledge());
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::FreshSnapshot);
    const auto fresh = std::get<FreshSnapshotPayload>(message.body).items.at(0);
    QVERIFY(validateFreshSnapshotItem(fresh).ok);
    QVERIFY(fresh.latest_sample.sample_seq >= live.back().sample_seq + 2);
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::BackfillBatch);
    const auto history = std::get<BackfillBatchPayload>(message.body).samples;
    QCOMPARE(history.front().sample_seq, live.back().sample_seq + 1);
    QCOMPARE(history.back(), fresh.latest_sample);
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::TelemetryBatch);
    const auto resumed = std::get<TelemetryBatchPayload>(message.body).samples;
    QCOMPARE(resumed.front().sample_seq, fresh.live_start_seq);
    // 上一代已经正常送达的点重放时也必须走新快照之前的历史路径。
    const auto prior = sim.data.last_received;
    QVERIFY(sim.test("REPLAY_SAMPLE 37 " + QByteArray::number(live.front().sample_seq)));
    QVERIFY(sim.data.read(message));
    QCOMPARE(sim.data.last_received, prior + 1);
    QCOMPARE(message.type, MsgType::BackfillBatch);
    const auto &replay = std::get<BackfillBatchPayload>(message.body).samples;
    QCOMPARE(replay.size(), 1u);
    QCOMPARE(replay.front(), live.front());
    QVERIFY(sim.shutdown());
}

void SimulatorTests::controllerRestart()
{
    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    const auto port = sim.listener.serverPort();
    const auto old = sim.ctrl.hello;
    const auto pid = sim.process.processId();
    const auto job = request(1, CommandType::InsertJob, InsertJobCommandParams{9, 12, 20, 30000});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, job}));
    TypedMessage message;
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, message));
    const auto original = std::get<CmdAckPayload>(message.body);
    QCOMPARE(original.exec_status, CommandExecStatus::Executed);

    // 整个监听端消失，实际经历连接失败和退避，不能依赖测试控制命令再启动。
    sim.listener.close();
    sim.ctrl.socket->abort();
    sim.data.socket->abort();
    QTest::qWait(1150);
    QCOMPARE(sim.process.state(), QProcess::Running);
    QVERIFY(sim.listener.listen(QHostAddress::LocalHost, port));
    QVERIFY(sim.acceptChannel());
    QVERIFY(sim.acceptChannel());
    QCOMPARE(sim.process.processId(), pid);
    QCOMPARE(sim.ctrl.hello.channel_gen, 2u);
    QCOMPARE(sim.data.hello.channel_gen, 2u);
    QCOMPARE(sim.ctrl.hello.run_batch_id, old.run_batch_id);
    QCOMPARE(sim.data.hello.run_batch_id, old.run_batch_id);
    QVERIFY(sim.ctrl.acknowledge());
    QVERIFY(sim.data.acknowledge());
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::FreshSnapshot);
    const auto item = std::get<FreshSnapshotPayload>(message.body).items.at(0);
    QCOMPARE(item.latest_sample.job_id, 9ull);
    QVERIFY(item.latest_sample.progress_centi_pct > 0);
    QVERIFY(sim.data.read(message));
    QCOMPARE(message.type, MsgType::BackfillBatch);
    QCOMPARE(std::get<BackfillBatchPayload>(message.body).samples.back(), item.latest_sample);

    auto stale = old;
    stale.channel_seq = 999;
    stale.msg_type = MsgType::ShutdownNotice;
    const auto stop = encodeTypedMessage({MsgType::ShutdownNotice, ShutdownNoticePayload{}});
    QVERIFY(sim.ctrl.write(encodeFrame(stale, stop)));
    QVERIFY(sim.ctrl.send({MsgType::CmdQueryReq, CmdQueryReqPayload{1, old.run_batch_id}}));
    QVERIFY(sim.ctrl.until(MsgType::CmdQueryResp, message));
    QCOMPARE(std::get<CmdQueryRespPayload>(message.body).evidence, original.evidence);
    QVERIFY(sim.shutdown());
}

void SimulatorTests::lostAckAndReconciliation()
{
    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    const auto batch = sim.ctrl.hello.run_batch_id;
    TypedMessage message;
    for (unsigned id = 1; id <= 8; ++id) {
        const auto type = id % 2 ? CommandType::InjectFault : CommandType::ClearFault;
        const auto req = request(id, type, FaultCommandParams{FaultBit::MotorStall});
        QVERIFY(sim.ctrl.send({MsgType::CmdRequest, req}));
        QVERIFY(sim.ctrl.until(MsgType::CmdAck, message));
        QCOMPARE(std::get<CmdAckPayload>(message.body).applied_device_version, id + 1);
    }
    const auto insert = request(9, CommandType::InsertJob, InsertJobCommandParams{500, 20, 30, 40000});
    const auto cancel = request(10, CommandType::CancelJob, CancelJobCommandParams{500});
    QVERIFY(sim.test("DROP_ACK 9"));
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, insert}));
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, cancel}));
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, message));
    const auto cancelled = std::get<CmdAckPayload>(message.body);
    QCOMPARE(cancelled.cmd_id, 10ull);
    QCOMPARE(cancelled.exec_status, CommandExecStatus::Executed);
    QCOMPARE(cancelled.applied_device_version, 11u);
    QCOMPARE(cancelled.evidence.device_state, DeviceState::Idle);
    QCOMPARE(sim.ctrl.acks, 9);

    QVERIFY(sim.test("BREAK_CHANNEL ctrl 200"));
    QVERIFY(sim.acceptChannel());
    QCOMPARE(sim.ctrl.hello.run_batch_id, batch);
    QCOMPARE(sim.ctrl.hello.channel_gen, 2u);
    QCOMPARE(sim.data.hello.channel_gen, 1u);
    QVERIFY(sim.ctrl.acknowledge());
    QVERIFY(sim.ctrl.send({MsgType::CmdQueryReq, CmdQueryReqPayload{9, batch}}));
    QVERIFY(sim.ctrl.until(MsgType::CmdQueryResp, message));
    const auto original = std::get<CmdQueryRespPayload>(message.body);
    QCOMPARE(original.query_status, CmdQueryStatus::Found);
    QCOMPARE(original.evidence.exec_status, CommandExecStatus::Executed);
    QCOMPARE(original.evidence.device_state, DeviceState::Printing);
    QCOMPARE(original.evidence.applied_device_version, 10u);
    QVERIFY(original.evidence.state_summary.find("500") != std::string::npos);
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, insert}));
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, message));
    QCOMPARE(std::get<CmdAckPayload>(message.body).evidence, original.evidence);
    QVERIFY(sim.ctrl.send({MsgType::CmdQueryReq, CmdQueryReqPayload{11, batch}}));
    QVERIFY(sim.ctrl.until(MsgType::CmdQueryResp, message));
    const auto absent = std::get<CmdQueryRespPayload>(message.body);
    QCOMPARE(absent.query_status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(absent.evidence, CommandStateEvidence{});
    QVERIFY(sim.shutdown());
}

void SimulatorTests::malformedAndShutdown()
{
    Loopback sim;
    QVERIFY(sim.launch());
    const TypedMessage stop {MsgType::ShutdownNotice, ShutdownNoticePayload{}};
    QVERIFY(sim.ctrl.send(stop));
    QVERIFY(sim.handshake());
    const auto batch = sim.ctrl.hello.run_batch_id;
    for (const auto reason : {ShutdownReason::Restart, ShutdownReason::Fault,
                              static_cast<ShutdownReason>(0), static_cast<ShutdownReason>(255)}) {
        QVERIFY(sim.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{reason, 10}}));
    }
    const ErrorNackPayload bad {static_cast<ErrorCode>(65535), static_cast<MsgType>(250), 123};
    QVERIFY(sim.ctrl.send({MsgType::ErrorNack, bad}));
    QVERIFY(sim.data.send({MsgType::ErrorNack, bad}));
    QVERIFY(sim.ctrl.send({MsgType::ErrorNack, ErrorNackPayload{ErrorCode::BadCrc, MsgType::CmdRequest}}));
    auto header = sim.ctrl.hello;
    header.msg_type = MsgType::ShutdownNotice;
    header.channel_seq = 1000;
    header.channel_gen = 2;
    QVERIFY(sim.ctrl.write(encodeFrame(header, encodeTypedMessage(stop))));
    header.channel_gen = 1;
    header.run_batch_id = newId();
    QVERIFY(sim.ctrl.write(encodeFrame(header, encodeTypedMessage(stop))));
    header.run_batch_id = batch;
    QVERIFY(sim.data.write(encodeFrame(header, encodeTypedMessage(stop))));
    TypedMessage message;
    QVERIFY(sim.ctrl.until(MsgType::HeartbeatBatch, message));
    const auto beat = std::get<HeartbeatBatchPayload>(message.body).items.at(0);
    QCOMPARE(beat.device_version, 1u);
    QCOMPARE(beat.device_state, DeviceState::Idle);
    QCOMPARE(beat.fault_mask, 0u);
    QVERIFY(beat.alive_flag);
    QVERIFY(sim.data.until(MsgType::TelemetryBatch, message));
    QCOMPARE(sim.data.nacks, 0);
    QCOMPARE(sim.ctrl.nacks, 0);
    QCOMPARE(sim.ctrl.notices, 0);
    QCOMPARE(sim.process.state(), QProcess::Running);

    // 帧长不可信时，尾随的有效 Normal 也不能执行，只允许 CTRL 换代。
    auto bytes = encodeFrame(header, encodeTypedMessage(stop));
    QVERIFY(bytes.size() > kFrameHeaderBytes);
    bytes[32] = bytes[33] = bytes[34] = bytes[35] = 0xff;
    const auto tail = encodeFrame(header, encodeTypedMessage(stop));
    bytes.insert(bytes.end(), tail.begin(), tail.end());
    QVERIFY(sim.ctrl.write(bytes));
    QVERIFY(sim.acceptChannel());
    QCOMPARE(sim.ctrl.hello.run_batch_id, batch);
    QCOMPARE(sim.ctrl.hello.channel_gen, 2u);
    QCOMPARE(sim.data.hello.channel_gen, 1u);
    QVERIFY(sim.ctrl.acknowledge());
    QVERIFY(sim.shutdown());
}

void SimulatorTests::testControlAndRestart()
{
    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    const auto batch = sim.ctrl.hello.run_batch_id;
    const auto token = sim.ctrl.identity.instance_token;
    QVERIFY(!sim.test("SILENCE 1 1"));
    QVERIFY(sim.test("SILENCE 37 1"));
    QVERIFY(sim.test("SEND_RAW ctrl 112233"));
    QVERIFY(sim.ctrl.socket->bytesAvailable() || sim.ctrl.socket->waitForReadyRead(1000));
    QCOMPARE(sim.ctrl.socket->read(3), QByteArray::fromHex("112233"));
    TypedMessage message;
    QVERIFY(sim.ctrl.until(MsgType::HeartbeatBatch, message));
    QVERIFY(std::get<HeartbeatBatchPayload>(message.body).items.empty());
    QVERIFY(!sim.data.socket->waitForReadyRead(100));
    QVERIFY(!sim.test("SEND_RAW data 0xz"));
    QVERIFY(sim.test("SEND_RAW data aabbcc"));
    QVERIFY(sim.data.socket->bytesAvailable() || sim.data.socket->waitForReadyRead(1000));
    QCOMPARE(sim.data.socket->read(3), QByteArray::fromHex("aabbcc"));
    QVERIFY(sim.test("SILENCE 37 0"));
    const auto speed = request(1, CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, speed}));
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, message));
    QCOMPARE(std::get<CmdAckPayload>(message.body).applied_global_control_version, 2u);
    QVERIFY(sim.ctrl.until(MsgType::HeartbeatBatch, message));
    const auto heartbeat = std::get<HeartbeatBatchPayload>(message.body);
    QCOMPARE(heartbeat.items.size(), 1u);
    QCOMPARE(heartbeat.speed_multiplier_centi, 1000u);
    QVERIFY(sim.data.until(MsgType::TelemetryBatch, message));
    const auto &samples = std::get<TelemetryBatchPayload>(message.body).samples;
    QVERIFY(samples.size() >= 10);
    QCOMPARE(samples.back().sample_seq, heartbeat.items.at(0).last_sample_seq);
    QVERIFY(sim.test("BREAK_CHANNEL both 100"));
    QVERIFY(sim.acceptChannel());
    QVERIFY(sim.acceptChannel());
    QCOMPARE(sim.ctrl.hello.channel_gen, 2u);
    QCOMPARE(sim.data.hello.channel_gen, 2u);
    QCOMPARE(sim.data.hello.run_batch_id, batch);
    QVERIFY(sim.handshake());
    QVERIFY(sim.control.write("CRASH_NOW\n") == 10);
    QVERIFY(sim.control.waitForBytesWritten(2000));
    QVERIFY(sim.process.waitForFinished(3000));
    QCOMPARE(sim.process.exitCode(), 70);
    QVERIFY(!sim.ctrl.until(MsgType::ShutdownNotice, message, 200));
    QCOMPARE(sim.ctrl.notices, 0);
    QVERIFY(sim.start());
    QCOMPARE(sim.ctrl.identity.instance_token, token);
    QVERIFY(sim.ctrl.hello.run_batch_id != batch);
    QVERIFY(sim.handshake());
    QVERIFY(sim.shutdown());
}

void SimulatorTests::wireOverflow()
{
    Loopback sim;
    QVERIFY(sim.launch(true, false, 1, 1000));
    QVERIFY(sim.handshake());
    TypedMessage message;
    QVERIFY(sim.data.until(MsgType::TelemetryGapNotice, message));
    const auto gap = std::get<TelemetryGapNoticePayload>(message.body);
    QCOMPARE(gap.run_batch_id, sim.data.hello.run_batch_id);
    QCOMPARE(gap.device_id, 37u);
    QCOMPARE(gap.dropped_count, gap.missing_seq_to - gap.missing_seq_from + 1);
    QVERIFY(gap.dropped_count > 0);
    QVERIFY(sim.data.read(message));
    QVERIFY(message.type == MsgType::TelemetryBatch || message.type == MsgType::BackfillBatch);
    const auto &samples = message.type == MsgType::TelemetryBatch
        ? std::get<TelemetryBatchPayload>(message.body).samples
        : std::get<BackfillBatchPayload>(message.body).samples;
    QCOMPARE(samples.front().sample_seq, gap.missing_seq_to + 1);
    QCOMPARE(samples.size(), 256u);
    QVERIFY(sim.shutdown());
}

namespace {

void checkNonNormalShutdown(ShutdownReason reason)
{
    // 每种原因使用独立会话，分别验证 10 → 100（拒收）→ 11。
    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    TypedMessage msg;
    sim.ctrl.next_seq = 10;
    QVERIFY(sim.ctrl.send({MsgType::CmdQueryReq, CmdQueryReqPayload{10, sim.ctrl.hello.run_batch_id}}));
    QVERIFY(sim.ctrl.until(MsgType::CmdQueryResp, msg));
    sim.ctrl.next_seq = 100;
    QVERIFY(sim.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{reason, 1}}));
    sim.ctrl.next_seq = 11;
    const auto insert = request(1, CommandType::InsertJob, InsertJobCommandParams{70, 4, 60, 5000});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, insert}));
    QVERIFY2(sim.ctrl.until(MsgType::CmdAck, msg, 1500),
             reason == ShutdownReason::Fault ? "Fault blocked sequence 11" : "Restart blocked sequence 11");
    const auto &ack = std::get<CmdAckPayload>(msg.body);
    QCOMPARE(ack.cmd_id, insert.cmd_id);
    QCOMPARE(ack.exec_status, CommandExecStatus::Executed);
    QCOMPARE(ack.evidence.device_state, DeviceState::Printing);
    QCOMPARE(sim.ctrl.nacks, 0);
    QCOMPARE(sim.ctrl.notices, 0);
    QVERIFY(sim.shutdown());
}

} // namespace

void SimulatorTests::diagnosticSequence()
{
    checkNonNormalShutdown(ShutdownReason::Fault);
    checkNonNormalShutdown(ShutdownReason::Restart);

    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    const auto batch = sim.ctrl.hello.run_batch_id;
    sim.ctrl.next_seq = 10;
    QVERIFY(sim.ctrl.send({MsgType::CmdQueryReq, CmdQueryReqPayload{10, batch}}));
    TypedMessage msg;
    QVERIFY(sim.ctrl.until(MsgType::CmdQueryResp, msg));
    const auto unknown = static_cast<MsgType>(250);
    const std::vector<TypedMessage> invalid {
        {MsgType::ErrorNack, ErrorNackPayload{ErrorCode::None, MsgType::CmdAck}},
        {MsgType::ErrorNack, ErrorNackPayload{static_cast<ErrorCode>(65000), MsgType::CmdAck}},
        {MsgType::ErrorNack, ErrorNackPayload{ErrorCode::BadCrc, unknown}},
        {MsgType::ShutdownNotice, ShutdownNoticePayload{static_cast<ShutdownReason>(200), 1}}
    };
    for (const auto &bad : invalid) {
        sim.ctrl.next_seq = 100;
        QVERIFY(sim.ctrl.send(bad));
    }
    sim.ctrl.next_seq = 11;
    const auto insert = request(1, CommandType::InsertJob, InsertJobCommandParams{70, 4, 60, 5000});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, insert}));
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, msg, 1500));
    QCOMPARE(std::get<CmdAckPayload>(msg.body).exec_status, CommandExecStatus::Executed);
    QCOMPARE(sim.ctrl.nacks, 0);
    QCOMPARE(sim.ctrl.notices, 0);

    // 合法的 UnsupportedMessage 可以携带未知类型。它占用 100 后，旧序号 12 必须被拒。
    sim.ctrl.next_seq = 100;
    QVERIFY(sim.ctrl.send({MsgType::ErrorNack, ErrorNackPayload{ErrorCode::UnsupportedMessage, unknown}}));
    sim.ctrl.next_seq = 12;
    const auto cancel = request(2, CommandType::CancelJob, CancelJobCommandParams{70});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, cancel}));
    sim.ctrl.next_seq = 101;
    QVERIFY(sim.ctrl.send({MsgType::CmdQueryReq, CmdQueryReqPayload{2, batch}}));
    QVERIFY(sim.ctrl.until(MsgType::CmdQueryResp, msg));
    QCOMPARE(std::get<CmdQueryRespPayload>(msg.body).query_status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(sim.ctrl.acks, 1);
    QCOMPARE(sim.ctrl.nacks, 0);
    QVERIFY(sim.shutdown());
}

void SimulatorTests::shutdownDrainsCompletion()
{
    Loopback sim;
    QVERIFY(sim.launch(true, false, 500, 1000));
    QVERIFY(sim.handshake());
    TypedMessage msg;
    QVERIFY(sim.data.until(MsgType::TelemetryBatch, msg));
    const auto previous = std::get<TelemetryBatchPayload>(msg.body).samples.back().sample_seq;
    const auto insert = request(1, CommandType::InsertJob, InsertJobCommandParams{123, 1, 1, 100});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, insert}));
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, msg));
    QCOMPARE(std::get<CmdAckPayload>(msg.body).exec_status, CommandExecStatus::Executed);
    // 10 倍速下任务约在 100 真实毫秒完成，切回原速的命令保证已经推进到此时。
    QTest::qWait(150);
    const auto slow = request(2, CommandType::SetSpeedMultiplier, SetSpeedCommandParams{100});
    QVERIFY(sim.ctrl.send({MsgType::CmdRequest, slow}));
    QVERIFY(sim.ctrl.until(MsgType::CmdAck, msg));
    QCOMPARE(sim.data.socket->bytesAvailable(), 0);
    QVERIFY(sim.shutdown());
    QVERIFY(sim.data.read(msg));
    QCOMPARE(msg.type, MsgType::TelemetryBatch);
    const auto &tail = std::get<TelemetryBatchPayload>(msg.body).samples;
    QVERIFY(!tail.empty());
    QCOMPARE(tail.front().sample_seq, previous + 1);
    int completed = 0;
    for (const auto &sample : tail) {
        if (sample.job_id == 123 && sample.progress_centi_pct == 10000) {
            QCOMPARE(sample.remaining_time_s, 0u);
            ++completed;
        }
    }
    QCOMPARE(completed, 1);
}

void SimulatorTests::replayUsesDataSequence()
{
    Loopback sim;
    QVERIFY(sim.launch());
    QVERIFY(sim.handshake());
    TypedMessage msg;
    QVERIFY(sim.data.until(MsgType::TelemetryBatch, msg));
    const auto originals = std::get<TelemetryBatchPayload>(msg.body).samples;
    QVERIFY(!originals.empty());
    const auto original = originals.front();
    const auto firstSeq = sim.data.last_received;
    QVERIFY(!sim.test("REPLAY_SAMPLE 37 0"));
    QVERIFY(!sim.test("REPLAY_SAMPLE 1 1"));
    QVERIFY(!sim.test("REPLAY_SAMPLE 37 999999"));
    QVERIFY(sim.test("REPLAY_SAMPLE 37 " + QByteArray::number(original.sample_seq)));
    QVERIFY(sim.data.read(msg));
    QCOMPARE(sim.data.last_received, firstSeq + 1);
    QCOMPARE(msg.type, MsgType::TelemetryBatch);
    const auto replay = std::get<TelemetryBatchPayload>(msg.body).samples;
    QCOMPARE(replay.size(), 1u);
    QCOMPARE(replay.front(), original);
    QVERIFY(sim.data.read(msg));
    QCOMPARE(msg.type, MsgType::TelemetryBatch);
    QCOMPARE(sim.data.last_received, firstSeq + 2);
    const auto &next = std::get<TelemetryBatchPayload>(msg.body).samples;
    QCOMPARE(next.front().sample_seq, originals.back().sample_seq + 1);
    QVERIFY(sim.shutdown());
}

void SimulatorTests::shutdownAfterDataLoss()
{
    Loopback sim;
    QVERIFY(sim.launch(true, false, 500, 1000));
    QVERIFY(sim.handshake());
    TypedMessage msg;
    QVERIFY(sim.data.until(MsgType::TelemetryBatch, msg));
    const auto previous = std::get<TelemetryBatchPayload>(msg.body).samples.back().sample_seq;
    QVERIFY(sim.test("BREAK_CHANNEL data 900"));
    QTest::qWait(150);
    QVERIFY(sim.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{}}));
    QVERIFY(sim.acceptChannel());
    QCOMPARE(sim.data.hello.channel_gen, 2u);
    QVERIFY(sim.data.acknowledge());
    QVERIFY(sim.data.read(msg));
    QCOMPARE(msg.type, MsgType::FreshSnapshot);
    const auto last = std::get<FreshSnapshotPayload>(msg.body).items.front().latest_sample;
    // 若重连握手又推进了时钟，900 ms 应多出约 18 点，超出停机前的 150 ms。
    QVERIFY(last.sample_seq > previous && last.sample_seq < previous + 12);
    QVERIFY(sim.data.read(msg));
    QCOMPARE(msg.type, MsgType::BackfillBatch);
    const auto &history = std::get<BackfillBatchPayload>(msg.body).samples;
    QCOMPARE(history.front().sample_seq, previous + 1);
    QCOMPARE(history.back(), last);
    QVERIFY(sim.ctrl.until(MsgType::ShutdownNotice, msg));
    QCOMPARE(std::get<ShutdownNoticePayload>(msg.body).reason, ShutdownReason::Normal);
    QVERIFY(sim.process.waitForFinished(3000));
    QCOMPARE(sim.process.exitCode(), 0);
}

void SimulatorTests::shutdownTimesOut()
{
    Loopback sim;
    QVERIFY(sim.launch(true, false, 500, 1000));
    QVERIFY(sim.handshake());
    QVERIFY(sim.test("BREAK_CHANNEL data 10000"));
    QTest::qWait(150);
    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(sim.shutdown());
    QVERIFY(elapsed.elapsed() >= 2900);
    QVERIFY(elapsed.elapsed() < 5000);
}

} // namespace fdm::simulator

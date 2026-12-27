#include "control.h"

#include "config_loader.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace wave {

static void writeFixture(const QString &path, const QJsonObject &object)
{
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    const auto bytes = QJsonDocument(object).toJson();
    CHECK(file.write(bytes) == bytes.size() && file.flush());
}

void Controlled::begin()
{
    QTcpServer servicePort, testPort;
    CHECK(servicePort.listen(QHostAddress::LocalHost, s.config.listen_port));
    CHECK(testPort.listen(QHostAddress::LocalHost, 0));
    const auto port = testPort.serverPort();
    const auto tracePort = wire.listen(servicePort.serverPort());
    QFile example(QCoreApplication::applicationDirPath() + "/fleet.json");
    CHECK(example.open(QIODevice::ReadOnly));
    auto config = QJsonDocument::fromJson(example.readAll()).object();
    QJsonArray devices;
    for (const auto &device : config["devices"].toArray()) {
        if (device.toObject()["device_id"].toInt() == 37) {
            devices.append(device);
        }
    }
    CHECK(devices.size() == 1);
    config["devices"] = devices;
    config["process_sample_interval_ms"] = qint64(s.config.process_sample_interval_ms);
    config["default_speed_multiplier_centi"] = qint64(s.config.default_speed_multiplier_centi);
    config["listen_port"] = servicePort.serverPort();
    const auto path = s.directory.filePath("test-fleet.json");
    writeFixture(path, config);
    const auto loaded = loadFleetInitConfig(path);
    CHECK(loaded.ok);
    s.config = loaded.config;
    args = {"--config", path, "--port", QString::number(tracePort), "--instance", s.instance,
            "--enable-test-control", "--test-control-port", QString::number(port)};
    testPort.close();
    simulator.start(argument("--simulator-path"), args);
    CHECK(simulator.waitForStarted(5000));
    const auto pid = simulator.processId();
    s.process.bind(pid);
    // 03 的正常启动参数不开放测试控制口。只在新目录登记已真实启动的进程，
    // 与 03 刚启动尚未握手的续接记录一致。批号、双代次和快照必须由真握手产生。
    writeFixture(s.marker, {{"state", "started"}, {"pid", QString::number(pid)},
                            {"creation", QString::number(s.process.creation)},
                            {"program", argument("--simulator-path")}});
    servicePort.close();
    s.open();
    CHECK(s.controller->startSimulator(s.config));
    CHECK(QTest::qWaitFor([&] { return wire.count(fromSim, MsgType::HelloReq) == 2; }));
    control.connectToHost(QHostAddress::LocalHost, port);
    CHECK(control.waitForConnected(3000));
    log("control pid=%1 test_port=%2 trace_port=%3", pid, port, tracePort);
}

void Controlled::start()
{
    begin();
    const auto pid = simulator.processId();
    s.waitReady();
    CHECK(s.process.pid == pid && simulator.state() == QProcess::Running);
    CHECK(wire.good && wire.count(fromSim, MsgType::HelloReq) == 2);
    CHECK(wire.count(fromServer, MsgType::HelloAck) == 2);
    CHECK(wire.count(fromSim, MsgType::FreshSnapshot) == 1);
    log("control pid=%1 true_hello_pairs=2", pid);
}

DeviceVisualState Controlled::report(std::uint32_t globalVersion)
{
    // 一帧含多个点，服务线程可能分几次投递。用线上末点作断链前的基准。
    TelemetrySample last;
    CHECK(QTest::qWaitFor([&] {
        if (!wire.count(fromSim, MsgType::TelemetryBatch)) {
            return false;
        }
        const auto batch = wire.last(fromSim, MsgType::TelemetryBatch).body<TelemetryBatchPayload>();
        if (batch.samples.empty()) {
            return false;
        }
        last = batch.samples.back();
        return last.global_control_version == globalVersion;
    }));
    return s.live([&](const auto &a) { return samplesHaveSameSourceFacts(a, last); });
}

void Controlled::command(const QByteArray &line)
{
    log("control t_ms=%1 command=%2", wire.clock.elapsed(),
        QString::fromLatin1(line.startsWith("SEND_RAW") ? QByteArray("SEND_RAW") : line));
    CHECK(control.write(line + '\n') == line.size() + 1 && control.flush());
    if (line != "CRASH_NOW") {
        CHECK(QTest::qWaitFor([&] { return control.canReadLine(); }, 3000));
        CHECK(control.readLine().trimmed() == "OK");
    }
}

void Controlled::injectInvalid(FrameHeader header, const TypedMessage &message)
{
    CHECK(message.type == MsgType::ErrorNack || message.type == MsgType::ShutdownNotice);
    CHECK(header.channel_role == ChannelRole::Ctrl);
    header.msg_type = message.type;
    header.flags = 0;
    header.channel_seq += 90;
    const auto bytes = encodeFrame(header, encodeTypedMessage(message));
    CHECK(!bytes.empty());
    const auto hex = QByteArray(reinterpret_cast<const char *>(bytes.data()), bytes.size()).toHex();
    const auto count = wire.count(fromSim, message.type);
    command("SEND_RAW ctrl " + hex);
    CHECK(QTest::qWaitFor([&] { return wire.count(fromSim, message.type) == count + 1; }));
    const auto observed = wire.last(fromSim, message.type).frame;
    CHECK(encodeFrame(observed) == bytes);
    log("SEND_RAW ctrl gen=%1 seq=%2 type=%3 bytes=%4",
        header.channel_gen, header.channel_seq, int(message.type), bytes.size());
}

void Controlled::stop(bool expectDegradation)
{
    s.stop(expectDegradation);
    CHECK(QTest::qWaitFor([&] { return simulator.state() == QProcess::NotRunning; }));
    CHECK(simulator.exitStatus() == QProcess::NormalExit && simulator.exitCode() == 0);
    CHECK(wire.good);
    for (const auto direction : {fromServer, fromSim}) {
        const auto packet = wire.last(direction, MsgType::ShutdownNotice);
        TypedMessage notice;
        CHECK(decodeTypedMessage(MsgType::ShutdownNotice, packet.frame.payload, &notice));
        CHECK(std::get<ShutdownNoticePayload>(notice.body).reason == ShutdownReason::Normal);
        CHECK(packet.frame.header.run_batch_id == s.health.active_batch_id);
    }
    log("ShutdownNotice request=Normal reply=Normal exit=0");
}

} // namespace wave

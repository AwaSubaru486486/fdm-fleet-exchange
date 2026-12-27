#include "control.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QThread>

namespace wave {

static QByteArray markerBytes(const QString &path)
{
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

static void setBinding(Session &s, const QByteArray &bytes)
{
    CHECK(!s.controller && !s.repo && s.process.alive());
    QSaveFile file(s.marker);
    CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit());
}

void boundIdentity()
{
    Controlled c;
    c.start();
    auto &s = c.s;
    auto pendingOnly = s.filter();
    pendingOnly.only_pending_commands = true;
    const auto pid = s.process.pid;
    const auto creation = s.process.creation;
    const auto launches = launchedProcesses();
    c.command("DROP_ACK 1");
    const auto pending = s.send(intent(CommandType::InjectFault, FaultCommandParams{FaultBit::HotendOverTemperature}));
    const auto hot = s.live([](const auto &a) { return a.hotend_temperature_centi_c > 26500; });
    CHECK(hot.unacknowledged_count && pending.request.cmd_id == 1);
    const auto raised = s.repo->alarms(pendingOnly).at(0);
    CHECK(raised.phase == AlarmPhase::Active);
    c.command("BREAK_CHANNEL both 1000");
    CHECK(QTest::qWaitFor([&] { return !s.health.ctrl_handshake_ready && !s.health.data_handshake_ready; }));
    s.close();
    const auto original = markerBytes(s.marker);

    // 在隔离的续接文件中分别扰动原绑定的一个字段。线上 HELLO 仍全部来自同一真实进程。
    for (const QString &key : {QString("batch"), QString("instanceFingerprint")}) {
        auto record = QJsonDocument::fromJson(original).object();
        auto value = record.value(key).toString();
        CHECK(!value.isEmpty());
        value[0] = value[0] == '0' ? '1' : '0';
        record[key] = value;
        const auto changed = QJsonDocument(record).toJson();
        setBinding(s, changed);
        s.open();
        const auto saved = s.repo->commands(pendingOnly);
        CHECK(saved.size() == 1 && saved[0].request.cmd_id == 1 && !saved[0].has_evidence);
        CHECK(saved[0].lifecycle == CommandLifecycle::SentPending);
        CHECK(saved[0].archive_status == ArchiveStatus::Committed);
        CHECK(saved[0].request.param_digest == pending.request.param_digest);
        const auto hello = c.wire.count(fromSim, MsgType::HelloReq);
        CHECK(s.controller->startSimulator(s.config));
        // 两个角色均重拨，再看到至少一次重试，确认首轮已被拒绝。
        CHECK(QTest::qWaitFor([&] { return c.wire.count(fromSim, MsgType::HelloReq) >= hello + 3; }, 4500));
        CHECK(c.wire.count(fromServer, MsgType::HelloAck) == 2);
        CHECK(!s.health.ctrl_handshake_ready && !s.health.data_handshake_ready && !s.health.can_dispatch_command);
        CHECK(s.health.active_batch_id == BatchId{} && !s.health.can_recover_simulator);
        CHECK(markerBytes(s.marker) == changed && s.process.alive());
        CHECK(s.repo->commands(pendingOnly).size() == 1);
        const auto kept = s.repo->alarms(pendingOnly).at(0);
        CHECK(kept.phase == AlarmPhase::Active && kept.event_id == raised.event_id);
        log("B04 mismatch=%1 rejected_HELLO=%2 new_ack=0 event=%3 Active B05 reopen SentPending=Committed",
            key, c.wire.count(fromSim, MsgType::HelloReq) - hello, kept.event_id);
        c.command("BREAK_CHANNEL both 1000");
        s.close();
    }
    setBinding(s, original);
    s.start();
    CHECK(s.process.pid == pid && s.process.creation == creation && launchedProcesses() == launches);
    CHECK(s.health.active_batch_id == pendingOnly.run_batch_id);
    CHECK(s.result(pending).evidence.fault_mask == hot.sample.fault_mask);
    CHECK(s.repo->commands(pendingOnly).empty() && c.wire.count(fromServer, MsgType::CmdQueryReq) == 1);
    CHECK(c.wire.count(fromServer, MsgType::CmdRequest) == 1);
    log("B04 restored binding same_pid=%1 same_batch=1 requery=1 resends=0", pid);
    c.stop();
}

void interruptedStart()
{
    Session s;
    const auto program = argument("--simulator-path");
    const auto path = s.directory.filePath("runtime_fleet_config_" + s.instance + ".json");
    const QJsonObject empty {{"state", "starting"}, {"instance", s.instance}, {"program", program},
                             {"pid", "0"}, {"creation", "0"}, {"batch", ""},
                             {"instanceFingerprint", ""}, {"ctrlGen", 0}, {"dataGen", 0}};
    const auto pending = QJsonDocument(empty).toJson();
    QFile file(s.marker);
    CHECK(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    CHECK(file.write(pending) == pending.size() && file.flush());
    file.close();
    const auto initial = launchedProcesses();
    s.open();
    CHECK(s.health.simulator_state == SimulatorProcessState::LinkLostUnverified);
    CHECK(s.controller->startSimulator(s.config) && QFile::exists(path));
    CHECK(launchedProcesses() == initial && markerBytes(s.marker) == pending);

    // 错实例也运行相同的 02 映像与配置。等到重拨，排除只因首帧还在路上而未确认。
    Controlled wrong;
    QTcpServer reserve;
    CHECK(reserve.listen(QHostAddress::LocalHost, 0));
    const auto controlPort = reserve.serverPort();
    const auto otherPort = wrong.wire.listen(s.config.listen_port);
    reserve.close();
    wrong.simulator.start(program, {"--config", path, "--port", QString::number(otherPort),
                                    "--instance", s.instance + "-other", "--enable-test-control",
                                    "--test-control-port", QString::number(controlPort)});
    CHECK(wrong.simulator.waitForStarted(5000));
    CHECK(QTest::qWaitFor([&] { return wrong.wire.count(fromSim, MsgType::HelloReq) >= 3; }));
    CHECK(wrong.wire.good && !wrong.wire.count(fromServer, MsgType::HelloAck));
    CHECK(!s.health.ctrl_handshake_ready && !s.health.data_handshake_ready);
    CHECK(!s.health.can_dispatch_command && !s.health.can_recover_simulator);
    CHECK(s.health.active_batch_id == BatchId{} && markerBytes(s.marker) == pending);
    wrong.control.connectToHost(QHostAddress::LocalHost, controlPort);
    CHECK(wrong.control.waitForConnected(3000));
    wrong.command("CRASH_NOW");
    CHECK(wrong.simulator.waitForFinished(3000) && wrong.simulator.exitCode() == 70);
    log("R2-05 starting pid=0 creation=0 wrong_instance_hello=%1 ack=0 binding_unchanged=1",
        wrong.wire.count(fromSim, MsgType::HelloReq));

    Wire wire;
    QProcess child;
    const auto tracePort = wire.listen(s.config.listen_port);
    const auto before = launchedProcesses();
    child.start(program, {"--config", path, "--port", QString::number(tracePort),
                          "--instance", s.instance});
    CHECK(child.waitForStarted(5000));
    const auto pid = child.processId();
    s.process.bind(pid);
    const auto creation = s.process.creation;
    // 主线程尚未转发合法 HELLO。把显式启动的 02 及其控制台宿主计在基准内。
    QThread::msleep(150);
    const auto launched = launchedProcesses();
    CHECK(launched > before && wire.packets.empty() && markerBytes(s.marker) == pending);
    s.waitReady();
    CHECK(s.process.pid == pid && s.process.creation == creation && s.process.alive());
    CHECK(wire.good && wire.count(fromSim, MsgType::HelloReq) == 2);
    CHECK(wire.count(fromServer, MsgType::HelloAck) == 2);
    const auto record = QJsonDocument::fromJson(markerBytes(s.marker)).object();
    CHECK(record["state"] == "started" && record["instance"] == s.instance);
    CHECK(record["instanceFingerprint"].toString().size() == 64);
    CHECK(record["ctrlGen"].toInt() > 0 && record["dataGen"].toInt() > 0);
    const auto job = jobId(s.execute(insertJob()));
    s.live([&](const auto &a) { return a.job_id == job; });
    CHECK(!s.controller->recoverSimulator() && launchedProcesses() == launched);
    s.stop();
    CHECK(QTest::qWaitFor([&] { return child.state() == QProcess::NotRunning; }));
    CHECK(child.exitCode() == 0 && launchedProcesses() == launched);
    log("R2-05 claimed_pid=%1 os_creation=%2 same_process=1 hello_acks=2 job=%3 extra_launches=0",
        pid, creation, job);
}

} // namespace wave

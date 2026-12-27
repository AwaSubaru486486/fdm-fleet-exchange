#include "harness.h"

#include "config_loader.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTcpServer>
#include <algorithm>

namespace fdm::server::test {

void ServerTests::startup()
{
    Fixture f;
    QVERIFY(!parseOptions({"test", "--instance", "../escape"}).valid);
    QVERIFY(!parseOptions({"test", "--data-dir", "relative"}).valid);
    QVERIFY(!parseOptions({"test", "--simulator-path", "relative"}).valid);
    QVERIFY(!parseOptions({"test", "--port", "99999"}).valid);
    const auto defaults = parseOptions({"test"});
    QCOMPARE(defaults.instance, QString("fdm-fleet-default"));
    QVERIFY(QDir::isAbsolutePath(defaults.directory));
    QVERIFY(QDir::isAbsolutePath(defaults.program));
    QTcpServer taken;
    QVERIFY(taken.listen(QHostAddress::LocalHost, 0));
    f.options.port = taken.serverPort();
    f.create();
    auto invalid = f.config;
    invalid.devices.push_back(invalid.devices.front());
    QVERIFY(!f.controller->startSimulator(invalid));
    QVERIFY(!f.controller->startSimulator(f.config));
    QTRY_VERIFY(f.health().status_summary.find("端口") != std::string::npos);
    QCOMPARE(f.launches.load(), 0);
    taken.close();
    QVERIFY(f.controller->startSimulator(f.config));
    const auto loaded = loadFleetInitConfig(f.options.configPath());
    QVERIFY(loaded.ok);
    QCOMPARE(loaded.config.listen_port, f.options.port);
    QCOMPARE(loaded.config.devices.front().name, f.config.devices.front().name);
    QVERIFY(!f.controller->startSimulator(f.config));
    QCOMPARE(f.launches.load(), 1);
    QVERIFY(f.ctrl.connectTo(f.options.port, ChannelRole::Ctrl, 1));
    QVERIFY(!f.ctrl.hello(instance, 1)); // Creation hint contradicts verified OS identity.
    QVERIFY(f.ctrl.connectTo(f.options.port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    f.ctrl.socket.abort();
    QTRY_COMPARE(f.health().simulator_state, State::LinkLostUnverified);
    QVERIFY(!f.controller->recoverSimulator());
    QCOMPARE(f.launches.load(), 1);
}

static QJsonObject processMarker(const Options &options)
{
    QFile file(options.processPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

// Invoked only by the process tests. The child uses the production
// arguments and a real loopback socket. A bounded lifetime prevents orphans.
int runPeer(const QStringList &args)
{
    const auto path = args.value(args.indexOf(kConfigArg) + 1);
    const auto port = args.value(args.indexOf(kPortArg) + 1).toUShort();
    const auto name = args.value(args.indexOf(kInstanceArg) + 1);
    const auto loaded = loadFleetInitConfig(path);
    const bool retry = name == "tail-test";
    const bool tail = retry || name == "close-test";
    const bool claim = name == "claim-test";
    const bool abnormal = name == "exit-70";
    if ((!tail && !claim && !abnormal && name != "exit-0" && name != "process-test")
        || !loaded.ok || loaded.config.listen_port != port
        || !QDir::isAbsolutePath(path)) {
        return 2;
    }
    QElapsedTimer lifetime;
    lifetime.start();
    Wire peer;
    Wire data;
    BatchId batch {};
    const auto pid = QCoreApplication::applicationPid();
    for (int i = 0; i < 4; ++i) {
        batch[i] = static_cast<std::uint8_t>(pid >> (i * 8));
    }
    std::uint32_t generation = 0;
    if (claim) {
        const auto hint = QDateTime::currentMSecsSinceEpoch();
        const auto digest = QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256);
        BatchId stable {};
        std::copy_n(digest.begin(), stable.size(), stable.begin());
        auto connect = [&] { return peer.connectTo(port, ChannelRole::Ctrl, 1, batch); };
        // All attempts come from the same real process. A rejected one
        // must leave the zero-PID marker and generation available.
        if (!connect() || peer.hello(instance, hint)
            || !connect() || peer.hello(stable, 0)
            || !connect() || peer.hello(stable, 1)
            || !connect() || !peer.hello(stable, hint)) {
            return 7;
        }
        generation = 1;
    }
    bool dropped = false;
    while (lifetime.elapsed() < (tail ? 9000 : 3200)) {
        if (peer.socket.state() != QAbstractSocket::ConnectedState) {
            if (!peer.connectTo(port, ChannelRole::Ctrl, ++generation, batch) || !peer.hello()) {
                QThread::msleep(40);
                continue;
            }
            if (tail && !dropped) {
                if (!peer.beat({1, 2}, 100, 0, 1200000) || !peer.hello()
                    || !data.connectTo(port, ChannelRole::Data, 1, batch)
                    || !data.hello() || !data.snapshot()) {
                    return 4;
                }
            }
        }
        if (peer.read(MsgType::ShutdownNotice, 80)) {
            peer.messages.pop_front();
            if (retry && !dropped) {
                dropped = true;
                peer.socket.abort();
                QThread::msleep(250);
                continue;
            }
            if (name == "close-test") {
                QThread::msleep(150); // The caller has already entered close().
            }
            if (!peer.send({MsgType::ShutdownNotice, ShutdownNoticePayload{ShutdownReason::Normal, 1}})) {
                return 5;
            }
            if (tail) {
                QThread::msleep(150); // CTRL acknowledgement precedes the final DATA frame.
                auto row = reading(1, 500);
                row.job_id = 88;
                row.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
                row.progress_centi_pct = 10000;
                if (!data.live({row})) {
                    return 6;
                }
                data.socket.disconnectFromHost();
            }
            peer.socket.disconnectFromHost();
            return abnormal ? 70 : 0;
        }
        peer.messages.clear(); // Leave commands and reconciliation requests unanswered.
    }
    return 3;
}

void ServerTests::interruptedStart()
{
    Fixture f;
    f.options.instance = "claim-test";
    const QJsonObject starting {
        {"state", "starting"}, {"program", f.options.program},
        {"pid", "0"}, {"creation", "0"}, {"batch", ""},
        {"instanceFingerprint", ""}, {"ctrlGen", 0}, {"dataGen", 0}
    };
    const auto rejected = [&](const QString &key, const QJsonValue &value) {
        Fixture invalid;
        auto record = starting;
        record[key] = value;
        QFile file(invalid.options.processPath());
        const auto content = QJsonDocument(record).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
            return false;
        }
        file.close();
        ProcessGuard guard(invalid.options);
        return guard.acquire() && !guard.pendingStartClaim()
            && guard.poll() == State::LinkLostUnverified;
    };
    QVERIFY(rejected("pid", "123"));
    QVERIFY(rejected("creation", QJsonValue::Undefined));
    QVERIFY(rejected("batch", "previous"));
    QVERIFY(rejected("ctrlGen", 1));
    QVERIFY(rejected("instance", "other"));
    QVERIFY(rejected("program", f.options.program + ".other"));
    QFile marker(f.options.processPath());
    QVERIFY(marker.open(QIODevice::WriteOnly));
    const auto bytes = QJsonDocument(starting).toJson();
    QCOMPARE(marker.write(bytes), bytes.size());
    marker.close();
    f.create();
    QCOMPARE(f.health().simulator_state, State::LinkLostUnverified);
    QVERIFY(f.controller->startSimulator(f.config));
    QCOMPARE(f.launches.load(), 0);
    QVERIFY(!f.controller->recoverSimulator());
    QProcess child;
    child.start(f.options.program, {kConfigArg, f.options.configPath(), kPortArg,
                                    QString::number(f.config.listen_port), kInstanceArg,
                                    f.options.instance});
    QVERIFY(child.waitForStarted());
    const auto pid = child.processId();
    QTRY_VERIFY(f.health().ctrl_handshake_ready);
    QCOMPARE(f.health().simulator_state, State::RunningVerified);
    QCOMPARE(f.launches.load(), 0);
    const auto saved = processMarker(f.options);
    QCOMPARE(saved["state"].toString(), QString("started"));
    QCOMPARE(saved["pid"].toString().toLongLong(), pid);
    QVERIFY(saved["creation"].toString().toULongLong() > 0);
    QCOMPARE(saved["ctrlGen"].toInt(), 1);
    QCOMPARE(saved["instanceFingerprint"].toString().size(), 64);
    const auto batch = f.health().active_batch_id;
    QCOMPARE(saved["batch"].toString().toLatin1(),
             QByteArray(reinterpret_cast<const char *>(batch.data()), batch.size()).toHex());
    f.controller->stopSimulator();
    QTRY_COMPARE(f.health().simulator_state, State::Stopped);
    QTRY_COMPARE(child.state(), QProcess::NotRunning);
    QCOMPARE(child.exitCode(), 0);
}

void ServerTests::detachedProcess()
{
    Fixture f;
    f.options = parseOptions({"test", "--data-dir", f.directory.path(),
                              "--simulator-path", QCoreApplication::applicationFilePath(),
                              "--instance", "process-test"});
    QVERIFY(f.start());
    QTRY_VERIFY(f.health().ctrl_handshake_ready);
    const auto original = f.health().active_batch_id;
    QCOMPARE(f.health().simulator_state, State::RunningVerified);
    QCOMPARE(f.controller->dispatch(1, insertJob()).lifecycle, Life::SentPending);
    f.controller->close();
    AlarmRecord active;
    active.run_batch_id = original;
    active.device_id = 1;
    active.rule_id = 1;
    active.rule_version = 1;
    active.event_id = 1;
    f.repo.events.push_back(active);
    QVERIFY(f.start());
    QTRY_VERIFY(f.health().ctrl_handshake_ready);
    QCOMPARE(f.health().active_batch_id, original);
    QCOMPARE(f.repo.alarms().front().phase, Phase::Active);
    QCOMPARE(f.repo.commands().front().lifecycle, Life::SentPending);
    QVERIFY(!f.controller->recoverSimulator());
    QTRY_VERIFY_WITH_TIMEOUT(f.health().can_recover_simulator, 6000);
    QCOMPARE(f.health().simulator_state, State::CrashedExited);
    QVERIFY(f.controller->recoverSimulator());
    QVERIFY(!f.controller->recoverSimulator());
    QTRY_VERIFY(f.health().ctrl_handshake_ready && f.health().active_batch_id != original);
    QTRY_COMPARE(f.repo.alarms().front().phase, Phase::BatchEndedRecoveryUnknown);
    QTRY_COMPARE(f.repo.commands().front().lifecycle, Life::UnknownStopped);
    QTRY_COMPARE(f.outcomes().size(), 1u);
    QCOMPARE(f.outcomes().front().run_batch_id, original);
    f.controller->stopSimulator();
    QTRY_COMPARE(f.health().simulator_state, State::Stopped);
    QVERIFY(!f.controller->recoverSimulator());
}

void ServerTests::stopRetryAndTail()
{
    Fixture f;
    f.options = parseOptions({"test", "--data-dir", f.directory.path(),
                              "--simulator-path", QCoreApplication::applicationFilePath(),
                              "--instance", "tail-test"});
    f.repo.blockTask = true;
    QVERIFY(f.start());
    QTRY_COMPARE(f.repo.history().size(), 2u);
    QTRY_VERIFY(f.health().can_dispatch_command);
    const auto batch = f.health().active_batch_id;
    f.controller->stopSimulator();
    QTRY_VERIFY(!f.health().ctrl_handshake_ready);
    QVERIFY(f.health().data_handshake_ready);
    QVERIFY(f.health().simulator_state != State::Stopped);
    QTRY_VERIFY(f.health().ctrl_handshake_ready && f.health().can_dispatch_command);
    QCOMPARE(f.health().active_batch_id, batch);
    QVERIFY(!f.repo.writeEntered.tryAcquire(1, 200)); // No blind retry.
    f.controller->stopSimulator();
    QVERIFY(f.repo.writeEntered.tryAcquire(1, 3000));
    QTRY_VERIFY(!f.health().ctrl_handshake_ready && !f.health().data_handshake_ready);
    QCOMPARE(f.repo.history().size(), 3u);
    QCOMPARE(f.repo.history().back().sample.job_id, 88u);
    QTest::qWait(1100); // Allow an exit check while the terminal write is held.
    // Trigger another process poll after the child exited but before the
    // receipt. The persistent marker must respect the same barrier as health.
    QVERIFY(!f.controller->startSimulator(f.config));
    QCOMPARE(processMarker(f.options)["state"].toString(), QString("stopping"));
    QVERIFY(f.health().simulator_state != State::Stopped);
    QVERIFY(!f.health().can_recover_simulator);
    f.repo.allowWrite.release();
    QTRY_COMPARE(f.health().simulator_state, State::Stopped);
    QCOMPARE(processMarker(f.options)["state"].toString(), QString("stopped"));
    QCOMPARE(f.repo.tasks().size(), 1u);
    QCOMPARE(f.repo.tasks().front().job_id, 88u);
    QCOMPARE(f.repo.tasks().front().state, TaskTerminalState::Completed);
}

void ServerTests::stopDeadline()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    f.controller->stopSimulator();
    QVERIFY(f.ctrl.read(MsgType::ShutdownNotice));
    f.ctrl.messages.pop_front();
    QTRY_VERIFY(!f.health().can_dispatch_command);
    QTRY_VERIFY_WITH_TIMEOUT(f.health().can_dispatch_command, 7000);
    QVERIFY(f.health().simulator_state != State::Stopped);
    QVERIFY(!f.ctrl.read(MsgType::ShutdownNotice, 100));
    QVERIFY(f.ctrl.send({MsgType::ShutdownNotice, ShutdownNoticePayload{ShutdownReason::Normal, 1}}));
    QVERIFY(f.ctrl.hello()); // The expired confirmation cannot enter DATA drain.
    f.controller->stopSimulator();
    QVERIFY(f.ctrl.read(MsgType::ShutdownNotice));
    QVERIFY(f.health().simulator_state != State::Stopped);
}

void ServerTests::immediateStopClose()
{
    Fixture f;
    f.options = parseOptions({"test", "--data-dir", f.directory.path(),
                              "--simulator-path", QCoreApplication::applicationFilePath(),
                              "--instance", "close-test"});
    f.repo.delay = 150; // A pending receipt must not quit the waiting service.
    QVERIFY(f.start());
    QTRY_VERIFY(!f.view().data_stale);
    QTRY_VERIFY(f.health().ctrl_handshake_ready && f.health().data_handshake_ready);
    f.controller->stopSimulator();
    f.controller->close(); // Peer delays both its acknowledgement and its last DATA.
    QCOMPARE(processMarker(f.options)["state"].toString(), QString("stopped"));
    QCOMPARE(f.repo.history().size(), 3u);
    QCOMPARE(f.repo.history().back().sample.job_id, 88u);
    QCOMPARE(f.repo.history().back().source, SampleSource::Live);
    QCOMPARE(f.repo.tasks().size(), 1u);
    QCOMPARE(f.repo.tasks().front().job_id, 88u);
    QCOMPARE(f.repo.tasks().front().state, TaskTerminalState::Completed);
}

void ServerTests::unconfirmedStopClose()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QElapsedTimer elapsed;
    elapsed.start();
    f.controller->stopSimulator();
    f.controller->close(); // CTRL stays connected but never acknowledges.
    QVERIFY(elapsed.elapsed() >= 4900 && elapsed.elapsed() < 7000);
    QCOMPARE(processMarker(f.options)["state"].toString(), QString("started"));
    QCOMPARE(f.launches.load(), 1);
    QVERIFY(f.start());
    QCOMPARE(f.launches.load(), 1);
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
}

void ServerTests::confirmedExitCode_data()
{
    QTest::addColumn<int>("code");
    QTest::newRow("zero") << 0;
    QTest::newRow("nonzero") << 70;
}

void ServerTests::confirmedExitCode()
{
    QFETCH(int, code);
    std::atomic_bool confirmed = false;
    Fixture f;
    f.options = parseOptions({"test", "--data-dir", f.directory.path(),
                              "--simulator-path", QCoreApplication::applicationFilePath(),
                              "--instance", QString("exit-%1").arg(code)});
    QVERIFY(f.start());
    QTRY_VERIFY(f.health().ctrl_handshake_ready);
    f.controller->observeHealth([&](const ConsoleHealthState &state) {
        std::lock_guard guard(f.lock);
        f.healthState = state;
        if (state.status_summary.find("停机已确认") != std::string::npos) {
            confirmed = true;
        }
    });
    f.controller->stopSimulator();
    QTRY_COMPARE(f.health().simulator_state, code ? State::CrashedExited : State::Stopped);
    QVERIFY(confirmed.load());
    QCOMPARE(f.health().can_recover_simulator, code != 0);
    QCOMPARE(processMarker(f.options)["state"].toString(), code ? QString("exited") : QString("stopped"));
}

} // namespace fdm::server::test

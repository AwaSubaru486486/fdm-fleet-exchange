#include "harness.h"

#include "command_digest.h"

#include <thread>

namespace fdm::server::test {

void ServerTests::dispatchAndArchive()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QTRY_VERIFY(f.health().can_dispatch_command);
    for (std::uint64_t i = 1; i <= 2; ++i) {
        auto intent = insertJob();
        intent.cmd_id = 100;
        intent.param_digest.fill(9);
        const auto record = f.controller->dispatch(900 + i, intent);
        QCOMPARE(record.lifecycle, Life::SentPending);
        QCOMPARE(record.archive_status, ArchiveStatus::Committed);
        QCOMPARE(record.request.cmd_id, i);
        QCOMPARE(f.repo.commands().size(), i);
        QVERIFY(f.ctrl.read(MsgType::CmdRequest));
        const auto request = std::get<CmdRequestPayload>(f.ctrl.messages.front().body);
        f.ctrl.messages.pop_front();
        CommandParams params;
        QVERIFY(decodeCommandParams(request.cmd_type, request.params, &params));
        QCOMPARE(std::get<InsertJobCommandParams>(params).job_id, i);
        QVERIFY(verifyCommandParamDigest(request));
        QVERIFY(request.param_digest != intent.param_digest);
        QCOMPARE(request.cmd_id, i);
        QVERIFY(f.ctrl.send({MsgType::CmdAck, executed(i)}));
    }
    QTRY_COMPARE(f.outcomes().size(), 2u);
    CmdRequestPayload speed;
    speed.device_id = 1;
    speed.cmd_type = CommandType::SetSpeedMultiplier;
    speed.params = encodeCommandParams(speed.cmd_type, SetSpeedCommandParams{1000});
    const auto issued = f.controller->dispatch(905, speed);
    QCOMPARE(issued.request.device_id, 0u);
    QCOMPARE(issued.request.target_scope, CommandScope::Fleet);
    QVERIFY(verifyCommandParamDigest(issued.request));
    QVERIFY(f.ctrl.read(MsgType::CmdRequest));
    f.ctrl.messages.pop_front();
    QVERIFY(f.ctrl.send({MsgType::CmdAck, executed(3)}));
    QTRY_COMPARE(f.outcomes().size(), 3u);

    CmdRequestPayload cancel;
    cancel.device_id = 1;
    cancel.cmd_type = CommandType::CancelJob;
    cancel.params = encodeCommandParams(cancel.cmd_type, CancelJobCommandParams{2});
    const auto sent = f.controller->dispatch(906, cancel);
    QCOMPARE(sent.request.params, cancel.params);
    QVERIFY(f.ctrl.read(MsgType::CmdRequest));
    f.repo.failResult = true;
    QVERIFY(f.ctrl.send({MsgType::CmdAck, executed(sent.request.cmd_id)}));
    QTRY_COMPARE(f.outcomes().size(), 4u);
    const auto last = f.outcomes().back();
    QCOMPARE(last.lifecycle, Life::Concluded);
    QVERIFY(last.has_evidence);
    QCOMPARE(last.evidence.cmd_id, sent.request.cmd_id);
    QCOMPARE(last.exec_status, CommandExecStatus::Executed);
    QCOMPARE(last.evidence.applied_device_version, 10u);
    QCOMPARE(last.archive_status, ArchiveStatus::Failed);
    QVERIFY(!f.repo.prematureSuccess);
    QVERIFY(f.health().storage_degraded);
    QCOMPARE(f.repo.tasks().size(), 1u);
    const auto task = f.repo.tasks().front();
    QCOMPARE(task.state, TaskTerminalState::Canceled);
    QCOMPARE(task.job_id, 2u);
    QCOMPARE(task.cmd_id, sent.request.cmd_id);
}

void ServerTests::intentFailure()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    f.repo.failIntent = true;
    const auto result = f.controller->dispatch(11, insertJob());
    QCOMPARE(result.lifecycle, Life::NotSent);
    QCOMPARE(result.archive_status, ArchiveStatus::Failed);
    QTRY_VERIFY(f.health().storage_degraded);
    QVERIFY(!f.health().can_dispatch_command);
    f.repo.failIntent = false;
    QCOMPARE(f.controller->dispatch(12, insertJob()).lifecycle, Life::NotSent);
    QVERIFY(f.repo.commands().empty());
    QVERIFY(!f.ctrl.read(MsgType::CmdRequest, 150));
    QVERIFY(f.ctrl.messages.empty());
}

void ServerTests::generationChangesDuringCommit()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    CommandDispatchRecord returned;
    f.repo.delayIntent = 750;
    std::jthread caller([&] { returned = f.controller->dispatch(10, insertJob()); });
    QTRY_COMPARE(f.repo.delayIntent.load(), 0);
    QVERIFY(!f.ctrl.read(MsgType::CmdRequest, 50));
    Wire next;
    QVERIFY(next.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(next.hello());
    caller.join();
    QCOMPARE(returned.lifecycle, Life::NotSent);
    QCOMPARE(returned.issued_ctrl_gen, 1u);
    QCOMPARE(f.repo.commands().front().lifecycle, Life::NotSent);
    QVERIFY(!f.repo.prematureSuccess);
    QVERIFY(!next.read(MsgType::CmdRequest, 100));
    QVERIFY(next.messages.empty());
}

void ServerTests::inconsistentAck()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    const auto sent = f.controller->dispatch(7, insertJob());
    QVERIFY(f.ctrl.read(MsgType::CmdRequest));
    f.ctrl.messages.pop_front();
    const auto valid = executed(sent.request.cmd_id);
    // Change only the outer ID or status and recompute the frame CRC. The
    // typed encoder normally prevents generating these inconsistent pairs.
    for (unsigned offset : {0u, 8u}) {
        auto payload = encodeTypedMessage({MsgType::CmdAck, valid});
        payload[offset] = 2;
        auto &header = f.ctrl.header;
        ++header.channel_seq;
        header.msg_type = MsgType::CmdAck;
        const auto wire = encodeFrame(Frame{header, payload});
        QVERIFY(!wire.empty());
        f.ctrl.socket.write(reinterpret_cast<const char *>(wire.data()), wire.size());
        QVERIFY(f.ctrl.hello());
        QCOMPARE(f.repo.commands().front().lifecycle, Life::SentPending);
        QVERIFY(f.outcomes().empty());
    }
    QVERIFY(f.ctrl.send({MsgType::CmdAck, valid}));
    QTRY_COMPARE(f.outcomes().size(), 1u);
    QCOMPARE(f.outcomes().front().evidence.cmd_id, sent.request.cmd_id);
}

void ServerTests::reconnectQuery()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    for (unsigned i = 1; i <= 3; ++i) {
        QCOMPARE(f.controller->dispatch(i, insertJob()).lifecycle, Life::SentPending);
        QVERIFY(f.ctrl.read(MsgType::CmdRequest));
        f.ctrl.messages.pop_front();
    }
    auto current = reading(1, 1000);
    current.device_version = 22;
    QVERIFY(f.data.live({current}));
    QTRY_COMPARE(f.view().sample.device_version, 22u);
    CmdQueryRespPayload response;
    response.cmd_id = 1;
    QVERIFY(f.ctrl.send({MsgType::CmdQueryResp, response})); // Not yet queried.
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.outcomes().empty());
    Wire fresh;
    QVERIFY(fresh.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(fresh.hello());
    for (unsigned i = 1; i <= 3; ++i) {
        QVERIFY(fresh.read(MsgType::CmdQueryReq));
        const auto query = std::get<CmdQueryReqPayload>(fresh.messages.front().body);
        fresh.messages.pop_front();
        QCOMPARE(query.cmd_id, i);
        QCOMPARE(query.run_batch_id, batchA);
        response.cmd_id = i;
        response.query_status = static_cast<CmdQueryStatus>(i - 1);
        response.evidence = i == 1 ? executed(i).evidence : CommandStateEvidence{};
        QVERIFY(fresh.send({MsgType::CmdQueryResp, response}));
    }
    QTRY_COMPARE(f.outcomes().size(), 3u);
    const auto results = f.outcomes();
    QCOMPARE(results[0].lifecycle, Life::Concluded);
    QCOMPARE(results[0].evidence.applied_device_version, 10u);
    QCOMPARE(f.view().sample.device_version, 22u);
    for (int i : {1, 2}) {
        QCOMPARE(results[i].lifecycle, Life::UnknownStopped);
        QCOMPARE(results[i].exec_status, CommandExecStatus::Unknown);
        QVERIFY(!results[i].has_evidence);
    }
    QVERIFY(fresh.hello());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 3));
    QVERIFY(f.ctrl.hello());
    QVERIFY(!f.ctrl.read(MsgType::CmdQueryReq, 150));
    QVERIFY(f.ctrl.messages.empty());
}

void ServerTests::restartAndBatchChange()
{
    Fixture f;
    CommandDispatchRecord done;
    done.run_batch_id = batchA;
    done.request = insertJob(730);
    done.request.cmd_id = 601;
    done.lifecycle = Life::Concluded;
    f.repo.records.push_back(done);
    f.repo.jobs.push_back({batchA, 1, 750, 1, 0, 1, TaskTerminalState::Completed});
    AlarmRecord event;
    event.run_batch_id = batchA;
    event.device_id = 1;
    event.rule_id = 1;
    event.rule_version = 1;
    event.event_id = 800;
    event.phase = Phase::RecoveredPhysical;
    event.acknowledged = true;
    f.repo.events.push_back(event);
    QVERIFY(f.connectBoth());
    QVERIFY(f.data.live({reading(1, 1000, 30000)}));
    QTRY_COMPARE(f.repo.alarms().size(), 2u);
    QCOMPARE(f.repo.alarms().back().event_id, 801u);
    const auto issued = f.controller->dispatch(1, insertJob());
    QCOMPARE(issued.request.cmd_id, 602u);
    CommandParams params;
    QVERIFY(decodeCommandParams(issued.request.cmd_type, issued.request.params, &params));
    QCOMPARE(std::get<InsertJobCommandParams>(params).job_id, 751u);
    QVERIFY(f.ctrl.read(MsgType::CmdRequest));
    f.controller->close();
    const auto saved = f.repo.saves.load();
    QVERIFY(f.start());
    QCOMPARE(f.launches.load(), 1);
    QCOMPARE(f.repo.saves.load(), saved);
    QCOMPARE(f.repo.pendingReads.load(), 2);
    QVERIFY(f.repo.fullReads.load() >= 2);
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 1));
    QVERIFY(!f.ctrl.hello()); // A console restart does not reopen a closed generation.
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(!f.ctrl.hello({9})); // The same batch still belongs to the original instance.
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 2));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.read(MsgType::CmdQueryReq));
    QCOMPARE(std::get<CmdQueryReqPayload>(f.ctrl.messages.front().body).cmd_id, 602u);
    QTRY_COMPARE(f.view().unacknowledged_count, 1u);
    const auto second = f.controller->dispatch(2, insertJob());
    QCOMPARE(second.request.cmd_id, 603u);
    QVERIFY(decodeCommandParams(second.request.cmd_type, second.request.params, &params));
    QCOMPARE(std::get<InsertJobCommandParams>(params).job_id, 752u);
    f.controller->close();
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1, batchB));
    QVERIFY(!f.data.hello({8}));
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 9, batchB));
    QVERIFY(!f.data.hello()); // Same verified PID and fingerprint, different batch.
    QCOMPARE(f.health().active_batch_id, BatchId{});
    QVERIFY(f.outcomes().empty());
    QCOMPARE(f.repo.alarms()[1].phase, Phase::Active);
    QCOMPARE(f.repo.commands()[1].lifecycle, Life::SentPending);
    QCOMPARE(f.repo.commands()[2].lifecycle, Life::SentPending);
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 1));
    QVERIFY(!f.data.hello()); // Rejection did not clear the DATA high-water mark.
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(f.data.hello());
    QVERIFY(f.ctrl.connectTo(f.config.listen_port, ChannelRole::Ctrl, 3));
    QVERIFY(f.ctrl.hello());
    QVERIFY(f.ctrl.read(MsgType::CmdQueryReq));
    QTRY_COMPARE(f.health().active_batch_id, batchA);
    QCOMPARE(f.repo.alarms()[1].phase, Phase::Active);
}

void ServerTests::restartSuppression()
{
    Fixture f;
    QVERIFY(f.connectBoth());
    QVERIFY(f.data.live({reading(1, 3000, 27000), reading(2, 4000, 26000)}));
    QTRY_COMPARE(f.repo.history().size(), 4u);
    QCOMPARE(f.repo.alarms().front().phase, Phase::RecoveredPhysical);
    f.controller->close();
    QVERIFY(f.start());
    QVERIFY(f.data.connectTo(f.config.listen_port, ChannelRole::Data, 2));
    QVERIFY(f.data.hello());
    QVERIFY(f.data.snapshot({1, 2}, 2));
    QVERIFY(f.data.live({reading(3, 13000, 27000), reading(4, 14000, 26000),
                         reading(5, 33000, 27000)}));
    QTRY_COMPARE(f.repo.alarms().size(), 3u);
    const auto events = f.repo.alarms();
    QCOMPARE(events[1].reminder_count, 0u);
    QCOMPARE(events[2].reminder_count, 1u);
    QCOMPARE(events[2].event_id, 3u);
}

void ServerTests::rulesReadFailure()
{
    Fixture f;
    f.repo.failRulesRead = true;
    QVERIFY(f.connectBoth());
    QVERIFY(f.health().storage_degraded);
    AlarmRule edit;
    edit.rule_id = 1;
    QCOMPARE(f.controller->updateRule(edit).status, ArchiveStatus::Failed);
    QCOMPARE(f.repo.saves.load(), 0);
    QCOMPARE(f.controller->dispatch(1, insertJob()).lifecycle, Life::NotSent);
    auto controller = createConsoleController(f.repo);
    ConsoleHealthState snapshot;
    controller->observeHealth([&](const auto &value) { snapshot = value; });
    QVERIFY(snapshot.storage_degraded);
    controller->close();

    Fixture other;
    other.repo.failAlarmRead = true;
    QVERIFY(other.connectBoth());
    QVERIFY(other.health().storage_degraded);
    QVERIFY(other.data.live({reading(1, 3000, 29000)}));
    QTRY_COMPARE(other.view().sample.sample_seq, 1u);
    QVERIFY(other.repo.history().empty());
    other.repo.failAlarmRead = false;
    QVERIFY(other.repo.alarms().empty()); // No writes using unverified event IDs.
    QCOMPARE(other.repo.writes.load(), 0);
}

} // namespace fdm::server::test

#include "test_simulator.h"

#include "command_digest.h"
#include "config_loader.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>
#include <QtCore/qt_windows.h>

namespace fdm::simulator {

using namespace common;

bool writeSingleDevice(QTemporaryFile &file, quint16 port, int intervalMs, int speed)
{
    QFile example("fleet.json");
    if (!example.open(QIODevice::ReadOnly) || !file.open()) {
        return false;
    }
    auto object = QJsonDocument::fromJson(example.readAll()).object();
    const auto devices = object.value("devices").toArray();
    object["devices"] = QJsonArray{devices.at(36)};
    object["max_devices"] = 37;
    object["listen_port"] = port;
    object["process_sample_interval_ms"] = intervalMs;
    object["default_speed_multiplier_centi"] = speed;
    const auto json = QJsonDocument(object).toJson();
    return file.write(json) == json.size() && file.flush();
}

CmdRequestPayload request(std::uint64_t id, CommandType type,
                          const CommandParams &params, std::uint32_t device)
{
    CmdRequestPayload result;
    result.cmd_id = id;
    result.cmd_type = type;
    result.device_id = device;
    if (type == CommandType::SetSpeedMultiplier) {
        result.target_scope = CommandScope::Fleet;
        result.device_id = 0;
    }
    result.params = encodeCommandParams(type, params);
    result.param_digest = computeCommandParamDigest(result);
    return result;
}

void SimulatorTests::initTestCase()
{
    qInfo() << "Qt runtime" << qVersion() << "simulator" << FDM_SIMULATOR_EXE;
    for (const auto *name : {L"Qt6Core.dll", L"Qt6Network.dll", L"Qt6Test.dll"}) {
        const auto module = GetModuleHandleW(name);
        QVERIFY(module != nullptr);
        wchar_t path[1024] {};
        const auto count = GetModuleFileNameW(module, path, 1024);
        QVERIFY(count && count < 1024);
        qInfo().noquote() << QString::fromWCharArray(path);
    }
    QVERIFY(QFile::exists(FDM_SIMULATOR_EXE));
    const auto config = loadFleetInitConfig("fleet.json");
    QVERIFY(config.ok);
    QCOMPARE(config.config.devices.size(), 100u);
}

namespace {

FleetInitConfig singleConfig()
{
    auto config = loadFleetInitConfig("fleet.json").config;
    config.devices = {config.devices.at(36)};
    return config;
}

const InsertJobCommandParams longJob {888, 200, 10, 200000};

} // namespace

void SimulatorTests::clocksAndConsumption()
{
    QTemporaryFile file("single-XXXXXX.json");
    QVERIFY(writeSingleDevice(file));
    const auto loaded = loadFleetInitConfig(file.fileName());
    QVERIFY(loaded.ok);
    const auto batch = newId();
    Fleet fleet(loaded.config, batch);
    TelemetryOutbox outbox(batch);
    const auto cold = fleet.snapshot().items;
    QCOMPARE(cold.size(), 1u);
    QCOMPARE(cold.front().heartbeat.device_id, 37u);
    QCOMPARE(cold.front().latest_sample.sample_seq, 0ull);
    QCOMPARE(cold.front().live_start_seq, 1ull);
    QVERIFY(validateFreshSnapshotItem(cold.front()).ok);
    QCOMPARE(fleet.command(request(1, CommandType::InsertJob, longJob), 100).exec_status,
             CommandExecStatus::Executed);

    fleet.advanceTo(750, 10750, outbox);
    const auto first = fleet.snapshot().items.front().latest_sample;
    QCOMPARE(first.sample_seq, 1ull);
    QCOMPARE(first.sample_real_utc_ms, 10500ull);
    const auto speed = fleet.command(request(2, CommandType::SetSpeedMultiplier,
                                             SetSpeedCommandParams{1000}), 10750);
    QCOMPARE(speed.applied_global_control_version, 2u);
    QCOMPARE(fleet.snapshot().items.front().latest_sample, first);
    fleet.advanceTo(1750, 11750, outbox);
    QCOMPARE(fleet.heartbeats(11750).process_time_ms, 10750ull);
    fleet.command(request(3, CommandType::SetSpeedMultiplier, SetSpeedCommandParams{100}), 11750);
    fleet.advanceTo(2000, 12000, outbox);
    outbox.schedule(false, 2000);
    TypedMessage msg;
    QVERIFY(outbox.beginNext(2000, msg));
    const auto &samples = std::get<TelemetryBatchPayload>(msg.body).samples;
    QCOMPARE(samples.size(), 22u);
    std::uint64_t numerator = 0;
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto &s = samples[i];
        QCOMPARE(s.device_id, 37u);
        QCOMPARE(s.sample_seq, i + 1);
        QCOMPARE(s.recv_real_utc_ms, 0ull);
        QCOMPARE(s.process_time_ms, (i + 1) * 500);
        QCOMPARE(s.global_control_version, i == 0 ? 1u : (i == 21 ? 3u : 2u));
        QCOMPARE(s.device_version, 2u);
        numerator += s.material_flow_mg_per_min * 500ull;
        total += s.filament_consumed_delta_mg;
        QCOMPARE(total, numerator / 60000);
        QCOMPARE(s.filament_remaining_mg, 2000000u - total);
    }
    QCOMPARE(samples.back().current_layer, 1u);
    QCOMPARE(samples.back().remaining_time_s, 1989u);
}

void SimulatorTests::hundredDevices()
{
    auto config = loadFleetInitConfig("fleet.json").config;
    config.default_speed_multiplier_centi = 1000;
    const auto batch = newId();
    Fleet fleet(config, batch);
    TelemetryOutbox outbox(batch);
    for (unsigned id = 1; id <= 100; ++id) {
        const auto ack = fleet.command(request(id, CommandType::InsertJob, longJob, id), 10);
        QCOMPARE(ack.exec_status, CommandExecStatus::Executed);
    }
    fleet.advanceTo(1000, 2000, outbox);
    const auto snapshot = fleet.snapshot();
    QCOMPARE(snapshot.items.size(), 100u);
    QVERIFY(snapshot.chunk.chunk_set_id != batch);
    QCOMPARE(fleet.heartbeats(2000).items.size(), 100u);
    outbox.schedule(false, 1000);
    TypedMessage message;
    for (unsigned id = 1; id <= 100; ++id) {
        const auto &item = snapshot.items[id - 1];
        QVERIFY(validateFreshSnapshotItem(item).ok);
        QCOMPARE(item.heartbeat.device_id, id);
        QCOMPARE(item.heartbeat.last_sample_seq, 20ull);
        QVERIFY(outbox.beginNext(1000, message));
        QCOMPARE(message.type, MsgType::TelemetryBatch);
        const auto &samples = std::get<TelemetryBatchPayload>(message.body).samples;
        QCOMPARE(samples.size(), 20u);
        std::uint64_t numerator = 0;
        for (const auto &s : samples) {
            QCOMPARE(s.device_id, id);
            QVERIFY(s.hotend_temperature_centi_c >= 20500 && s.hotend_temperature_centi_c <= 23500);
            QVERIFY(s.bed_temperature_centi_c >= 6000 && s.bed_temperature_centi_c <= 7500);
            QVERIFY(s.heater_power_centi_pct >= 4000 && s.heater_power_centi_pct <= 8500);
            QVERIFY(s.fan_speed_centi_pct >= 5000 && s.fan_speed_centi_pct <= 10000);
            QVERIFY(s.feed_rate_centi_mm_s >= 4000 && s.feed_rate_centi_mm_s <= 8000);
            QVERIFY(s.material_flow_mg_per_min >= 3000 && s.material_flow_mg_per_min <= 8000);
            numerator += s.material_flow_mg_per_min * 500ull;
            QCOMPARE(s.filament_remaining_mg, 2000000u - numerator / 60000);
        }
        QCOMPARE(samples.back(), item.latest_sample);
        QVERIFY(outbox.written(kFrameHeaderBytes + encodeTypedMessage(message).size()
                               + kFrameTrailerBytes));
    }
    QVERIFY(!outbox.beginNext(1000, message));
}

void SimulatorTests::faultsAndRecovery()
{
    auto config = singleConfig();
    config.devices[0].hotend_limit_centi_c = 28300;
    const auto batch = newId();
    Fleet fleet(config, batch);
    TelemetryOutbox outbox(batch);
    fleet.command(request(1, CommandType::InsertJob, longJob), 1);
    std::uint64_t id = 1;
    std::uint64_t now = 10000;
    fleet.advanceTo(now, now, outbox);
    for (const auto fault : {FaultBit::HotendOverTemperature, FaultBit::FilamentRunout,
                             FaultBit::HeaterFailure, FaultBit::MotorStall}) {
        const auto before = fleet.snapshot().items[0].latest_sample;
        const auto inject = request(++id, CommandType::InjectFault, FaultCommandParams{fault});
        QCOMPARE(fleet.command(inject, now).evidence.fault_mask, faultMask(fault));
        now += 500;
        fleet.advanceTo(now, now, outbox);
        const auto bad = fleet.snapshot().items[0].latest_sample;
        QCOMPARE(bad.device_state, DeviceState::Fault);
        QCOMPARE(bad.fault_mask, faultMask(fault));
        QCOMPARE(bad.feed_rate_centi_mm_s, 0u);
        QCOMPARE(bad.material_flow_mg_per_min, 0u);
        QCOMPARE(bad.current_layer, before.current_layer);
        QCOMPARE(bad.progress_centi_pct, before.progress_centi_pct);
        QCOMPARE(bad.filament_remaining_mg, before.filament_remaining_mg);
        if (fault == FaultBit::HotendOverTemperature) {
            QVERIFY(bad.hotend_temperature_centi_c > 28300);
        }
        if (fault == FaultBit::HeaterFailure) {
            QCOMPARE(bad.heater_power_centi_pct, 10000u);
            QVERIFY(before.hotend_temperature_centi_c - bad.hotend_temperature_centi_c > 750);
        }
        const auto clear = request(++id, CommandType::ClearFault, FaultCommandParams{fault});
        QCOMPARE(fleet.command(clear, now).evidence.device_state, DeviceState::Printing);
        now += 10000;
        fleet.advanceTo(now, now, outbox);
        const auto recovered = fleet.snapshot().items[0].latest_sample;
        QCOMPARE(recovered.fault_mask, 0u);
        QVERIFY(recovered.hotend_temperature_centi_c <= 23500);
        QVERIFY(recovered.feed_rate_centi_mm_s >= 4000);
        QVERIFY(recovered.progress_centi_pct > bad.progress_centi_pct);
    }
    for (const auto bit : {FaultBit::MotorStall, FaultBit::HeaterFailure}) {
        fleet.command(request(++id, CommandType::InjectFault, FaultCommandParams{bit}), now);
    }
    const auto clear = request(++id, CommandType::ClearFault, FaultCommandParams{FaultBit::MotorStall});
    const auto result = fleet.command(clear, now);
    QCOMPARE(result.evidence.device_state, DeviceState::Fault);
    QCOMPARE(result.evidence.fault_mask, faultMask(FaultBit::HeaterFailure));

    const auto hot = request(1, CommandType::InjectFault,
                             FaultCommandParams{FaultBit::HotendOverTemperature});
    config.devices[0].hotend_limit_centi_c = 49999;
    Fleet edge(config, batch);
    TelemetryOutbox edgeQueue(batch);
    QCOMPARE(edge.command(hot, now).exec_status, CommandExecStatus::Executed);
    edge.advanceTo(500, now, edgeQueue);
    const auto peak = edge.snapshot().items[0].latest_sample;
    QCOMPARE(peak.hotend_temperature_centi_c, 50000);
    QVERIFY(validateTelemetrySample(peak).ok);
    config.devices[0].hotend_limit_centi_c = 50000;
    Fleet capped(config, batch);
    QCOMPARE(capped.command(hot, now).exec_status, CommandExecStatus::RejectedInvalid);
    QCOMPARE(capped.heartbeats(now).items.front().fault_mask, 0u);
}

void SimulatorTests::lowFilament()
{
    auto config = singleConfig();
    config.devices[0].initial_filament_mg = 100;
    config.devices[0].low_filament_threshold_mg = 52;
    const auto id = newId();
    Fleet printer(config, id);
    TelemetryOutbox queue(id);
    printer.command(request(1, CommandType::InsertJob, longJob), 1);
    printer.advanceTo(500, 500, queue);
    const auto atLimit = printer.snapshot().items.front().latest_sample;
    QCOMPARE(atLimit.filament_consumed_delta_mg, 48u);
    QCOMPARE(atLimit.filament_remaining_mg, 52u);
    QCOMPARE(atLimit.device_state, DeviceState::Printing);
    QCOMPARE(atLimit.fault_mask, 0u);
    printer.advanceTo(1000, 1000, queue);
    const auto below = printer.snapshot().items.front().latest_sample;
    QCOMPARE(below.filament_remaining_mg, 2u);
    QCOMPARE(below.device_state, DeviceState::Printing);
    QCOMPARE(below.fault_mask, 0u);
    printer.advanceTo(1500, 1500, queue);
    const auto depleted = printer.snapshot().items.front().latest_sample;
    QCOMPARE(depleted.filament_remaining_mg, 0u);
    QCOMPARE(depleted.device_state, DeviceState::Fault);
    QCOMPARE(depleted.fault_mask, faultMask(FaultBit::FilamentRunout));

    for (const unsigned low : {0u, 80u}) {
        auto config = singleConfig();
        config.devices[0].initial_filament_mg = 100;
        config.devices[0].low_filament_threshold_mg = low;
        const auto batch = newId();
        Fleet fleet(config, batch);
        TelemetryOutbox outbox(batch);
        fleet.command(request(1, CommandType::InsertJob, longJob), 1);
        fleet.advanceTo(2000, 2000, outbox);
        const auto last = fleet.snapshot().items[0].latest_sample;
        QCOMPARE(last.device_state, DeviceState::Fault);
        QCOMPARE(last.fault_mask, faultMask(FaultBit::FilamentRunout));
        QCOMPARE(last.filament_remaining_mg, 0u);
        QCOMPARE(last.material_flow_mg_per_min, 0u);
        outbox.schedule(false, 2000);
        TypedMessage message;
        QVERIFY(outbox.beginNext(2000, message));
        std::uint32_t balance = 100;
        for (const auto &sample : std::get<TelemetryBatchPayload>(message.body).samples) {
            QVERIFY(sample.filament_consumed_delta_mg <= balance);
            balance -= sample.filament_consumed_delta_mg;
            QCOMPARE(sample.filament_remaining_mg, balance);
        }
        if (balance == 0) {
            const auto clear = request(2, CommandType::ClearFault,
                                       FaultCommandParams{FaultBit::FilamentRunout});
            fleet.command(clear, 2001);
            fleet.advanceTo(2500, 2500, outbox);
            const auto empty = fleet.snapshot().items[0].latest_sample;
            QCOMPARE(empty.progress_centi_pct, last.progress_centi_pct);
            QCOMPARE(empty.filament_consumed_delta_mg, 0u);
            QCOMPARE(empty.fault_mask, faultMask(FaultBit::FilamentRunout));
        }
    }
}

void SimulatorTests::completionAndCancellation()
{
    const auto batch = newId();
    Fleet fleet(singleConfig(), batch);
    TelemetryOutbox outbox(batch);
    const InsertJobCommandParams shortJob {123, 2, 1, 200};
    const auto inserted = fleet.command(request(1, CommandType::InsertJob, shortJob), 1);
    QCOMPARE(inserted.evidence.device_state, DeviceState::Printing);
    QCOMPARE(fleet.command(request(2, CommandType::InsertJob, longJob), 2).exec_status,
             CommandExecStatus::RejectedInvalid);
    fleet.advanceTo(2000, 4000, outbox);
    const auto last = fleet.snapshot().items[0].latest_sample;
    QCOMPARE(last.job_id, shortJob.job_id);
    QCOMPARE(last.field_states.get(TelemetryFieldIndex::JobId), FieldStatus::Valid);
    QCOMPARE(last.current_layer, shortJob.total_layers);
    QCOMPARE(last.progress_centi_pct, 10000u);
    QCOMPARE(last.remaining_time_s, 0u);
    fleet.advanceTo(2500, 4500, outbox);
    const auto idle = fleet.snapshot().items[0].latest_sample;
    QCOMPARE(idle.job_id, 0ull);
    QCOMPARE(idle.device_state, DeviceState::Idle);
    QCOMPARE(idle.field_states.get(TelemetryFieldIndex::JobId), FieldStatus::NotApplicable);
    QCOMPARE(idle.device_version, last.device_version + 1);
    const auto next = fleet.command(request(3, CommandType::InsertJob, longJob), 4501);
    const auto wrong = fleet.command(request(4, CommandType::CancelJob, CancelJobCommandParams{123}), 4502);
    QCOMPARE(wrong.exec_status, CommandExecStatus::RejectedInvalid);
    QCOMPARE(wrong.applied_device_version, next.applied_device_version);
    const auto cancel = request(5, CommandType::CancelJob, CancelJobCommandParams{longJob.job_id});
    const auto ack = fleet.command(cancel, 4503);
    QCOMPARE(ack.applied_device_version, next.applied_device_version + 1);
    QCOMPARE(ack.evidence.device_state, DeviceState::Idle);
    fleet.advanceTo(3000, 5000, outbox);
    QCOMPARE(fleet.snapshot().items[0].latest_sample.job_id, 0ull);
}

void SimulatorTests::commandEvidence()
{
    const auto batch = newId();
    Fleet fleet(singleConfig(), batch, 2);
    const auto insert = request(10, CommandType::InsertJob, longJob);
    auto wrongScope = request(1, CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000});
    wrongScope.target_scope = CommandScope::SingleDevice;
    wrongScope.device_id = 37;
    QCOMPARE(fleet.command(wrongScope, 5).exec_status, CommandExecStatus::RejectedInvalid);
    const auto wrongValue = request(2, CommandType::SetSpeedMultiplier, SetSpeedCommandParams{500});
    QCOMPARE(fleet.command(wrongValue, 6).exec_status, CommandExecStatus::RejectedInvalid);
    QCOMPARE(fleet.heartbeats(6).speed_multiplier_centi, 100u);
    QCOMPARE(fleet.heartbeats(6).global_control_version, 1u);
    auto corrupt = insert;
    corrupt.param_digest[0] ^= 1;
    QCOMPARE(fleet.command(corrupt, 10).exec_status, CommandExecStatus::RejectedInvalid);
    QCOMPARE(fleet.query({10, batch}).query_status, CmdQueryStatus::NotFoundInBatch);

    const auto original = fleet.command(insert, 11);
    QCOMPARE(original.exec_status, CommandExecStatus::Executed);
    QCOMPARE(fleet.command(insert, 12).evidence, original.evidence);
    const auto cancel = request(10, CommandType::CancelJob, CancelJobCommandParams{longJob.job_id});
    const auto conflict = fleet.command(cancel, 13);
    QCOMPARE(conflict.exec_status, CommandExecStatus::RejectedConflict);
    QCOMPARE(conflict.applied_device_version, original.applied_device_version);
    QVERIFY(!encodeTypedMessage({MsgType::CmdAck, conflict}).empty());
    auto later = cancel;
    later.cmd_id = 20;
    const auto cancelled = fleet.command(later, 14);
    QCOMPARE(cancelled.applied_device_version, original.applied_device_version + 1);
    QCOMPARE(fleet.query({10, batch}).evidence, original.evidence);
    QCOMPARE(fleet.query({10, newId()}).evidence, CommandStateEvidence{});
    auto skipped = insert;
    skipped.cmd_id = 15;
    QCOMPARE(fleet.command(skipped, 15).exec_status, CommandExecStatus::Expired);
    QCOMPARE(fleet.query({15, batch}).query_status, CmdQueryStatus::NotFoundInBatch);
    const auto nonexistent = request(21, CommandType::InsertJob, longJob, 1);
    const auto rejected = fleet.command(nonexistent, 16);
    QCOMPARE(rejected.exec_status, CommandExecStatus::RejectedInvalid);
    QCOMPARE(fleet.query({21, batch}).evidence, rejected.evidence);
    const auto expired = fleet.query({10, batch});
    QCOMPARE(expired.query_status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(expired.oldest_retained_cmd_id, 20ull);
    QCOMPARE(expired.evidence, CommandStateEvidence{});
    QCOMPARE(fleet.command(insert, 17).exec_status, CommandExecStatus::Expired);
    QVERIFY(!encodeTypedMessage({MsgType::CmdQueryResp, expired}).empty());
}

void SimulatorTests::guardedFramesAndGaps()
{
    const auto batch = newId();
    const auto frameBytes = kFrameHeaderBytes + kChunkBatchFixedBytes
        + kTelemetrySampleWireBytes + kFrameTrailerBytes;
    TelemetryOutbox outbox(batch, 2 * frameBytes, 100);
    TelemetrySample sample;
    sample.device_id = 37;
    sample.sample_seq = 1;
    TypedMessage message;
    outbox.record(sample);
    outbox.schedule(false, 1);
    QVERIFY(outbox.beginNext(1, message));
    QCOMPARE(message.type, MsgType::TelemetryBatch);
    QVERIFY(outbox.written(7));
    for (unsigned seq = 2; seq <= 4; ++seq) {
        sample.sample_seq = seq;
        outbox.record(sample);
        outbox.schedule(false, seq);
    }
    QVERIFY(!outbox.beginNext(5, message));
    QVERIFY(outbox.written(frameBytes - 7));
    QVERIFY(outbox.beginNext(5, message));
    QCOMPARE(message.type, MsgType::TelemetryGapNotice);
    const auto gap = std::get<TelemetryGapNoticePayload>(message.body);
    QCOMPARE(gap.run_batch_id, batch);
    QCOMPARE(gap.device_id, 37u);
    QCOMPARE(gap.missing_seq_from, 2ull);
    QCOMPARE(gap.missing_seq_to, 3ull);
    QCOMPARE(gap.dropped_count, 2u);
    FrameHeader header;
    header.run_batch_id = batch;
    header.channel_role = ChannelRole::Data;
    header.channel_gen = 1;
    header.msg_type = message.type;
    const auto bytes = encodeFrame(header, encodeTypedMessage(message));
    QVERIFY(!bytes.empty());
    QVERIFY(outbox.written(bytes.size()));
    QVERIFY(outbox.beginNext(104, message));
    QCOMPARE(std::get<TelemetryGapNoticePayload>(message.body).missing_seq_from, 4ull);
    QVERIFY(outbox.written(bytes.size()));

    sample.sample_seq = 5;
    outbox.record(sample);
    outbox.schedule(false, 105);
    QVERIFY(outbox.beginNext(105, message));
    QVERIFY(outbox.written(30));
    sample.sample_seq = 6;
    outbox.record(sample);
    outbox.schedule(false, 106);
    outbox.disconnected();
    outbox.schedule(true, 107);
    QVERIFY(outbox.beginNext(107, message));
    QCOMPARE(message.type, MsgType::BackfillBatch);
    const auto &history = std::get<BackfillBatchPayload>(message.body).samples;
    QCOMPARE(history.size(), 2u);
    QCOMPARE(history.front().sample_seq, 5ull);
    QCOMPARE(history.back().sample_seq, 6ull);

    TelemetryOutbox muted(batch);
    for (unsigned id = 1; id <= 3; ++id) {
        sample.device_id = id;
        muted.record(sample);
    }
    muted.schedule(false, 200);
    QVERIFY(muted.beginNext(201, message));
    QVERIFY(muted.written(5));
    muted.silence(2);
    QVERIFY(!muted.beginNext(202, message));
    QVERIFY(muted.written(frameBytes - 5));
    QVERIFY(muted.beginNext(203, message));
    QCOMPARE(std::get<TelemetryBatchPayload>(message.body).samples.front().device_id, 3u);
    QVERIFY(muted.written(frameBytes));
    QVERIFY(!muted.beginNext(204, message));
}

namespace {

FleetInitConfig hopper(unsigned id, unsigned mg, unsigned interval)
{
    auto config = singleConfig();
    config.devices.front().device_id = id;
    config.devices.front().initial_filament_mg = mg;
    config.devices.front().low_filament_threshold_mg = 0;
    config.process_sample_interval_ms = interval;
    return config;
}

const InsertJobCommandParams oneSecond {18, 1, 1, 100};

} // namespace

void SimulatorTests::insufficientFilament()
{
    const auto batch = newId();
    Fleet fleet(hopper(37, 1, 1000), batch);
    TelemetryOutbox queue(batch);
    fleet.command(request(1, CommandType::InsertJob, oneSecond), 0);
    fleet.advanceTo(1000, 1000, queue);
    const auto sample = fleet.snapshot().items.front().latest_sample;
    // 6034 mg/min，1 mg 只够 9 个完整毫秒。
    QCOMPARE(sample.progress_centi_pct, 90u);
    QCOMPARE(sample.current_layer, 0u);
    QCOMPARE(sample.remaining_time_s, 1u);
    QCOMPARE(sample.filament_consumed_delta_mg, 1u);
    QCOMPARE(sample.filament_remaining_mg, 0u);
    QCOMPARE(sample.device_state, DeviceState::Fault);
    QCOMPARE(sample.fault_mask, faultMask(FaultBit::FilamentRunout));
    QCOMPARE(sample.material_flow_mg_per_min, 0u);
    fleet.advanceTo(2000, 2000, queue);
    const auto stalled = fleet.snapshot().items.front().latest_sample;
    QCOMPARE(stalled.progress_centi_pct, sample.progress_centi_pct);
    QCOMPARE(stalled.job_id, oneSecond.job_id);
}

void SimulatorTests::fractionalShortfall()
{
    // 3314*354 + 3491*354 + 3668*292 = 58*60000 + 26。
    // 将前两步的余数 8970 截成整微克会漏掉这 26 个分子单位。
    const auto batch = newId();
    Fleet fleet(hopper(2, 58, 354), batch);
    TelemetryOutbox queue(batch);
    fleet.command(request(1, CommandType::InsertJob, oneSecond, 2), 0);
    fleet.advanceTo(1062, 1062, queue);
    const auto end = fleet.snapshot().items.front().latest_sample;
    QCOMPARE(end.progress_centi_pct, 9990u);
    QCOMPARE(end.remaining_time_s, 1u);
    QCOMPARE(end.filament_consumed_delta_mg, 18u);
    QCOMPARE(end.filament_remaining_mg, 0u);
    QCOMPARE(end.device_state, DeviceState::Fault);
}

void SimulatorTests::exactFinalStep()
{
    const auto batch = newId();
    Fleet fleet(hopper(33, 96, 1000), batch);
    TelemetryOutbox queue(batch);
    fleet.command(request(1, CommandType::InsertJob, oneSecond, 33), 0);
    fleet.advanceTo(1000, 1000, queue);
    const auto last = fleet.snapshot().items.front().latest_sample;
    QCOMPARE(last.filament_consumed_delta_mg, 96u);
    QCOMPARE(last.filament_remaining_mg, 0u);
    QCOMPARE(last.progress_centi_pct, 10000u);
    QCOMPARE(last.remaining_time_s, 0u);
    QCOMPARE(last.job_id, oneSecond.job_id);
    fleet.advanceTo(2000, 2000, queue);
    const auto next = fleet.snapshot().items.front().latest_sample;
    QCOMPARE(next.job_id, 0ull);
    QCOMPARE(next.progress_centi_pct, 0u);
    QCOMPARE(next.fault_mask, faultMask(FaultBit::FilamentRunout));

    // 最后一个周期只有 292 ms 属于任务，余下 62 ms 不能再扣料。
    Fleet partial(hopper(2, 100, 354), batch);
    TelemetryOutbox partialQueue(batch);
    partial.command(request(1, CommandType::InsertJob, oneSecond, 2), 0);
    partial.advanceTo(1062, 1062, partialQueue);
    const auto done = partial.snapshot().items.front().latest_sample;
    QCOMPARE(done.progress_centi_pct, 10000u);
    QCOMPARE(done.filament_remaining_mg, 42u);
}

void SimulatorTests::emptyHopperCannotClear()
{
    const auto batch = newId();
    Fleet fleet(hopper(37, 1, 1000), batch);
    TelemetryOutbox queue(batch);
    fleet.command(request(1, CommandType::InsertJob, longJob), 0);
    fleet.advanceTo(1000, 1000, queue);
    const auto empty = fleet.snapshot().items.front().latest_sample;
    const auto clear = request(2, CommandType::ClearFault, FaultCommandParams{FaultBit::FilamentRunout});
    const auto reply = fleet.command(clear, 1001);
    QCOMPARE(reply.exec_status, CommandExecStatus::RejectedInvalid);
    QCOMPARE(reply.evidence.device_state, DeviceState::Fault);
    QCOMPARE(reply.evidence.fault_mask, faultMask(FaultBit::FilamentRunout));
    QCOMPARE(reply.applied_device_version, empty.device_version);
    QCOMPARE(fleet.query({2, batch}).evidence, reply.evidence);
}

void SimulatorTests::orderedGap()
{
    const auto batch = newId();
    TelemetryOutbox queue(batch);
    TelemetrySample sample;
    sample.device_id = 37;
    sample.sample_seq = 1;
    queue.record(sample);
    queue.schedule(false, 10);
    for (unsigned seq = 2; seq <= 258; ++seq) {
        sample.sample_seq = seq;
        queue.record(sample);
    }
    queue.schedule(false, 20);
    TypedMessage msg;
    QVERIFY(queue.beginNext(20, msg));
    QCOMPARE(msg.type, MsgType::TelemetryBatch);
    QCOMPARE(std::get<TelemetryBatchPayload>(msg.body).samples.front().sample_seq, 1ull);
    QVERIFY(queue.written(queue.remainingBytes()));
    QVERIFY(queue.beginNext(20, msg));
    QCOMPARE(msg.type, MsgType::TelemetryGapNotice);
    const auto gap = std::get<TelemetryGapNoticePayload>(msg.body);
    QCOMPARE(gap.device_id, 37u);
    QCOMPARE(gap.missing_seq_from, 2ull);
    QCOMPARE(gap.missing_seq_to, 2ull);
    QVERIFY(queue.written(queue.remainingBytes()));
    QVERIFY(queue.beginNext(20, msg));
    QCOMPARE(msg.type, MsgType::TelemetryBatch);
    const auto &tail = std::get<TelemetryBatchPayload>(msg.body).samples;
    QCOMPARE(tail.front().sample_seq, 3ull);
    QCOMPARE(tail.back().sample_seq, 258ull);
    QVERIFY(queue.written(queue.remainingBytes()));
    QVERIFY(!queue.beginNext(20, msg));
}

void SimulatorTests::drainKeepsQueuedFrames()
{
    const auto bytes = kFrameHeaderBytes + kChunkBatchFixedBytes
        + kTelemetrySampleWireBytes + kFrameTrailerBytes;
    TelemetryOutbox queue(newId(), bytes * 2);
    TelemetrySample sample;
    sample.device_id = 37;
    for (unsigned seq = 1; seq <= 2; ++seq) {
        sample.sample_seq = seq;
        queue.record(sample);
        queue.schedule(false, seq);
    }
    TypedMessage msg;
    QVERIFY(queue.beginNext(3, msg));
    QCOMPARE(std::get<TelemetryBatchPayload>(msg.body).samples.front().sample_seq, 1ull);
    QVERIFY(queue.written(5));
    sample.sample_seq = 3;
    queue.record(sample);
    queue.schedule(false, 4, true);
    QVERIFY(!queue.empty());
    QVERIFY(queue.written(bytes - 5));
    for (unsigned seq = 2; seq <= 3; ++seq) {
        queue.schedule(false, 4, true);
        QVERIFY(queue.beginNext(4, msg));
        QCOMPARE(msg.type, MsgType::TelemetryBatch);
        QCOMPARE(std::get<TelemetryBatchPayload>(msg.body).samples.front().sample_seq, seq);
        QVERIFY(queue.written(bytes));
    }
    QVERIFY(queue.empty());
}

} // namespace fdm::simulator

QTEST_GUILESS_MAIN(fdm::simulator::SimulatorTests)

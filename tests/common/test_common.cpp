#include <QtTest>

#include "codec.h"
#include "config_loader.h"
#include "contract_state.h"
#include "crc32.h"
#include "filament.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>
#include <limits>

using namespace fdm::common;

namespace {

std::vector<std::uint8_t> spanBytes(const QByteArray &bytes)
{
    std::vector<std::uint8_t> result;
    result.reserve(bytes.size());
    for (const char byte : bytes) {
        result.push_back(static_cast<std::uint8_t>(
            static_cast<unsigned char>(byte)));
    }
    return result;
}

std::vector<std::uint8_t> readHexFixture()
{
    QFile file(QStringLiteral(FDM_TEST_SOURCE_DIR "/../fixtures/raw/golden_frame.hex"));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    std::vector<std::uint8_t> result;
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        const int comment = line.indexOf('#');
        if (comment >= 0) {
            line = line.left(comment).trimmed();
        }
        for (const QByteArray &part : line.simplified().split(' ')) {
            bool ok = false;
            const int value = part.toInt(&ok, 16);
            if (!ok || value < 0 || value > 0xff) {
                return {};
            }
            result.push_back(static_cast<std::uint8_t>(value));
        }
    }
    return result;
}

Frame makeFrame(ChannelRole role, MsgType type, std::uint64_t sequence,
                std::vector<std::uint8_t> payload = {})
{
    Frame frame;
    frame.header.channel_role = role;
    frame.header.msg_type = type;
    frame.header.channel_gen = 1;
    frame.header.channel_seq = sequence;
    frame.header.run_batch_id[0] = 9;
    frame.payload = std::move(payload);
    return frame;
}

std::vector<std::uint8_t> makeInvalidLengthCandidate()
{
    FrameHeader header;
    header.channel_role = ChannelRole::Data;
    header.msg_type = MsgType::TelemetryBatch;
    header.payload_len = kMaxDataFrameBytes;
    std::vector<std::uint8_t> bytes;
    bytes.insert(bytes.end(), kFrameMagic.begin(), kFrameMagic.end());
    bytes.push_back(header.proto_major);
    bytes.push_back(header.proto_minor);
    bytes.push_back(static_cast<std::uint8_t>(header.channel_role));
    bytes.push_back(static_cast<std::uint8_t>(header.msg_type));
    appendLe16(&bytes, 0);
    appendLe16(&bytes, 0);
    bytes.insert(bytes.end(), header.run_batch_id.begin(), header.run_batch_id.end());
    appendLe32(&bytes, 1);
    appendLe32(&bytes, header.payload_len);
    appendLe64(&bytes, 1);
    return bytes;
}

} // namespace

class CommonContractTests final : public QObject {
    Q_OBJECT

private slots:
    void crcAndGoldenFrame();
    void messageRoundTrips();
    void typedPayloadRoundTrips();
    void evidenceWireRules();
    void queryResponseEvidenceIds();
    void payloadBudgets();
    void frameRulesAndLimits();
    void streamRecovery();
    void fieldRangesAndFilament();
    void filamentCheckedSteps();
    void reassemblyGenerations();
    void reassemblyLimits();
    void commandEvidenceHistory();
    void contractStateMachines();
    void configValidation();
};

void CommonContractTests::crcAndGoldenFrame()
{
    const QByteArray known("123456789");
    const std::vector<std::uint8_t> knownBytes = spanBytes(known);
    QCOMPARE(crc32(knownBytes), 0xcbf43926u);

    const std::vector<std::uint8_t> fixture = readHexFixture();
    QCOMPARE(fixture.size(), std::size_t(179));
    Frame frame;
    std::size_t consumed = 0;
    QCOMPARE(decodeFrame(fixture, &frame, &consumed), DecodeError::None);
    QCOMPARE(consumed, fixture.size());
    QCOMPARE(frame.header.proto_major, kProtocolMajor);
    QCOMPARE(frame.header.channel_role, ChannelRole::Data);
    QCOMPARE(frame.header.msg_type, MsgType::TelemetryBatch);
    QCOMPARE(frame.header.channel_gen, 2u);
    QCOMPARE(frame.header.channel_seq, std::uint64_t(7));
    QCOMPARE(frame.header.payload_len, 131u);
    TypedMessage decoded;
    QVERIFY(decodeTypedMessage(frame.header.msg_type, frame.payload, &decoded));
    const auto *telemetry = std::get_if<TelemetryBatchPayload>(&decoded.body);
    QVERIFY(telemetry != nullptr);
    QCOMPARE(telemetry->samples.size(), std::size_t(1));
    QCOMPARE(telemetry->samples.front().process_time_ms,
             std::uint64_t(0x0102030405060709ull));
    QCOMPARE(telemetry->samples.front().job_id,
             std::uint64_t(0x1122334455667788ull));
    QCOMPARE(telemetry->samples.front().fan_speed_centi_pct,
             std::uint16_t(10000));
    QCOMPARE(telemetry->samples.front().fault_mask, kValidFaultMask);
    QCOMPARE(encodeTypedMessage(decoded), frame.payload);
    QCOMPARE(encodeFrame(frame), fixture);
}

void CommonContractTests::messageRoundTrips()
{
    const std::array<MsgType, 13> types = {
        MsgType::HelloReq, MsgType::HelloAck, MsgType::ErrorNack,
        MsgType::HeartbeatBatch, MsgType::CmdRequest, MsgType::CmdAck,
        MsgType::CmdQueryReq, MsgType::CmdQueryResp, MsgType::ShutdownNotice,
        MsgType::FreshSnapshot, MsgType::TelemetryBatch,
        MsgType::TelemetryGapNotice, MsgType::BackfillBatch
    };
    for (const MsgType type : types) {
        Message original;
        original.type = type;
        original.payload = {1, 2, 3, static_cast<std::uint8_t>(type)};
        const std::vector<std::uint8_t> bytes = encodeMessage(original);
        Message decoded;
        QVERIFY(decodeMessage(bytes, &decoded));
        QCOMPARE(decoded.type, original.type);
        QCOMPARE(decoded.payload, original.payload);
    }
}

void CommonContractTests::typedPayloadRoundTrips()
{
    HelloReqPayload helloReq;
    helloReq.requested_gen = 3;
    helloReq.pid_clue = 123;
    helloReq.instance_token[15] = 8;
    HelloAckPayload helloAck;
    helloAck.confirmed_gen = 4;
    helloAck.start_time_hint_utc_ms = 0x100000007ull;
    ErrorNackPayload nack;
    nack.error_code = ErrorCode::BadCrc;
    nack.rejected_type = MsgType::CmdRequest;
    HeartbeatBatchPayload heartbeat;
    heartbeat.items.push_back({1, DeviceState::Printing, 2, 8, 0, true});
    heartbeat.process_time_ms = 0x100000001ull;
    CmdRequestPayload request;
    request.cmd_id = 9;
    request.cmd_type = CommandType::InsertTask;
    request.params = {4, 5};
    request.param_digest[31] = 7;
    CmdAckPayload ack;
    ack.cmd_id = 9;
    ack.exec_status = CommandExecStatus::Executed;
    ack.evidence.cmd_id = 9;
    ack.evidence.exec_status = ack.exec_status;
    ack.applied_device_version = 3;
    ack.applied_global_control_version = 11;
    ack.evidence.applied_device_version = ack.applied_device_version;
    ack.evidence.applied_global_control_version = ack.applied_global_control_version;
    ack.evidence.state_summary = "inserted";
    CmdQueryReqPayload queryRequest;
    queryRequest.cmd_id = 9;
    queryRequest.run_batch_id[1] = 5;
    CmdQueryRespPayload queryResponse;
    queryResponse.cmd_id = 9;
    queryResponse.query_status = CmdQueryStatus::Found;
    queryResponse.evidence = ack.evidence;
    ShutdownNoticePayload shutdown;
    shutdown.reason = ShutdownReason::Restart;
    shutdown.shutdown_utc_ms = 0x100000008ull;
    TelemetrySample sample;
    sample.device_id = 1;
    sample.process_time_ms = 0x100000002ull;
    sample.job_id = 42;
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    sample.device_state = DeviceState::Printing;
    sample.fault_mask = faultMask(FaultBit::HeaterFailure)
        | faultMask(FaultBit::MotorStall);
    sample.fan_speed_centi_pct = 10000;
    FreshSnapshotPayload snapshot;
    snapshot.chunk.chunk_count = 1;
    FreshSnapshotItem snapshotItem;
    snapshotItem.heartbeat = heartbeat.items.front();
    snapshotItem.latest_sample = sample;
    snapshotItem.live_start_seq = 12;
    snapshot.items.push_back(snapshotItem);
    FreshSnapshotPayload mismatchedSnapshot = snapshot;
    mismatchedSnapshot.items.front().heartbeat.device_id = 2;
    QVERIFY(encodeTypedMessage(
                {MsgType::FreshSnapshot, mismatchedSnapshot})
            .empty());
    TelemetryBatchPayload telemetry;
    telemetry.chunk.chunk_count = 1;
    telemetry.samples.push_back(sample);
    TelemetryGapNoticePayload gap;
    gap.run_batch_id[0] = 7;
    gap.device_id = 1;
    gap.missing_seq_from = 6;
    gap.missing_seq_to = 8;
    gap.dropped_count = 3;
    BackfillBatchPayload backfill;
    backfill.chunk.chunk_count = 1;
    backfill.samples.push_back(sample);
    backfill.samples.front().sample_seq = 6;

    const std::vector<TypedMessage> messages = {
        {MsgType::HelloReq, helloReq},
        {MsgType::HelloAck, helloAck},
        {MsgType::ErrorNack, nack},
        {MsgType::HeartbeatBatch, heartbeat},
        {MsgType::CmdRequest, request},
        {MsgType::CmdAck, ack},
        {MsgType::CmdQueryReq, queryRequest},
        {MsgType::CmdQueryResp, queryResponse},
        {MsgType::ShutdownNotice, shutdown},
        {MsgType::FreshSnapshot, snapshot},
        {MsgType::TelemetryBatch, telemetry},
        {MsgType::TelemetryGapNotice, gap},
        {MsgType::BackfillBatch, backfill}
    };
    for (const TypedMessage &original : messages) {
        const std::vector<std::uint8_t> bytes = encodeTypedMessage(original);
        QVERIFY(!bytes.empty());
        TypedMessage decoded;
        QVERIFY(decodeTypedMessage(original.type, bytes, &decoded));
        QCOMPARE(decoded.type, original.type);
        QCOMPARE(decoded.body.index(), original.body.index());
        QCOMPARE(encodeTypedMessage(decoded), bytes);
        const auto &body = decoded.body;
        switch (original.type) {
        case MsgType::HelloReq: {
            const auto &req = std::get<HelloReqPayload>(body);
            QCOMPARE(req.requested_gen, helloReq.requested_gen);
            QCOMPARE(req.pid_clue, helloReq.pid_clue);
            QCOMPARE(req.instance_token, helloReq.instance_token);
            break;
        }
        case MsgType::HelloAck: {
            const auto &reply = std::get<HelloAckPayload>(body);
            QCOMPARE(reply.confirmed_gen, helloAck.confirmed_gen);
            QCOMPARE(reply.start_time_hint_utc_ms, helloAck.start_time_hint_utc_ms);
            break;
        }
        case MsgType::ErrorNack: {
            const auto &error = std::get<ErrorNackPayload>(body);
            QCOMPARE(error.error_code, nack.error_code);
            QCOMPARE(error.rejected_type, nack.rejected_type);
            break;
        }
        case MsgType::HeartbeatBatch: {
            const auto &batch = std::get<HeartbeatBatchPayload>(body);
            QCOMPARE(batch.process_time_ms, heartbeat.process_time_ms);
            QCOMPARE(batch.items.size(), heartbeat.items.size());
            QCOMPARE(batch.items[0].last_sample_seq, heartbeat.items[0].last_sample_seq);
            break;
        }
        case MsgType::CmdRequest: {
            const auto &cmd = std::get<CmdRequestPayload>(body);
            QCOMPARE(cmd.cmd_id, request.cmd_id);
            QCOMPARE(cmd.cmd_type, request.cmd_type);
            QCOMPARE(cmd.params, request.params);
            QCOMPARE(cmd.param_digest, request.param_digest);
            break;
        }
        case MsgType::CmdAck: {
            const auto &reply = std::get<CmdAckPayload>(body);
            QCOMPARE(reply.cmd_id, ack.cmd_id);
            QCOMPARE(reply.exec_status, ack.exec_status);
            QCOMPARE(reply.evidence.exec_status, ack.exec_status);
            QCOMPARE(reply.evidence.applied_device_version, ack.applied_device_version);
            break;
        }
        case MsgType::CmdQueryReq: {
            const auto &query = std::get<CmdQueryReqPayload>(body);
            QCOMPARE(query.cmd_id, queryRequest.cmd_id);
            QCOMPARE(query.run_batch_id, queryRequest.run_batch_id);
            break;
        }
        case MsgType::CmdQueryResp: {
            const auto &reply = std::get<CmdQueryRespPayload>(body);
            QCOMPARE(reply.query_status, queryResponse.query_status);
            QCOMPARE(reply.evidence.exec_status, ack.exec_status);
            QCOMPARE(reply.evidence.applied_global_control_version,
                     ack.applied_global_control_version);
            QCOMPARE(reply.evidence.state_summary, ack.evidence.state_summary);
            break;
        }
        case MsgType::ShutdownNotice: {
            const auto &notice = std::get<ShutdownNoticePayload>(body);
            QCOMPARE(notice.reason, shutdown.reason);
            QCOMPARE(notice.shutdown_utc_ms, shutdown.shutdown_utc_ms);
            break;
        }
        case MsgType::FreshSnapshot: {
            const auto &items = std::get<FreshSnapshotPayload>(body).items;
            QCOMPARE(items.size(), snapshot.items.size());
            QCOMPARE(items[0].live_start_seq, snapshotItem.live_start_seq);
            QCOMPARE(items[0].latest_sample.job_id, sample.job_id);
            break;
        }
        case MsgType::TelemetryBatch: {
            const auto &samples = std::get<TelemetryBatchPayload>(body).samples;
            QCOMPARE(samples.size(), telemetry.samples.size());
            QCOMPARE(samples[0].process_time_ms, sample.process_time_ms);
            QCOMPARE(samples[0].fan_speed_centi_pct, sample.fan_speed_centi_pct);
            break;
        }
        case MsgType::TelemetryGapNotice: {
            const auto &notice = std::get<TelemetryGapNoticePayload>(body);
            QCOMPARE(notice.run_batch_id, gap.run_batch_id);
            QCOMPARE(notice.missing_seq_from, gap.missing_seq_from);
            QCOMPARE(notice.missing_seq_to, gap.missing_seq_to);
            QCOMPARE(notice.dropped_count, gap.dropped_count);
            break;
        }
        case MsgType::BackfillBatch: {
            const auto &samples = std::get<BackfillBatchPayload>(body).samples;
            QCOMPARE(samples.size(), backfill.samples.size());
            QCOMPARE(samples[0].sample_seq, backfill.samples[0].sample_seq);
            QCOMPARE(samples[0].fault_mask, sample.fault_mask);
            break;
        }
        }
        const std::span<const std::uint8_t> truncated(bytes.data(), bytes.size() - 1);
        QVERIFY(!decodeTypedMessage(original.type, truncated, &decoded));
    }
}

void CommonContractTests::evidenceWireRules()
{
    CmdAckPayload ack;
    ack.cmd_id = 7;
    ack.exec_status = CommandExecStatus::RejectedConflict;
    ack.evidence.cmd_id = ack.cmd_id;
    ack.evidence.exec_status = ack.exec_status;
    ack.evidence.fault_mask = 0x3fu;
    ack.evidence.state_summary.assign(kMaxStateSummaryBytes, 'x');
    CmdQueryRespPayload response;
    response.cmd_id = ack.cmd_id;
    response.query_status = CmdQueryStatus::Found;
    response.evidence = ack.evidence;

    // Both prefixes are 17 bytes. Evidence starts with u64 ID + u8 status,
    // then time, two versions, device state, u32 mask and u16 text length.
    constexpr std::size_t statusOffset = 17 + 8;
    constexpr std::size_t maskOffset = statusOffset + 1 + 8 + 4 + 4 + 1;
    constexpr std::size_t lengthOffset = maskOffset + 4;
    for (const MsgType type : {MsgType::CmdAck, MsgType::CmdQueryResp}) {
        const TypedMessage message = type == MsgType::CmdAck
            ? TypedMessage{type, ack} : TypedMessage{type, response};
        const auto bytes = encodeTypedMessage(message);
        QCOMPARE(bytes.size(), lengthOffset + 2 + kMaxStateSummaryBytes);
        QCOMPARE(bytes[maskOffset], 0x3fu);
        TypedMessage decoded;
        QVERIFY(decodeTypedMessage(type, bytes, &decoded));
        const auto &evidence = type == MsgType::CmdAck
            ? std::get<CmdAckPayload>(decoded.body).evidence
            : std::get<CmdQueryRespPayload>(decoded.body).evidence;
        QCOMPARE(evidence.exec_status, ack.exec_status);
        QCOMPARE(evidence.fault_mask, 0x3fu);
        QCOMPARE(evidence.state_summary, ack.evidence.state_summary);
        auto invalid = bytes;
        invalid[maskOffset] = 1u << 6;
        QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        invalid = bytes;
        invalid[statusOffset] = 0xff;
        QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        invalid = bytes;
        ++invalid[lengthOffset]; // 1024 -> 1025, with all text bytes present.
        invalid.push_back('x');
        QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        if (type == MsgType::CmdAck) {
            invalid = bytes;
            ++invalid[0];
            QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
            invalid = bytes;
            invalid[8] = static_cast<std::uint8_t>(CommandExecStatus::Executed);
            QVERIFY(!decodeTypedMessage(type, invalid, &decoded));
        }
    }

    CmdAckPayload mismatch = ack;
    ++mismatch.cmd_id;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
    mismatch = ack;
    mismatch.exec_status = CommandExecStatus::Executed;
    QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
    auto badMask = ack.evidence;
    badMask.fault_mask = 1u << 6;
    auto tooLong = ack.evidence;
    tooLong.state_summary.push_back('x');
    auto badStatus = ack.evidence;
    badStatus.exec_status = static_cast<CommandExecStatus>(0xff);
    for (const auto &invalid : {badMask, tooLong, badStatus}) {
        QVERIFY(!validateCommandEvidence(invalid).ok);
        mismatch.evidence = invalid;
        mismatch.exec_status = invalid.exec_status;
        response.evidence = invalid;
        QVERIFY(encodeTypedMessage({MsgType::CmdAck, mismatch}).empty());
        QVERIFY(encodeTypedMessage({MsgType::CmdQueryResp, response}).empty());
    }
}

void CommonContractTests::queryResponseEvidenceIds()
{
    constexpr MsgType type = MsgType::CmdQueryResp;
    CmdQueryRespPayload found;
    found.cmd_id = 10;
    found.query_status = CmdQueryStatus::Found;
    found.evidence.cmd_id = 10;
    auto bytes = encodeTypedMessage({type, found});
    TypedMessage decoded;
    QVERIFY(decodeTypedMessage(type, bytes, &decoded));
    const auto &reply = std::get<CmdQueryRespPayload>(decoded.body);
    QCOMPARE(reply.query_status, CmdQueryStatus::Found);
    QCOMPARE(reply.cmd_id, std::uint64_t(10));
    QCOMPARE(reply.evidence.cmd_id, reply.cmd_id);

    found.evidence.cmd_id = 12;
    QVERIFY(encodeTypedMessage({type, found}).empty());
    // Skip cmd_id (8), query_status (1), oldest_retained_cmd_id (8).
    constexpr std::size_t evidenceIdOffset = 8 + 1 + 8;
    QVERIFY(bytes.size() >= evidenceIdOffset + 8);
    QCOMPARE(bytes[evidenceIdOffset], 10u);
    bytes[evidenceIdOffset] = 12;
    QVERIFY(!decodeTypedMessage(type, bytes, &decoded));

    for (const auto status : {CmdQueryStatus::NotFoundInBatch,
                              CmdQueryStatus::EvidenceExpired}) {
        CmdQueryRespPayload empty;
        empty.cmd_id = 10;
        empty.query_status = status;
        empty.oldest_retained_cmd_id = status == CmdQueryStatus::EvidenceExpired ? 11 : 0;
        const auto encoded = encodeTypedMessage({type, empty});
        QVERIFY(decodeTypedMessage(type, encoded, &decoded));
        const auto &result = std::get<CmdQueryRespPayload>(decoded.body);
        QCOMPARE(result.query_status, status);
        QCOMPARE(result.cmd_id, empty.cmd_id);
        QCOMPARE(result.oldest_retained_cmd_id, empty.oldest_retained_cmd_id);
        QCOMPARE(result.evidence.cmd_id, std::uint64_t(0));
    }
}

void CommonContractTests::payloadBudgets()
{
    const std::array<std::uint8_t, 8> bytes {};
    std::uint16_t value16 = 0;
    std::uint32_t value32 = 0;
    std::uint64_t value64 = 0;
    QVERIFY(!readLe16(bytes, SIZE_MAX, &value16));
    QVERIFY(!readLe32(bytes, SIZE_MAX, &value32));
    QVERIFY(!readLe64(bytes, SIZE_MAX, &value64));
    QVERIFY(!readLe16(bytes, 7, &value16));
    QVERIFY(!readLe32(bytes, 5, &value32));
    QVERIFY(!readLe64(bytes, 1, &value64));
    TypedMessage unknown;
    QVERIFY(!decodeTypedMessage(static_cast<MsgType>(0xff), {}, &unknown));

    for (const auto role : {ChannelRole::Ctrl, ChannelRole::Data}) {
        Frame frame = makeFrame(role, MsgType::HelloReq, 1);
        frame.payload.resize(maxFrameBytes(role) - 48);
        QCOMPARE(encodeFrame(frame).size(), std::size_t(maxFrameBytes(role)));
        frame.payload.push_back(0);
        QVERIFY(encodeFrame(frame).empty());
    }

    // Independent wire-width arithmetic, including per-message fixed fields.
    constexpr std::size_t ctrl = kMaxCtrlFrameBytes - 48;
    constexpr std::size_t data = kMaxDataFrameBytes - 48;
    HeartbeatBatchPayload heartbeats;
    heartbeats.items.resize((ctrl - 36) / 22);
    QCOMPARE(encodeTypedMessage({MsgType::HeartbeatBatch, heartbeats}).size(),
             36 + 22 * heartbeats.items.size());
    heartbeats.items.emplace_back();
    QVERIFY(encodeTypedMessage({MsgType::HeartbeatBatch, heartbeats}).empty());
    CmdRequestPayload request;
    request.cmd_id = 1;
    request.params.resize(ctrl - 50);
    QCOMPARE(encodeTypedMessage({MsgType::CmdRequest, request}).size(), ctrl);
    request.params.push_back(0);
    QVERIFY(encodeTypedMessage({MsgType::CmdRequest, request}).empty());

    FreshSnapshotItem item;
    item.heartbeat.device_id = 1;
    item.latest_sample.device_id = 1;
    FreshSnapshotPayload snapshot;
    snapshot.chunk.chunk_count = 1;
    snapshot.items.assign((data - 28) / 133, item);
    QCOMPARE(encodeTypedMessage({MsgType::FreshSnapshot, snapshot}).size(),
             28 + 133 * snapshot.items.size());
    snapshot.items.push_back(item);
    QVERIFY(encodeTypedMessage({MsgType::FreshSnapshot, snapshot}).empty());
    TelemetryBatchPayload live;
    live.chunk.chunk_count = 1;
    live.samples.assign((data - 28) / 103, item.latest_sample);
    BackfillBatchPayload backfill {live.chunk, live.samples};
    const auto expected = 28 + 103 * live.samples.size();
    QCOMPARE(encodeTypedMessage({MsgType::TelemetryBatch, live}).size(), expected);
    QCOMPARE(encodeTypedMessage({MsgType::BackfillBatch, backfill}).size(), expected);
    live.samples.push_back(item.latest_sample);
    backfill.samples.push_back(item.latest_sample);
    QVERIFY(encodeTypedMessage({MsgType::TelemetryBatch, live}).empty());
    QVERIFY(encodeTypedMessage({MsgType::BackfillBatch, backfill}).empty());
}

void CommonContractTests::frameRulesAndLimits()
{
    const Frame valid = makeFrame(
        ChannelRole::Ctrl, MsgType::CmdRequest, 4, {0xaa, 0xbb});
    const std::vector<std::uint8_t> bytes = encodeFrame(valid);
    QVERIFY(!bytes.empty());
    Frame decoded;
    std::size_t consumed = 0;
    QCOMPARE(decodeFrame(bytes, &decoded, &consumed), DecodeError::None);
    QCOMPARE(decoded.payload, valid.payload);

    Frame unknownLow = valid;
    unknownLow.header.flags = 0x0004;
    QVERIFY(encodeFrame(unknownLow).empty());

    Frame optionalHigh = valid;
    optionalHigh.header.flags = 0x8000;
    QVERIFY(!encodeFrame(optionalHigh).empty());

    Frame wrongRole = makeFrame(
        ChannelRole::Data, MsgType::CmdRequest, 5, {});
    QVERIFY(encodeFrame(wrongRole).empty());
    QVERIFY(shouldEmitErrorNack(MsgType::CmdRequest, DecodeError::BadCrc));
    QVERIFY(!shouldEmitErrorNack(MsgType::ErrorNack, DecodeError::BadCrc));
    QVERIFY(!shouldEmitErrorNack(MsgType::CmdRequest,
                                 DecodeError::NeedMoreData));

    std::vector<std::uint8_t> badLength = makeInvalidLengthCandidate();
    QCOMPARE(decodeFrame(badLength, &decoded, &consumed), DecodeError::BadLength);
    QCOMPARE(consumed, std::size_t(1));

    std::vector<std::uint8_t> badVersion = bytes;
    badVersion[4] = 2;
    QCOMPARE(decodeFrame(badVersion, &decoded, &consumed), DecodeError::BadVersion);
    QCOMPARE(consumed, bytes.size());

    std::vector<std::uint8_t> badReserved = bytes;
    badReserved[10] = 1;
    QCOMPARE(decodeFrame(badReserved, &decoded, &consumed),
             DecodeError::InvalidFlagsOrReserved);
    QCOMPARE(consumed, bytes.size());

    std::vector<std::uint8_t> invalidRole = bytes;
    invalidRole[6] = 3;
    QCOMPARE(decodeFrame(invalidRole, &decoded, &consumed),
             DecodeError::ChannelRoleMismatch);
    QCOMPARE(consumed, bytes.size());
    QCOMPARE(maxFrameBytes(static_cast<ChannelRole>(3)), 0u);

    std::vector<std::uint8_t> unknownMessage = bytes;
    unknownMessage[7] = 0xff;
    QCOMPARE(decodeFrame(unknownMessage, &decoded, &consumed),
             DecodeError::UnsupportedMessage);
    QCOMPARE(consumed, bytes.size());

    QCOMPARE(computeMaxSamplesPerFrame(32, 100), std::size_t(2620));
    QVERIFY(computeMaxSamplesPerFrame(0, 0) == 0);
}

void CommonContractTests::streamRecovery()
{
    const std::vector<std::uint8_t> first =
        encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::HeartbeatBatch, 1));
    const std::vector<std::uint8_t> second =
        encodeFrame(makeFrame(ChannelRole::Ctrl, MsgType::CmdAck, 2));
    const std::vector<std::uint8_t> third =
        encodeFrame(makeFrame(ChannelRole::Data, MsgType::TelemetryBatch, 3));
    std::vector<std::uint8_t> three = first;
    three.insert(three.end(), second.begin(), second.end());
    three.insert(three.end(), third.begin(), third.end());
    FrameDecoder decoder;
    QCOMPARE(decoder.push(three).size(), std::size_t(3));

    decoder.reset();
    std::vector<Frame> oneByteFrames;
    for (const std::uint8_t byte : three) {
        const std::vector<std::uint8_t> part = {byte};
        const std::vector<Frame> frames = decoder.push(part);
        oneByteFrames.insert(oneByteFrames.end(), frames.begin(), frames.end());
    }
    QCOMPARE(oneByteFrames.size(), std::size_t(3));

    decoder.reset();
    std::vector<std::uint8_t> badMagic = {0x00, 0x99};
    badMagic.insert(badMagic.end(), first.begin(), first.end());
    QCOMPARE(decoder.push(badMagic).size(), std::size_t(1));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadMagic;
                        }));

    decoder.reset();
    std::vector<std::uint8_t> badCrc = first;
    badCrc[20] ^= 0x55;
    badCrc.insert(badCrc.end(), second.begin(), second.end());
    const std::vector<Frame> recovered = decoder.push(badCrc);
    QCOMPARE(recovered.size(), std::size_t(1));
    QCOMPARE(recovered.front().header.channel_seq, std::uint64_t(2));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadCrc;
                        }));

    decoder.reset();
    std::vector<std::uint8_t> badSemantic = first;
    badSemantic[4] = 2;
    badSemantic.insert(badSemantic.end(), second.begin(), second.end());
    const std::vector<Frame> afterSemanticError = decoder.push(badSemantic);
    QCOMPARE(afterSemanticError.size(), std::size_t(1));
    QCOMPARE(afterSemanticError.front().header.channel_seq, std::uint64_t(2));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadVersion;
                        }));

    decoder.reset();
    Frame overlapSource = makeFrame(ChannelRole::Data,
                                    MsgType::TelemetryBatch, 3);
    overlapSource.header.run_batch_id[12] = 0xff;
    overlapSource.header.run_batch_id[13] = 0xff;
    overlapSource.header.run_batch_id[14] = 0xff;
    overlapSource.header.run_batch_id[15] = 0xff;
    const std::vector<std::uint8_t> overlapFrame = encodeFrame(overlapSource);
    std::vector<std::uint8_t> badLength = makeInvalidLengthCandidate();
    badLength.resize(8);
    badLength.insert(badLength.end(), overlapFrame.begin(), overlapFrame.end());
    const std::vector<Frame> afterBadLength = decoder.push(badLength);
    QCOMPARE(afterBadLength.size(), std::size_t(1));
    QCOMPARE(afterBadLength.front().header.channel_seq, std::uint64_t(3));
    QVERIFY(std::any_of(decoder.issues().begin(), decoder.issues().end(),
                        [](const DecodeIssue &issue) {
                            return issue.error == DecodeError::BadLength;
                        }));
}

void CommonContractTests::fieldRangesAndFilament()
{
    FieldStateSet fields;
    fields.set(TelemetryFieldIndex::HotendTemperature, FieldStatus::Missing);
    fields.set(TelemetryFieldIndex::Progress, FieldStatus::Valid);
    fields.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
    fields.set(TelemetryFieldIndex::DeviceState, FieldStatus::Valid);
    fields.set(TelemetryFieldIndex::FaultMask, FieldStatus::Valid);
    QCOMPARE(fields.get(TelemetryFieldIndex::HotendTemperature),
             FieldStatus::Missing);
    QCOMPARE(fields.get(TelemetryFieldIndex::Progress), FieldStatus::Valid);
    QCOMPARE(fields.get(TelemetryFieldIndex::JobId), FieldStatus::NotApplicable);
    QCOMPARE(static_cast<unsigned>(TelemetryFieldIndex::Count), 15u);
    for (std::uint8_t raw = 0;
         raw < static_cast<std::uint8_t>(TelemetryFieldIndex::Count); ++raw) {
        const TelemetryFieldIndex index = static_cast<TelemetryFieldIndex>(raw);
        const FieldStatus status = static_cast<FieldStatus>(raw % 4);
        fields.set(index, status);
        QCOMPARE(fields.get(index), status);
    }

    TelemetrySample sample;
    sample.device_id = 1;
    sample.hotend_temperature_centi_c = 10000;
    sample.material_flow_mg_per_min = 100000;
    sample.fault_mask = kValidFaultMask;
    sample.fan_speed_centi_pct = 0;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.fan_speed_centi_pct = 10000;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.fan_speed_centi_pct = 10001;
    QVERIFY(!validateTelemetrySample(sample).ok);
    sample.fan_speed_centi_pct = 0;
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Valid);
    sample.job_id = 99;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.job_id = 100;
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.job_id = 0;
    QVERIFY(!validateTelemetrySample(sample).ok);
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::Missing);
    QVERIFY(validateTelemetrySample(sample).ok);
    sample.field_states.set(TelemetryFieldIndex::JobId, FieldStatus::NotApplicable);
    sample.fault_mask = kValidFaultMask | (1u << 6);
    QVERIFY(!validateTelemetrySample(sample).ok);
    sample.fault_mask = kValidFaultMask;
    sample.material_flow_mg_per_min = 100001;
    QVERIFY(!validateTelemetrySample(sample).ok);

    const std::uint32_t allRequiredFaults =
        faultMask(FaultBit::HotendOverTemperature)
        | faultMask(FaultBit::BedOverTemperature)
        | faultMask(FaultBit::NozzleClog)
        | faultMask(FaultBit::FilamentRunout)
        | faultMask(FaultBit::HeaterFailure)
        | faultMask(FaultBit::MotorStall);
    QCOMPARE(allRequiredFaults, kValidFaultMask);

    HeartbeatBatchPayload invalidHeartbeat;
    invalidHeartbeat.items.push_back({1, DeviceState::Fault, 1, 1,
                                      1u << 6, true});
    QVERIFY(encodeTypedMessage(
                {MsgType::HeartbeatBatch, invalidHeartbeat})
            .empty());

    FilamentDeductionAccumulator accumulator;
    BatchId batch {};
    std::uint64_t emitted = 0;
    for (int step = 0; step < 120; ++step) {
        emitted += accumulator.addSample(batch, 5000, 500);
    }
    QCOMPARE(emitted, std::uint64_t(5000));
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(5000));
    BatchId nextBatch {};
    nextBatch[0] = 1;
    QCOMPARE(accumulator.addSample(nextBatch, 5000, 500), 41u);
}

void CommonContractTests::filamentCheckedSteps()
{
    FilamentDeductionAccumulator accumulator;
    const BatchId batch {1};
    const BatchId other {2};
    const auto first = accumulator.addSampleChecked(batch, 5000, 500);
    QVERIFY(first.ok);
    QCOMPARE(first.emitted_mg, 41u);
    const auto badFlow = accumulator.addSampleChecked(other, 100001, 500);
    const auto badTime = accumulator.addSampleChecked(other, 5000, 3000000000u);
    QVERIFY(!badFlow.ok && !badTime.ok);
    QCOMPARE(badFlow.emitted_mg, 0u);
    QCOMPARE(badTime.emitted_mg, 0u);
    QVERIFY(!accumulator.addSampleChecked(batch, 1, 3600001).ok);
    QCOMPARE(accumulator.addSample(other, UINT32_MAX, UINT32_MAX), 0u);
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(41));
    QCOMPARE(accumulator.fractionalMicroMg(), std::uint64_t(666));

    // The exact 40000/60000 mg residue must survive every rejected step.
    const auto below = accumulator.addSampleChecked(batch, 1, 19999);
    QVERIFY(below.ok);
    QCOMPARE(below.emitted_mg, 0u);
    QCOMPARE(accumulator.addSample(batch, 1, 1), 1u);
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(42));
    // Step 716 takes the same batch's cumulative total past UINT32_MAX.
    for (int step = 1; step <= 716; ++step) {
        const auto upper = accumulator.addSampleChecked(other, 100000, 3600000);
        QVERIFY(upper.ok);
        QCOMPARE(upper.emitted_mg, 6000000u);
        QCOMPARE(accumulator.totalEmittedMg(), step * 6000000ull);
    }
    QCOMPARE(accumulator.totalEmittedMg(), 4296000000ull);
    QCOMPARE(accumulator.fractionalMicroMg(), std::uint64_t(0));
    const auto next = accumulator.addSampleChecked(BatchId{3}, 5000, 500);
    QVERIFY(next.ok);
    QCOMPARE(next.emitted_mg, 41u);
    QCOMPARE(accumulator.totalEmittedMg(), std::uint64_t(41));
    QCOMPARE(accumulator.fractionalMicroMg(), std::uint64_t(666));
}

void CommonContractTests::reassemblyGenerations()
{
    ChunkReassembler reassembler;
    ChunkHeader chunk;
    chunk.batch_id[0] = 4;
    chunk.chunk_count = 2;
    chunk.chunk_index = 1;
    const std::vector<std::uint8_t> chunkOne = {3, 4};
    const std::vector<std::uint8_t> chunkZero = {1, 2};
    ChunkResult result = reassembler.accept(
        MsgType::FreshSnapshot, chunk, 1, chunkOne);
    QVERIFY(result.accepted);
    QVERIFY(!result.complete);
    QVERIFY(reassembler.accept(MsgType::FreshSnapshot, chunk, 1, chunkOne).duplicate);
    chunk.chunk_index = 0;
    result = reassembler.accept(
        MsgType::FreshSnapshot, chunk, 1, chunkZero);
    QVERIFY(result.complete);
    QCOMPARE(result.payload, std::vector<std::uint8_t>({1, 2, 3, 4}));
    result = reassembler.accept(
        MsgType::FreshSnapshot, chunk, 2, chunkZero);
    QVERIFY(result.accepted && !result.complete);
    chunk.chunk_index = 1;
    QVERIFY(reassembler.accept(MsgType::FreshSnapshot, chunk, 2, chunkOne).complete);
    QVERIFY(reassembler.accept(MsgType::FreshSnapshot, chunk, 1, chunkOne).rejected);
    ChunkHeader crossGeneration = chunk;
    crossGeneration.batch_id[0] = 5;
    crossGeneration.chunk_index = 0;
    result = reassembler.accept(
        MsgType::FreshSnapshot, crossGeneration, 1, chunkZero);
    crossGeneration.chunk_index = 1;
    result = reassembler.accept(
        MsgType::FreshSnapshot, crossGeneration, 2, chunkOne);
    QVERIFY(result.rejected);
    reassembler.expireAll();
    QCOMPARE(reassembler.pendingCount(), std::size_t(0));
    QCOMPARE(reassembler.expiredCount(), std::size_t(1));

    TelemetrySample snapshotSample;
    snapshotSample.device_id = 4;
    snapshotSample.job_id = 77;
    snapshotSample.field_states.set(TelemetryFieldIndex::JobId,
                                    FieldStatus::Valid);
    HeartbeatItem snapshotHeartbeat;
    snapshotHeartbeat.device_id = 4;
    FreshSnapshotPayload snapshotPartOne;
    snapshotPartOne.chunk.batch_id[0] = 4;
    snapshotPartOne.chunk.chunk_count = 2;
    snapshotPartOne.chunk.chunk_index = 1;
    snapshotPartOne.items.push_back({snapshotHeartbeat, snapshotSample, 20});
    FreshSnapshotPayload snapshotPartZero = snapshotPartOne;
    snapshotPartZero.chunk.chunk_index = 0;
    snapshotPartZero.items.front().heartbeat.device_id = 3;
    snapshotPartZero.items.front().latest_sample.device_id = 3;
    snapshotPartZero.items.front().live_start_seq = 10;
    FreshSnapshotReassembler snapshotReassembler;
    FreshSnapshotResult snapshotResult =
        snapshotReassembler.accept(snapshotPartOne, 3);
    QVERIFY(snapshotResult.accepted);
    QVERIFY(!snapshotResult.complete);
    QVERIFY(snapshotReassembler.pendingCount() == 1);
    snapshotResult = snapshotReassembler.accept(snapshotPartOne, 3);
    QVERIFY(snapshotResult.duplicate);
    QVERIFY(snapshotReassembler.accept(snapshotPartZero, 4).rejected);
    QCOMPARE(snapshotReassembler.pendingCount(), std::size_t(1));
    snapshotResult = snapshotReassembler.accept(snapshotPartZero, 3);
    QVERIFY(snapshotResult.complete);
    QCOMPARE(snapshotResult.snapshot.items.size(), std::size_t(2));
    QCOMPARE(snapshotResult.snapshot.items.front().live_start_seq,
             std::uint64_t(10));
    snapshotPartZero.items.front().live_start_seq = 30;
    snapshotResult = snapshotReassembler.accept(snapshotPartZero, 4);
    QVERIFY(snapshotResult.accepted && !snapshotResult.complete);
    QVERIFY(snapshotResult.snapshot.items.empty());
    QVERIFY(snapshotReassembler.accept(snapshotPartOne, 3).rejected);
    snapshotResult = snapshotReassembler.accept(snapshotPartOne, 4);
    QVERIFY(snapshotResult.complete);
    QCOMPARE(snapshotResult.snapshot.items.size(), std::size_t(2));
    QCOMPARE(snapshotResult.snapshot.items[0].live_start_seq, std::uint64_t(30));
    QCOMPARE(snapshotResult.snapshot.items[1].live_start_seq, std::uint64_t(20));
    QVERIFY(snapshotReassembler.accept(snapshotPartZero, 3).rejected);
    FreshSnapshotPayload pendingSnapshot = snapshotPartZero;
    pendingSnapshot.chunk.batch_id[0] = 6;
    pendingSnapshot.chunk.chunk_index = 0;
    snapshotReassembler.accept(pendingSnapshot, 5);
    snapshotReassembler.expireAll();
    QCOMPARE(snapshotReassembler.pendingCount(), std::size_t(0));
}

void CommonContractTests::reassemblyLimits()
{
    ChunkReassembler bytes;
    FreshSnapshotReassembler snapshots;
    FreshSnapshotPayload part;
    ChunkHeader &header = part.chunk;
    FreshSnapshotItem item;
    item.heartbeat.device_id = 1;
    item.latest_sample.device_id = 1;
    part.items = {item};
    const MsgType type = MsgType::TelemetryBatch;
    const std::vector<std::uint8_t> oneByte = {1};
    for (const auto count : {0u, kCandidateMaxChunkCount + 1u, UINT32_MAX}) {
        header.chunk_count = count;
        QVERIFY(bytes.accept(type, header, 3, oneByte).rejected);
        QVERIFY(snapshots.accept(part, 3).rejected);
    }
    header.chunk_count = kCandidateMaxChunkCount;
    header.chunk_index = header.chunk_count;
    QVERIFY(bytes.accept(type, header, 3, oneByte).rejected);
    QVERIFY(snapshots.accept(part, 3).rejected);
    QCOMPARE(bytes.pendingCount(), std::size_t(0));
    QCOMPARE(snapshots.pendingCount(), std::size_t(0));

    header.chunk_index = 0;
    for (std::size_t i = 0; i < kCandidateMaxPendingChunkSets; ++i) {
        header.batch_id[0] = static_cast<std::uint8_t>(i);
        QVERIFY(bytes.accept(type, header, 3, oneByte).accepted);
        QVERIFY(snapshots.accept(part, 3).accepted);
    }
    header.batch_id[0] = 99;
    QVERIFY(bytes.accept(type, header, 3, oneByte).rejected);
    QVERIFY(snapshots.accept(part, 3).rejected);
    QCOMPARE(bytes.pendingCount(), kCandidateMaxPendingChunkSets);
    QCOMPARE(snapshots.pendingCount(), kCandidateMaxPendingChunkSets);
    bytes.expireAll();
    snapshots.expireAll();

    // Two pending batches share the entire budget. Duplicates are free.
    header.chunk_count = 2;
    const std::vector<std::uint8_t> half(kCandidateMaxReassemblyBytes / 2, 7);
    part.items.assign(kCandidateMaxSnapshotItems / 2, item);
    for (int i = 0; i < 2; ++i) {
        header.batch_id[0] = static_cast<std::uint8_t>(i);
        QVERIFY(bytes.accept(type, header, 4, half).accepted);
        QVERIFY(snapshots.accept(part, 4).accepted);
    }
    QVERIFY(bytes.accept(type, header, 4, half).duplicate);
    QVERIFY(snapshots.accept(part, 4).duplicate);
    part.items = {item};
    header.batch_id[0] = 2;
    QVERIFY(bytes.accept(type, header, 4, oneByte).rejected);
    QVERIFY(snapshots.accept(part, 4).rejected);
    header.batch_id[0] = 1;
    header.chunk_index = 1;
    QVERIFY(bytes.accept(type, header, 4, oneByte).rejected);
    QVERIFY(snapshots.accept(part, 4).rejected);
    QCOMPARE(bytes.pendingCount(), std::size_t(2));
    QCOMPARE(snapshots.pendingCount(), std::size_t(2));

    // Release one batch, then finish the other with its original first part.
    part.items.clear();
    QCOMPARE(bytes.accept(type, header, 4, {}).payload.size(), half.size());
    QCOMPARE(snapshots.accept(part, 4).snapshot.items.size(),
             kCandidateMaxSnapshotItems / 2);
    header.batch_id[0] = 0;
    part.items = {item};
    QCOMPARE(bytes.accept(type, header, 4, oneByte).payload.size(), half.size() + 1);
    QCOMPARE(snapshots.accept(part, 4).snapshot.items.size(),
             kCandidateMaxSnapshotItems / 2 + 1);
    QCOMPARE(bytes.pendingCount(), std::size_t(0));
    QCOMPARE(snapshots.pendingCount(), std::size_t(0));

    header.chunk_index = 0;
    QVERIFY(bytes.accept(type, header, 4, oneByte).accepted);
    QVERIFY(snapshots.accept(part, 4).accepted);
    bytes.reset();
    snapshots.reset();
    std::vector<std::uint8_t> large(kCandidateMaxReassemblyBytes + 1);
    part.items.assign(kCandidateMaxSnapshotItems + 1, item);
    QVERIFY(bytes.accept(type, header, 1, large).rejected);
    QVERIFY(snapshots.accept(part, 1).rejected);
    QCOMPARE(bytes.pendingCount(), std::size_t(0));
    QCOMPARE(snapshots.pendingCount(), std::size_t(0));
    large.pop_back();
    part.items.pop_back();
    QVERIFY(bytes.accept(type, header, 1, large).accepted);
    QVERIFY(snapshots.accept(part, 1).accepted);
}

void CommonContractTests::commandEvidenceHistory()
{
    BatchId batch {};
    CmdRequestPayload request;
    request.cmd_id = 1;
    request.params = {7};
    CommandStateEvidence evidence;
    evidence.cmd_id = 1;
    evidence.state_summary = "inserted";
    CommandEvidenceStore store(1);
    QCOMPARE(store.put(batch, {}, {}), EvidencePutStatus::Conflict);
    QCOMPARE(store.size(), std::size_t(0));
    QCOMPARE(store.put(batch, request, evidence), EvidencePutStatus::Inserted);
    QCOMPARE(store.put(batch, request, evidence), EvidencePutStatus::DuplicateSame);
    CommandStateEvidence dirty = evidence;
    dirty.fault_mask = 1u << 6;
    QCOMPARE(store.put(batch, request, dirty), EvidencePutStatus::Conflict);
    CmdRequestPayload conflict = request;
    conflict.params = {8};
    QCOMPARE(store.put(batch, conflict, evidence), EvidencePutStatus::Conflict);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::Found);
    CmdRequestPayload next = request;
    next.cmd_id = 5;
    next.params = {5};
    QCOMPARE(store.put(batch, next, evidence), EvidencePutStatus::Conflict);
    dirty.cmd_id = 5;
    QCOMPARE(store.put(batch, next, dirty), EvidencePutStatus::Conflict);
    QCOMPARE(store.query(batch, 5).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::Found);
    CommandStateEvidence nextEvidence = evidence;
    nextEvidence.cmd_id = 5;
    QCOMPARE(store.put(batch, next, nextEvidence), EvidencePutStatus::Inserted);
    QCOMPARE(store.query(batch, 0).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 5000).status, CmdQueryStatus::NotFoundInBatch);
    CmdRequestPayload latest = next;
    latest.cmd_id = 10;
    latest.params = {10};
    CommandStateEvidence latestEvidence = evidence;
    latestEvidence.cmd_id = 10;
    latestEvidence.state_summary = "cancelled";
    QCOMPARE(store.put(batch, latest, latestEvidence), EvidencePutStatus::Inserted);
    QCOMPARE(store.query(batch, 1).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 1).oldest_retained_cmd_id, std::uint64_t(10));
    QCOMPARE(store.query(batch, 3).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 5).status, CmdQueryStatus::EvidenceExpired);
    QCOMPARE(store.query(batch, 7).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 5000).status, CmdQueryStatus::NotFoundInBatch);
    QCOMPARE(store.query(batch, 10).evidence.state_summary,
             std::string("cancelled"));
    CommandEvidenceStore evolutionStore(4);
    CmdRequestPayload insertTask = request;
    insertTask.cmd_id = 10;
    insertTask.cmd_type = CommandType::InsertTask;
    insertTask.device_id = 7;
    CommandStateEvidence insertEvidence = evidence;
    insertEvidence.cmd_id = 10;
    insertEvidence.exec_status = CommandExecStatus::Executed;
    insertEvidence.applied_device_version = 10;
    insertEvidence.applied_global_control_version = 25;
    insertEvidence.state_summary = "v10 inserted";
    QCOMPARE(evolutionStore.put(batch, insertTask, insertEvidence),
             EvidencePutStatus::Inserted);
    CmdRequestPayload cancelTask = insertTask;
    cancelTask.cmd_id = 11;
    cancelTask.cmd_type = CommandType::CancelTask;
    CommandStateEvidence cancelEvidence = insertEvidence;
    cancelEvidence.cmd_id = 11;
    cancelEvidence.applied_device_version = 11;
    cancelEvidence.state_summary = "v11 cancelled";
    QCOMPARE(evolutionStore.put(batch, cancelTask, cancelEvidence),
             EvidencePutStatus::Inserted);
    cancelTask.cmd_id = 12;
    cancelEvidence.cmd_id = 12;
    cancelEvidence.exec_status = CommandExecStatus::RejectedConflict;
    cancelEvidence.state_summary = "already cancelled";
    QCOMPARE(evolutionStore.put(batch, cancelTask, cancelEvidence),
             EvidencePutStatus::Inserted);
    const CommandQueryResult inserted = evolutionStore.query(batch, 10);
    QCOMPARE(inserted.status, CmdQueryStatus::Found);
    QCOMPARE(inserted.evidence.cmd_id, std::uint64_t(10));
    QCOMPARE(inserted.evidence.exec_status, CommandExecStatus::Executed);
    QCOMPARE(inserted.evidence.applied_device_version, 10u);
    QCOMPARE(inserted.evidence.applied_global_control_version, 25u);
    QCOMPARE(inserted.evidence.state_summary, std::string("v10 inserted"));
    const CommandStateEvidence cancelled = evolutionStore.query(batch, 11).evidence;
    QCOMPARE(cancelled.exec_status, CommandExecStatus::Executed);
    QCOMPARE(cancelled.applied_device_version, 11u);
    QCOMPARE(cancelled.applied_global_control_version, 25u);
    const CommandStateEvidence rejected = evolutionStore.query(batch, 12).evidence;
    QCOMPARE(rejected.exec_status, CommandExecStatus::RejectedConflict);
    QCOMPARE(rejected.applied_device_version, 11u);
    QCOMPARE(rejected.applied_global_control_version, 25u);
    BatchId otherBatch {};
    otherBatch[0] = 1;
    QCOMPARE(store.query(otherBatch, 10).status, CmdQueryStatus::NotFoundInBatch);
    CmdRequestPayload otherRequest = request;
    otherRequest.cmd_id = 1;
    QCOMPARE(store.put(otherBatch, otherRequest, evidence),
             EvidencePutStatus::Inserted);
    QCOMPARE(store.query(otherBatch, 1).status, CmdQueryStatus::Found);
}

void CommonContractTests::contractStateMachines()
{
    BatchId batch {};
    ChannelSessionTracker tracker;
    SessionDecision session = tracker.accept(ChannelRole::Ctrl, batch, 1, 1);
    QVERIFY(session.accepted);
    session = tracker.accept(ChannelRole::Ctrl, batch, 1, 4);
    QVERIFY(session.accepted);
    QVERIFY(session.sequenceGap);
    QCOMPARE(session.missingFrom, std::uint64_t(2));
    QCOMPARE(session.missingTo, std::uint64_t(3));
    session = tracker.accept(ChannelRole::Data, batch, 9, 1);
    QVERIFY(session.accepted);
    session = tracker.accept(ChannelRole::Ctrl, batch, 0, 5);
    QVERIFY(session.oldGeneration);
    QCOMPARE(tracker.currentGeneration(ChannelRole::Data), 9u);

    tracker.reset();
    session = tracker.accept(ChannelRole::Ctrl, batch, 1, UINT64_MAX);
    QVERIFY(session.accepted);
    session = tracker.accept(ChannelRole::Ctrl, batch, 1, 0);
    QVERIFY(session.accepted);
    QVERIFY(session.sequenceWrapped);

    TelemetryQueueGuard queue(10, 100);
    TelemetryQueueItem queueItem;
    queueItem.batch_id = batch;
    queueItem.device_id = 4;
    queueItem.missing_seq_from = 1;
    queueItem.missing_seq_to = 2;
    queueItem.bytes = 8;
    QueueAdmission data = queue.admit(ChannelRole::Data, queueItem, 0);
    QVERIFY(data.accepted);
    TelemetryQueueItem secondQueueItem = queueItem;
    secondQueueItem.bytes = 1;
    secondQueueItem.missing_seq_from = 3;
    secondQueueItem.missing_seq_to = 3;
    data = queue.admit(ChannelRole::Data, secondQueueItem, 99);
    QVERIFY(data.accepted);
    QVERIFY(!data.shouldEmitGapNotice);
    data = queue.admit(ChannelRole::Data, secondQueueItem, 100);
    QVERIFY(data.accepted);
    QVERIFY(data.shouldEmitGapNotice);
    QCOMPARE(data.gapNotices.size(), std::size_t(1));
    QCOMPARE(data.gapNotices.front().dropped_count, 1u);

    TelemetryQueueGuard byteQueue(10, 1000);
    TelemetryQueueItem byteItem = queueItem;
    byteItem.bytes = 7;
    QVERIFY(byteQueue.admit(ChannelRole::Data, byteItem, 0).accepted);
    byteItem.missing_seq_from = 9;
    byteItem.missing_seq_to = 10;
    byteItem.bytes = 4;
    const QueueAdmission byteAdmission =
        byteQueue.admit(ChannelRole::Data, byteItem, 1);
    QVERIFY(byteAdmission.accepted);
    QVERIFY(byteAdmission.shouldEmitGapNotice);

    TelemetryQueueGuard mergeQueue(10, 10);
    TelemetryQueueItem mergeItem = queueItem;
    mergeItem.bytes = 2;
    QVERIFY(mergeQueue.admit(ChannelRole::Data, mergeItem, 0).accepted);
    mergeItem.missing_seq_from = 3;
    mergeItem.missing_seq_to = 5;
    QVERIFY(mergeQueue.admit(ChannelRole::Data, mergeItem, 0).accepted);
    const QueueAdmission merged = mergeQueue.admit(
        ChannelRole::Data, TelemetryQueueItem{batch, 4, 6, 6, 1}, 10);
    QVERIFY(merged.accepted);
    QCOMPARE(merged.gapNotices.size(), std::size_t(1));
    QCOMPARE(merged.gapNotices.front().dropped_count, 2u);
    QCOMPARE(merged.gapNotices.front().missing_seq_from, std::uint64_t(1));
    QCOMPARE(merged.gapNotices.front().missing_seq_to, std::uint64_t(5));

    TelemetryQueueGuard controlQueue(10, 100);
    const QueueAdmission control = controlQueue.admit(
        ChannelRole::Ctrl, std::uint64_t(10), 0);
    QVERIFY(control.accepted);
    QVERIFY(control.controlPriority);
    QVERIFY(!controlQueue.admit(ChannelRole::Ctrl, std::uint64_t(1), 0).accepted);
    controlQueue.releaseControl(10);
    QVERIFY(controlQueue.admit(ChannelRole::Ctrl, std::uint64_t(1), 0).accepted);
    QVERIFY(controlQueue.admit(ChannelRole::Data, std::uint64_t(10), 0).accepted);
}

void CommonContractTests::configValidation()
{
    const QString path = QStringLiteral(
        FDM_TEST_SOURCE_DIR "/../../config/default_fleet.example.json");
    const ConfigLoadResult loaded = loadFleetInitConfig(path);
    QVERIFY2(loaded.ok, qPrintable(loaded.errors.join('\n')));
    QCOMPARE(loaded.config.devices.size(), std::size_t(100));
    QFile source(path);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const QByteArray json = source.readAll();

    const QJsonObject valid = QJsonDocument::fromJson(json).object();
    QJsonObject unknown = valid;
    unknown.insert(QStringLiteral("unknown"), 1);
    QVERIFY(!parseFleetInitConfig(unknown).ok);
    QVERIFY(parseFleetInitConfig(unknown, false).ok);

    QJsonObject missing = valid;
    missing.remove(QStringLiteral("schema_version"));
    const auto missingResult = parseFleetInitConfig(missing);
    QVERIFY(!missingResult.ok);
    QVERIFY(missingResult.errors.contains(QStringLiteral("missing field: schema_version")));

    QJsonObject duplicate = valid;
    QJsonArray devices = duplicate.value(QStringLiteral("devices")).toArray();
    devices[1] = devices[0];
    duplicate.insert(QStringLiteral("devices"), devices);
    QVERIFY(!parseFleetInitConfig(duplicate).ok);

    QJsonObject unknownDevice = valid;
    QJsonArray deviceList = valid.value(QStringLiteral("devices")).toArray();
    QJsonObject first = deviceList[0].toObject();
    first.insert(QStringLiteral("unexpected"), 1);
    deviceList[0] = first;
    unknownDevice.insert(QStringLiteral("devices"), deviceList);
    const auto deviceResult = parseFleetInitConfig(unknownDevice);
    QVERIFY(!deviceResult.ok);
    QVERIFY(deviceResult.errors.contains(
        QStringLiteral("devices[0].unknown field: unexpected")));
    QVERIFY(parseFleetInitConfig(unknownDevice, false).ok);

    const double infinity = std::numeric_limits<double>::infinity();
    for (double number : {std::numeric_limits<double>::quiet_NaN(), infinity, -infinity}) {
        QJsonObject invalidNumber = valid;
        QJsonArray list = valid.value(QStringLiteral("devices")).toArray();
        QJsonObject device = list[0].toObject();
        device.insert(QStringLiteral("hotend_limit_centi_c"), number);
        list[0] = device;
        invalidNumber.insert(QStringLiteral("devices"), list);
        const auto result = parseFleetInitConfig(invalidNumber);
        QVERIFY(!result.ok);
        QVERIFY(result.errors.join('\n').contains(QStringLiteral("hotend_limit_centi_c")));
    }
}

QTEST_MAIN(CommonContractTests)
#include "test_common.moc"

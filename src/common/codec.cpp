#include "codec.h"

#include "crc32.h"

#include <algorithm>
#include <sstream>

namespace fdm::common {

namespace {

bool isKnownMessage(MsgType type)
{
    switch (type) {
    case MsgType::HelloReq:
    case MsgType::HelloAck:
    case MsgType::ErrorNack:
    case MsgType::HeartbeatBatch:
    case MsgType::CmdRequest:
    case MsgType::CmdAck:
    case MsgType::CmdQueryReq:
    case MsgType::CmdQueryResp:
    case MsgType::ShutdownNotice:
    case MsgType::FreshSnapshot:
    case MsgType::TelemetryBatch:
    case MsgType::TelemetryGapNotice:
    case MsgType::BackfillBatch:
        return true;
    }
    return false;
}

bool hasMagic(std::span<const std::uint8_t> bytes)
{
    if (bytes.size() < kFrameMagic.size()) {
        return false;
    }
    for (std::size_t i = 0; i < kFrameMagic.size(); ++i) {
        if (bytes[i] != kFrameMagic[i]) {
            return false;
        }
    }
    return true;
}

// Divide the available payload before comparing counts. Multiplying an
// unchecked size_t count by its wire width could wrap.
bool fitsPayload(ChannelRole role, std::size_t fixedBytes,
                 std::size_t itemBytes, std::size_t count)
{
    return count <= UINT32_MAX
        && count <= computeMaxSamplesPerFrame(fixedBytes, itemBytes, role);
}

class ByteWriter {
public:
    void put8(std::uint8_t value) { data.push_back(value); }
    void put16(std::uint16_t value) { appendLe16(&data, value); }
    void put32(std::uint32_t value) { appendLe32(&data, value); }
    void put64(std::uint64_t value) { appendLe64(&data, value); }
    void putBytes(std::span<const std::uint8_t> bytes)
    {
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
    bool putString(const std::string &value)
    {
        if (value.size() > kMaxStateSummaryBytes || value.size() > UINT16_MAX) {
            return false;
        }
        put16(static_cast<std::uint16_t>(value.size()));
        for (const char character : value) {
            data.push_back(static_cast<std::uint8_t>(
                static_cast<unsigned char>(character)));
        }
        return true;
    }

    std::vector<std::uint8_t> data;
};

class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> bytes)
        : bytes_(bytes)
    {
    }

    bool get8(std::uint8_t *value)
    {
        if (remaining() == 0) {
            return false;
        }
        *value = bytes_[position_++];
        return true;
    }
    bool get16(std::uint16_t *value)
    {
        if (!readLe16(bytes_, position_, value)) {
            return false;
        }
        position_ += 2;
        return true;
    }
    bool get32(std::uint32_t *value)
    {
        if (!readLe32(bytes_, position_, value)) {
            return false;
        }
        position_ += 4;
        return true;
    }
    bool get64(std::uint64_t *value)
    {
        if (!readLe64(bytes_, position_, value)) {
            return false;
        }
        position_ += 8;
        return true;
    }
    bool getBytes(std::span<std::uint8_t> output)
    {
        if (output.size() > remaining()) {
            return false;
        }
        for (std::size_t i = 0; i < output.size(); ++i) {
            output[i] = bytes_[position_ + i];
        }
        position_ += output.size();
        return true;
    }
    bool getString(std::string *value)
    {
        std::uint16_t length = 0;
        if (!get16(&length) || length > kMaxStateSummaryBytes
            || length > remaining()) {
            return false;
        }
        value->clear();
        for (std::size_t i = 0; i < length; ++i) {
            value->push_back(static_cast<char>(bytes_[position_ + i]));
        }
        position_ += length;
        return true;
    }
    bool atEnd() const { return position_ == bytes_.size(); }
    std::size_t remaining() const { return bytes_.size() - position_; }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t position_ = 0;
};

void writeBatchId(ByteWriter *writer, const BatchId &batch)
{
    writer->putBytes(batch);
}

bool readBatchId(ByteReader *reader, BatchId *batch)
{
    return reader->getBytes(*batch);
}

void writeHeartbeatItem(ByteWriter *writer, const HeartbeatItem &item)
{
    writer->put32(item.device_id);
    writer->put8(static_cast<std::uint8_t>(item.device_state));
    writer->put32(item.device_version);
    writer->put64(item.last_sample_seq);
    writer->put32(item.fault_mask);
    writer->put8(item.alive_flag ? 1 : 0);
}

bool readHeartbeatItem(ByteReader *reader, HeartbeatItem *item)
{
    std::uint8_t state = 0;
    std::uint8_t alive = 0;
    if (!reader->get32(&item->device_id)
        || !reader->get8(&state)
        || !reader->get32(&item->device_version)
        || !reader->get64(&item->last_sample_seq)
        || !reader->get32(&item->fault_mask)
        || !reader->get8(&alive)) {
        return false;
    }
    if (!isValidFaultMask(item->fault_mask)) {
        return false;
    }
    item->device_state = static_cast<DeviceState>(state);
    item->alive_flag = alive != 0;
    return true;
}

void writeSample(ByteWriter *writer, const TelemetrySample &sample);
bool readSample(ByteReader *reader, TelemetrySample *sample);

void writeFreshSnapshotItem(ByteWriter *writer,
                            const FreshSnapshotItem &item)
{
    writeHeartbeatItem(writer, item.heartbeat);
    writeSample(writer, item.latest_sample);
    writer->put64(item.live_start_seq);
}

bool readFreshSnapshotItem(ByteReader *reader, FreshSnapshotItem *item)
{
    return readHeartbeatItem(reader, &item->heartbeat)
        && readSample(reader, &item->latest_sample)
        && reader->get64(&item->live_start_seq);
}

void writeChunk(ByteWriter *writer, const ChunkHeader &chunk)
{
    writeBatchId(writer, chunk.batch_id);
    writer->put32(chunk.chunk_index);
    writer->put32(chunk.chunk_count);
}

bool readChunk(ByteReader *reader, ChunkHeader *chunk)
{
    return readBatchId(reader, &chunk->batch_id)
        && reader->get32(&chunk->chunk_index)
        && reader->get32(&chunk->chunk_count);
}

bool writeEvidence(ByteWriter *writer, const CommandStateEvidence &evidence)
{
    if (!validateCommandEvidence(evidence).ok) {
        return false;
    }
    writer->put64(evidence.cmd_id);
    writer->put8(static_cast<std::uint8_t>(evidence.exec_status));
    writer->put64(evidence.evidence_time_utc_ms);
    writer->put32(evidence.applied_device_version);
    writer->put32(evidence.applied_global_control_version);
    writer->put8(static_cast<std::uint8_t>(evidence.device_state));
    writer->put32(evidence.fault_mask);
    return writer->putString(evidence.state_summary);
}

bool readEvidence(ByteReader *reader, CommandStateEvidence *evidence)
{
    std::uint8_t status = 0;
    std::uint8_t state = 0;
    if (!reader->get64(&evidence->cmd_id)
        || !reader->get8(&status)
        || !reader->get64(&evidence->evidence_time_utc_ms)
        || !reader->get32(&evidence->applied_device_version)
        || !reader->get32(&evidence->applied_global_control_version)
        || !reader->get8(&state)
        || !reader->get32(&evidence->fault_mask)
        || !reader->getString(&evidence->state_summary)) {
        return false;
    }
    evidence->exec_status = static_cast<CommandExecStatus>(status);
    evidence->device_state = static_cast<DeviceState>(state);
    return validateCommandEvidence(*evidence).ok;
}

void writeSample(ByteWriter *writer, const TelemetrySample &sample)
{
    writer->put32(sample.device_id);
    writer->put64(sample.sample_seq);
    writer->put64(sample.sample_real_utc_ms);
    writer->put64(sample.recv_real_utc_ms);
    writer->put64(sample.process_time_ms);
    writer->put32(sample.global_control_version);
    writer->put32(sample.device_version);
    writer->put32(sample.field_states.bits);
    writer->put64(sample.job_id);
    writer->put8(static_cast<std::uint8_t>(sample.device_state));
    writer->put32(sample.fault_mask);
    writer->put32(static_cast<std::uint32_t>(sample.hotend_temperature_centi_c));
    writer->put32(static_cast<std::uint32_t>(sample.bed_temperature_centi_c));
    writer->put16(sample.heater_power_centi_pct);
    writer->put16(sample.fan_speed_centi_pct);
    writer->put32(sample.feed_rate_centi_mm_s);
    writer->put32(sample.material_flow_mg_per_min);
    writer->put32(sample.current_layer);
    writer->put32(sample.total_layers);
    writer->put16(sample.progress_centi_pct);
    writer->put32(sample.remaining_time_s);
    writer->put32(sample.filament_remaining_mg);
    writer->put32(sample.filament_consumed_delta_mg);
}

bool readSample(ByteReader *reader, TelemetrySample *sample)
{
    std::uint32_t hotend = 0;
    std::uint32_t bed = 0;
    std::uint8_t state = 0;
    if (!reader->get32(&sample->device_id)
        || !reader->get64(&sample->sample_seq)
        || !reader->get64(&sample->sample_real_utc_ms)
        || !reader->get64(&sample->recv_real_utc_ms)
        || !reader->get64(&sample->process_time_ms)
        || !reader->get32(&sample->global_control_version)
        || !reader->get32(&sample->device_version)
        || !reader->get32(&sample->field_states.bits)
        || !reader->get64(&sample->job_id)
        || !reader->get8(&state)
        || !reader->get32(&sample->fault_mask)
        || !reader->get32(&hotend)
        || !reader->get32(&bed)
        || !reader->get16(&sample->heater_power_centi_pct)
        || !reader->get16(&sample->fan_speed_centi_pct)
        || !reader->get32(&sample->feed_rate_centi_mm_s)
        || !reader->get32(&sample->material_flow_mg_per_min)
        || !reader->get32(&sample->current_layer)
        || !reader->get32(&sample->total_layers)
        || !reader->get16(&sample->progress_centi_pct)
        || !reader->get32(&sample->remaining_time_s)
        || !reader->get32(&sample->filament_remaining_mg)
        || !reader->get32(&sample->filament_consumed_delta_mg)) {
        return false;
    }
    sample->hotend_temperature_centi_c = static_cast<std::int32_t>(hotend);
    sample->bed_temperature_centi_c = static_cast<std::int32_t>(bed);
    sample->device_state = static_cast<DeviceState>(state);
    return validateTelemetrySample(*sample).ok;
}

} // namespace

void appendLe16(std::vector<std::uint8_t> *out, std::uint16_t value)
{
    out->push_back(static_cast<std::uint8_t>(value & 0xffu));
    out->push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
}

void appendLe32(std::vector<std::uint8_t> *out, std::uint32_t value)
{
    for (std::size_t i = 0; i < 4; ++i) {
        out->push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xffu));
    }
}

void appendLe64(std::vector<std::uint8_t> *out, std::uint64_t value)
{
    for (std::size_t i = 0; i < 8; ++i) {
        out->push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xffu));
    }
}

bool readLe16(std::span<const std::uint8_t> bytes, std::size_t offset,
              std::uint16_t *value)
{
    if (offset > bytes.size() || bytes.size() - offset < 2) {
        return false;
    }
    *value = static_cast<std::uint16_t>(bytes[offset])
        | static_cast<std::uint16_t>(bytes[offset + 1] << 8);
    return true;
}

bool readLe32(std::span<const std::uint8_t> bytes, std::size_t offset,
              std::uint32_t *value)
{
    if (offset > bytes.size() || bytes.size() - offset < 4) {
        return false;
    }
    *value = static_cast<std::uint32_t>(bytes[offset])
        | (static_cast<std::uint32_t>(bytes[offset + 1]) << 8)
        | (static_cast<std::uint32_t>(bytes[offset + 2]) << 16)
        | (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
    return true;
}

bool readLe64(std::span<const std::uint8_t> bytes, std::size_t offset,
              std::uint64_t *value)
{
    if (offset > bytes.size() || bytes.size() - offset < 8) {
        return false;
    }
    *value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        *value |= static_cast<std::uint64_t>(bytes[offset + i]) << (i * 8);
    }
    return true;
}

std::uint32_t maxFrameBytes(ChannelRole role)
{
    if (role == ChannelRole::Ctrl) {
        return kMaxCtrlFrameBytes;
    }
    if (role == ChannelRole::Data) {
        return kMaxDataFrameBytes;
    }
    return 0;
}

bool validateHeader(const FrameHeader &header, std::string *detail)
{
    auto fail = [detail](const char *message) {
        if (detail != nullptr) {
            *detail = message;
        }
        return false;
    };
    if (header.magic != kFrameMagic) {
        return fail("bad magic");
    }
    if (header.proto_major != kProtocolMajor) {
        return fail("unsupported protocol major");
    }
    if (header.channel_role != ChannelRole::Ctrl
        && header.channel_role != ChannelRole::Data) {
        return fail("invalid channel role");
    }
    if (!isKnownFlags(header.flags) || header.reserved != 0) {
        return fail("invalid flags or reserved");
    }
    if (!isKnownMessage(header.msg_type)) {
        return fail("unsupported message");
    }
    if (!isMessageForRole(header.msg_type, header.channel_role)) {
        return fail("message does not belong to channel");
    }
    const std::uint32_t frameLimit = maxFrameBytes(header.channel_role);
    if (header.payload_len > frameLimit - kFrameHeaderBytes - kFrameTrailerBytes) {
        return fail("payload length exceeds channel limit");
    }
    return true;
}

std::vector<std::uint8_t> encodeFrame(const Frame &frame)
{
    const std::size_t frameLimit = maxFrameBytes(frame.header.channel_role);
    if (frameLimit == 0
        || frame.payload.size() > frameLimit - kFrameHeaderBytes - kFrameTrailerBytes) {
        return {};
    }
    FrameHeader header = frame.header;
    header.magic = kFrameMagic;
    header.proto_major = kProtocolMajor;
    header.payload_len = static_cast<std::uint32_t>(frame.payload.size());
    if (!validateHeader(header, nullptr)) {
        return {};
    }

    std::vector<std::uint8_t> bytes;
    bytes.reserve(kFrameHeaderBytes + frame.payload.size() + kFrameTrailerBytes);
    bytes.insert(bytes.end(), header.magic.begin(), header.magic.end());
    bytes.push_back(header.proto_major);
    bytes.push_back(header.proto_minor);
    bytes.push_back(static_cast<std::uint8_t>(header.channel_role));
    bytes.push_back(static_cast<std::uint8_t>(header.msg_type));
    appendLe16(&bytes, header.flags);
    appendLe16(&bytes, header.reserved);
    bytes.insert(bytes.end(), header.run_batch_id.begin(), header.run_batch_id.end());
    appendLe32(&bytes, header.channel_gen);
    appendLe32(&bytes, header.payload_len);
    appendLe64(&bytes, header.channel_seq);
    bytes.insert(bytes.end(), frame.payload.begin(), frame.payload.end());
    const std::uint32_t value = crc32(bytes);
    appendLe32(&bytes, value);
    return bytes;
}

DecodeError decodeFrame(std::span<const std::uint8_t> bytes,
                        Frame *frame,
                        std::size_t *consumed,
                        std::string *detail)
{
    if (consumed != nullptr) {
        *consumed = 0;
    }
    if (bytes.size() < kFrameHeaderBytes) {
        return DecodeError::NeedMoreData;
    }
    if (!hasMagic(bytes)) {
        if (consumed != nullptr) {
            *consumed = 1;
        }
        if (detail != nullptr) {
            *detail = "bad magic";
        }
        return DecodeError::BadMagic;
    }

    FrameHeader header;
    header.magic = kFrameMagic;
    header.proto_major = bytes[4];
    header.proto_minor = bytes[5];
    header.channel_role = static_cast<ChannelRole>(bytes[6]);
    header.msg_type = static_cast<MsgType>(bytes[7]);
    if (!readLe16(bytes, 8, &header.flags)
        || !readLe16(bytes, 10, &header.reserved)
        || !readLe32(bytes, 28, &header.channel_gen)
        || !readLe32(bytes, 32, &header.payload_len)
        || !readLe64(bytes, 36, &header.channel_seq)) {
        if (consumed != nullptr) {
            *consumed = 1;
        }
        return DecodeError::BadLength;
    }
    for (std::size_t i = 0; i < header.run_batch_id.size(); ++i) {
        header.run_batch_id[i] = bytes[12 + i];
    }

    const bool validRole = header.channel_role == ChannelRole::Ctrl
        || header.channel_role == ChannelRole::Data;
    const std::size_t genericMaxPayload =
        kMaxDataFrameBytes - kFrameHeaderBytes - kFrameTrailerBytes;
    if (!validRole) {
        if (header.payload_len > genericMaxPayload) {
            if (consumed != nullptr) {
                *consumed = 1;
            }
            if (detail != nullptr) {
                *detail = "invalid channel role";
            }
            return DecodeError::ChannelRoleMismatch;
        }
        const std::size_t totalBytes = kFrameHeaderBytes
            + static_cast<std::size_t>(header.payload_len)
            + kFrameTrailerBytes;
        if (bytes.size() < totalBytes) {
            return DecodeError::NeedMoreData;
        }
        if (consumed != nullptr) {
            *consumed = totalBytes;
        }
        if (detail != nullptr) {
            *detail = "invalid channel role";
        }
        return DecodeError::ChannelRoleMismatch;
    }

    const std::uint32_t frameLimit = maxFrameBytes(header.channel_role);
    const std::size_t maxPayload =
        frameLimit - kFrameHeaderBytes - kFrameTrailerBytes;
    if (header.payload_len > maxPayload) {
        if (consumed != nullptr) {
            *consumed = 1;
        }
        if (detail != nullptr) {
            *detail = "bad length";
        }
        return DecodeError::BadLength;
    }
    std::size_t totalBytes = kFrameHeaderBytes
        + static_cast<std::size_t>(header.payload_len)
        + kFrameTrailerBytes;
    if (bytes.size() < totalBytes) {
        return DecodeError::NeedMoreData;
    }

    if (header.proto_major != kProtocolMajor) {
        if (consumed != nullptr) {
            *consumed = totalBytes;
        }
        if (detail != nullptr) {
            *detail = "unsupported protocol major";
        }
        return DecodeError::BadVersion;
    }
    if (!isKnownFlags(header.flags) || header.reserved != 0) {
        if (consumed != nullptr) {
            *consumed = totalBytes;
        }
        if (detail != nullptr) {
            *detail = "invalid flags or reserved";
        }
        return DecodeError::InvalidFlagsOrReserved;
    }
    if (!isKnownMessage(header.msg_type)) {
        if (consumed != nullptr) {
            *consumed = totalBytes;
        }
        if (detail != nullptr) {
            *detail = "unsupported message";
        }
        return DecodeError::UnsupportedMessage;
    }
    if (!isMessageForRole(header.msg_type, header.channel_role)) {
        if (consumed != nullptr) {
            *consumed = totalBytes;
        }
        if (detail != nullptr) {
            *detail = "message does not belong to channel";
        }
        return DecodeError::ChannelRoleMismatch;
    }

    std::uint32_t expectedCrc = 0;
    readLe32(bytes, kFrameHeaderBytes + header.payload_len, &expectedCrc);
    const std::span<const std::uint8_t> covered(bytes.data(), totalBytes - 4);
    if (crc32(covered) != expectedCrc) {
        if (consumed != nullptr) {
            *consumed = totalBytes;
        }
        if (detail != nullptr) {
            *detail = "bad crc";
        }
        return DecodeError::BadCrc;
    }

    if (frame != nullptr) {
        frame->header = header;
        frame->payload.clear();
        frame->payload.reserve(header.payload_len);
        for (std::size_t i = 0; i < header.payload_len; ++i) {
            frame->payload.push_back(bytes[kFrameHeaderBytes + i]);
        }
        frame->crc = expectedCrc;
    }
    if (consumed != nullptr) {
        *consumed = totalBytes;
    }
    return DecodeError::None;
}

bool shouldEmitErrorNack(MsgType receivedType, DecodeError error)
{
    if (receivedType == MsgType::ErrorNack) {
        return false;
    }
    return error != DecodeError::None && error != DecodeError::NeedMoreData;
}

std::string describeFrame(const FrameHeader &header)
{
    std::ostringstream stream;
    const char *role = header.channel_role == ChannelRole::Ctrl
        ? "CTRL"
        : (header.channel_role == ChannelRole::Data ? "DATA" : "INVALID");
    stream << role
           << " msg=" << static_cast<unsigned>(header.msg_type)
           << " gen=" << header.channel_gen
           << " seq=" << header.channel_seq
           << " payload=" << header.payload_len;
    return stream.str();
}

std::vector<std::uint8_t> encodeMessage(const Message &message)
{
    if (!isKnownMessage(message.type)) {
        return {};
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(message.payload.size() + 1);
    bytes.push_back(static_cast<std::uint8_t>(message.type));
    bytes.insert(bytes.end(), message.payload.begin(), message.payload.end());
    return bytes;
}

bool decodeMessage(std::span<const std::uint8_t> bytes, Message *message)
{
    if (bytes.empty() || message == nullptr) {
        return false;
    }
    const MsgType type = static_cast<MsgType>(bytes[0]);
    if (!isKnownMessage(type)) {
        return false;
    }
    message->type = type;
    message->payload.clear();
    message->payload.insert(message->payload.end(), bytes.begin() + 1, bytes.end());
    return true;
}

std::vector<std::uint8_t> encodeTypedMessage(const TypedMessage &message)
{
    ByteWriter writer;
    switch (message.type) {
    case MsgType::HelloReq: {
        const auto *body = std::get_if<HelloReqPayload>(&message.body);
        if (body == nullptr) {
            return {};
        }
        writer.put32(body->requested_gen);
        writer.put64(body->pid_clue);
        writer.put64(body->start_time_hint_utc_ms);
        writer.putBytes(body->instance_token);
        break;
    }
    case MsgType::HelloAck: {
        const auto *body = std::get_if<HelloAckPayload>(&message.body);
        if (body == nullptr) {
            return {};
        }
        writer.put32(body->confirmed_gen);
        writer.put64(body->pid_clue);
        writer.put64(body->start_time_hint_utc_ms);
        writer.putBytes(body->instance_token);
        break;
    }
    case MsgType::ErrorNack: {
        const auto *body = std::get_if<ErrorNackPayload>(&message.body);
        if (body == nullptr) {
            return {};
        }
        writer.put16(static_cast<std::uint16_t>(body->error_code));
        writer.put8(static_cast<std::uint8_t>(body->rejected_type));
        writer.put32(body->detail_value);
        break;
    }
    case MsgType::HeartbeatBatch: {
        const auto *body = std::get_if<HeartbeatBatchPayload>(&message.body);
        if (body == nullptr
            || !fitsPayload(ChannelRole::Ctrl, kHeartbeatBatchFixedBytes,
                            kHeartbeatItemWireBytes, body->items.size())) {
            return {};
        }
        writer.put64(body->real_send_utc_ms);
        writer.put64(body->monotonic_send_ms);
        writer.put64(body->process_time_ms);
        writer.put32(body->speed_multiplier_centi);
        writer.put32(body->global_control_version);
        writer.put32(static_cast<std::uint32_t>(body->items.size()));
        for (const HeartbeatItem &item : body->items) {
            if (!isValidFaultMask(item.fault_mask)) {
                return {};
            }
            writeHeartbeatItem(&writer, item);
        }
        break;
    }
    case MsgType::CmdRequest: {
        const auto *body = std::get_if<CmdRequestPayload>(&message.body);
        if (body == nullptr
            || !fitsPayload(ChannelRole::Ctrl, kCmdRequestFixedBytes,
                            1, body->params.size())) {
            return {};
        }
        writer.put64(body->cmd_id);
        writer.put8(static_cast<std::uint8_t>(body->target_scope));
        writer.put32(body->device_id);
        writer.put8(static_cast<std::uint8_t>(body->cmd_type));
        writer.put32(static_cast<std::uint32_t>(body->params.size()));
        writer.putBytes(body->params);
        writer.putBytes(body->param_digest);
        break;
    }
    case MsgType::CmdAck: {
        const auto *body = std::get_if<CmdAckPayload>(&message.body);
        if (body == nullptr || body->cmd_id != body->evidence.cmd_id
            || body->exec_status != body->evidence.exec_status) {
            return {};
        }
        writer.put64(body->cmd_id);
        writer.put8(static_cast<std::uint8_t>(body->exec_status));
        writer.put32(body->applied_device_version);
        writer.put32(body->applied_global_control_version);
        if (!writeEvidence(&writer, body->evidence)) {
            return {};
        }
        break;
    }
    case MsgType::CmdQueryReq: {
        const auto *body = std::get_if<CmdQueryReqPayload>(&message.body);
        if (body == nullptr) {
            return {};
        }
        writer.put64(body->cmd_id);
        writeBatchId(&writer, body->run_batch_id);
        break;
    }
    case MsgType::CmdQueryResp: {
        const auto *body = std::get_if<CmdQueryRespPayload>(&message.body);
        if (body == nullptr
            || (body->query_status == CmdQueryStatus::Found
                && body->cmd_id != body->evidence.cmd_id)) {
            return {};
        }
        writer.put64(body->cmd_id);
        writer.put8(static_cast<std::uint8_t>(body->query_status));
        writer.put64(body->oldest_retained_cmd_id);
        if (!writeEvidence(&writer, body->evidence)) {
            return {};
        }
        break;
    }
    case MsgType::ShutdownNotice: {
        const auto *body = std::get_if<ShutdownNoticePayload>(&message.body);
        if (body == nullptr) {
            return {};
        }
        writer.put8(static_cast<std::uint8_t>(body->reason));
        writer.put64(body->shutdown_utc_ms);
        break;
    }
    case MsgType::FreshSnapshot: {
        const auto *body = std::get_if<FreshSnapshotPayload>(&message.body);
        if (body == nullptr
            || !fitsPayload(ChannelRole::Data, kChunkBatchFixedBytes,
                            kFreshSnapshotItemWireBytes, body->items.size())) {
            return {};
        }
        writeChunk(&writer, body->chunk);
        writer.put32(static_cast<std::uint32_t>(body->items.size()));
        for (const FreshSnapshotItem &item : body->items) {
            if (!validateFreshSnapshotItem(item).ok) {
                return {};
            }
            writeFreshSnapshotItem(&writer, item);
        }
        break;
    }
    case MsgType::TelemetryBatch:
    case MsgType::BackfillBatch: {
        const auto *telemetry = std::get_if<TelemetryBatchPayload>(&message.body);
        const auto *backfill = std::get_if<BackfillBatchPayload>(&message.body);
        const std::vector<TelemetrySample> *samples = nullptr;
        const ChunkHeader *chunk = nullptr;
        if (message.type == MsgType::TelemetryBatch && telemetry != nullptr) {
            samples = &telemetry->samples;
            chunk = &telemetry->chunk;
        } else if (message.type == MsgType::BackfillBatch
                   && backfill != nullptr) {
            samples = &backfill->samples;
            chunk = &backfill->chunk;
        } else {
            return {};
        }
        if (!fitsPayload(ChannelRole::Data, kChunkBatchFixedBytes,
                         kTelemetrySampleWireBytes, samples->size())) {
            return {};
        }
        writeChunk(&writer, *chunk);
        writer.put32(static_cast<std::uint32_t>(samples->size()));
        for (const TelemetrySample &sample : *samples) {
            if (!validateTelemetrySample(sample).ok) {
                return {};
            }
            writeSample(&writer, sample);
        }
        break;
    }
    case MsgType::TelemetryGapNotice: {
        const auto *body = std::get_if<TelemetryGapNoticePayload>(&message.body);
        if (body == nullptr) {
            return {};
        }
        writeBatchId(&writer, body->run_batch_id);
        writer.put32(body->device_id);
        writer.put64(body->missing_seq_from);
        writer.put64(body->missing_seq_to);
        writer.put8(static_cast<std::uint8_t>(body->reason));
        writer.put32(body->dropped_count);
        break;
    }
    }
    return writer.data;
}

bool decodeTypedMessage(MsgType type, std::span<const std::uint8_t> bytes,
                        TypedMessage *message)
{
    const ChannelRole role = isMessageForRole(type, ChannelRole::Data)
        ? ChannelRole::Data : ChannelRole::Ctrl;
    if (message == nullptr
        || bytes.size() > maxFrameBytes(role) - kFrameHeaderBytes - kFrameTrailerBytes) {
        return false;
    }
    ByteReader reader(bytes);
    message->type = type;
    switch (type) {
    case MsgType::HelloReq: {
        HelloReqPayload body;
        if (!reader.get32(&body.requested_gen)
            || !reader.get64(&body.pid_clue)
            || !reader.get64(&body.start_time_hint_utc_ms)
            || !reader.getBytes(body.instance_token)) {
            return false;
        }
        message->body = body;
        break;
    }
    case MsgType::HelloAck: {
        HelloAckPayload body;
        if (!reader.get32(&body.confirmed_gen)
            || !reader.get64(&body.pid_clue)
            || !reader.get64(&body.start_time_hint_utc_ms)
            || !reader.getBytes(body.instance_token)) {
            return false;
        }
        message->body = body;
        break;
    }
    case MsgType::ErrorNack: {
        ErrorNackPayload body;
        std::uint16_t error = 0;
        std::uint8_t rejected = 0;
        if (!reader.get16(&error) || !reader.get8(&rejected)
            || !reader.get32(&body.detail_value)) {
            return false;
        }
        body.error_code = static_cast<ErrorCode>(error);
        body.rejected_type = static_cast<MsgType>(rejected);
        message->body = body;
        break;
    }
    case MsgType::HeartbeatBatch: {
        HeartbeatBatchPayload body;
        std::uint32_t count = 0;
        if (!reader.get64(&body.real_send_utc_ms)
            || !reader.get64(&body.monotonic_send_ms)
            || !reader.get64(&body.process_time_ms)
            || !reader.get32(&body.speed_multiplier_centi)
            || !reader.get32(&body.global_control_version)
            || !reader.get32(&count)) {
            return false;
        }
        for (std::uint32_t index = 0; index < count; ++index) {
            HeartbeatItem item;
            if (!readHeartbeatItem(&reader, &item)) {
                return false;
            }
            body.items.push_back(item);
        }
        message->body = body;
        break;
    }
    case MsgType::CmdRequest: {
        CmdRequestPayload body;
        std::uint8_t scope = 0;
        std::uint8_t command = 0;
        std::uint32_t parameterSize = 0;
        if (!reader.get64(&body.cmd_id)
            || !reader.get8(&scope)
            || !reader.get32(&body.device_id)
            || !reader.get8(&command)
            || !reader.get32(&parameterSize)) {
            return false;
        }
        body.target_scope = static_cast<CommandScope>(scope);
        body.cmd_type = static_cast<CommandType>(command);
        if (parameterSize > reader.remaining()
            || reader.remaining() - parameterSize < body.param_digest.size()) {
            return false;
        }
        body.params.resize(parameterSize);
        if (!reader.getBytes(body.params) || !reader.getBytes(body.param_digest)) {
            return false;
        }
        message->body = body;
        break;
    }
    case MsgType::CmdAck: {
        CmdAckPayload body;
        std::uint8_t status = 0;
        if (!reader.get64(&body.cmd_id)
            || !reader.get8(&status)
            || !reader.get32(&body.applied_device_version)
            || !reader.get32(&body.applied_global_control_version)
            || !readEvidence(&reader, &body.evidence)) {
            return false;
        }
        body.exec_status = static_cast<CommandExecStatus>(status);
        if (body.cmd_id != body.evidence.cmd_id
            || body.exec_status != body.evidence.exec_status) {
            return false;
        }
        message->body = body;
        break;
    }
    case MsgType::CmdQueryReq: {
        CmdQueryReqPayload body;
        if (!reader.get64(&body.cmd_id)
            || !readBatchId(&reader, &body.run_batch_id)) {
            return false;
        }
        message->body = body;
        break;
    }
    case MsgType::CmdQueryResp: {
        CmdQueryRespPayload body;
        std::uint8_t status = 0;
        if (!reader.get64(&body.cmd_id)
            || !reader.get8(&status)
            || !reader.get64(&body.oldest_retained_cmd_id)
            || !readEvidence(&reader, &body.evidence)) {
            return false;
        }
        body.query_status = static_cast<CmdQueryStatus>(status);
        if (body.query_status == CmdQueryStatus::Found
            && body.cmd_id != body.evidence.cmd_id) {
            return false;
        }
        message->body = body;
        break;
    }
    case MsgType::ShutdownNotice: {
        ShutdownNoticePayload body;
        std::uint8_t reason = 0;
        if (!reader.get8(&reason) || !reader.get64(&body.shutdown_utc_ms)) {
            return false;
        }
        body.reason = static_cast<ShutdownReason>(reason);
        message->body = body;
        break;
    }
    case MsgType::FreshSnapshot: {
        FreshSnapshotPayload body;
        std::uint32_t count = 0;
        if (!readChunk(&reader, &body.chunk)
            || !reader.get32(&count)) {
            return false;
        }
        for (std::uint32_t index = 0; index < count; ++index) {
            FreshSnapshotItem item;
            if (!readFreshSnapshotItem(&reader, &item)
                || !validateFreshSnapshotItem(item).ok) {
                return false;
            }
            body.items.push_back(item);
        }
        message->body = body;
        break;
    }
    case MsgType::TelemetryBatch:
    case MsgType::BackfillBatch: {
        ChunkHeader chunk;
        std::uint32_t count = 0;
        if (!readChunk(&reader, &chunk) || !reader.get32(&count)) {
            return false;
        }
        if (type == MsgType::TelemetryBatch) {
            TelemetryBatchPayload body;
            body.chunk = chunk;
            for (std::uint32_t index = 0; index < count; ++index) {
                TelemetrySample sample;
                if (!readSample(&reader, &sample)) {
                    return false;
                }
                body.samples.push_back(sample);
            }
            message->body = body;
        } else {
            BackfillBatchPayload body;
            body.chunk = chunk;
            for (std::uint32_t index = 0; index < count; ++index) {
                TelemetrySample sample;
                if (!readSample(&reader, &sample)) {
                    return false;
                }
                body.samples.push_back(sample);
            }
            message->body = body;
        }
        break;
    }
    case MsgType::TelemetryGapNotice: {
        TelemetryGapNoticePayload body;
        std::uint8_t reason = 0;
        if (!readBatchId(&reader, &body.run_batch_id)
            || !reader.get32(&body.device_id)
            || !reader.get64(&body.missing_seq_from)
            || !reader.get64(&body.missing_seq_to)
            || !reader.get8(&reason)
            || !reader.get32(&body.dropped_count)) {
            return false;
        }
        body.reason = static_cast<GapReason>(reason);
        message->body = body;
        break;
    }
    default:
        return false;
    }
    return reader.atEnd();
}

std::size_t computeMaxSamplesPerFrame(std::size_t fixedBytes,
                                      std::size_t sampleBytes,
                                      ChannelRole role)
{
    if (sampleBytes == 0) {
        return 0;
    }
    const std::size_t frameLimit = maxFrameBytes(role);
    if (frameLimit < kFrameHeaderBytes + kFrameTrailerBytes) {
        return 0;
    }
    const std::size_t maxPayload =
        frameLimit - kFrameHeaderBytes - kFrameTrailerBytes;
    if (fixedBytes >= maxPayload) {
        return 0;
    }
    return (maxPayload - fixedBytes) / sampleBytes;
}

std::vector<Frame> FrameDecoder::push(std::span<const std::uint8_t> bytes)
{
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
    std::vector<Frame> frames;
    while (true) {
        if (buffer_.size() < kFrameHeaderBytes) {
            break;
        }
        Frame frame;
        std::size_t consumed = 0;
        std::string detail;
        const DecodeError error = decodeFrame(buffer_, &frame, &consumed, &detail);
        if (error == DecodeError::NeedMoreData) {
            break;
        }
        const std::size_t safeConsumed = consumed == 0 ? 1 : consumed;
        if (error == DecodeError::None) {
            frames.push_back(frame);
        } else {
            issues_.push_back({error, 0, detail});
        }
        buffer_.erase(buffer_.begin(),
                      buffer_.begin() + std::min(safeConsumed, buffer_.size()));
    }
    return frames;
}

const std::vector<DecodeIssue> &FrameDecoder::issues() const
{
    return issues_;
}

void FrameDecoder::clearIssues()
{
    issues_.clear();
}

void FrameDecoder::reset()
{
    buffer_.clear();
    issues_.clear();
}

} // namespace fdm::common

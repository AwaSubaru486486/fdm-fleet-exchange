#pragma once

#include "protocol.h"
#include "models.h"

#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace fdm::common {

void appendLe16(std::vector<std::uint8_t> *out, std::uint16_t value);
void appendLe32(std::vector<std::uint8_t> *out, std::uint32_t value);
void appendLe64(std::vector<std::uint8_t> *out, std::uint64_t value);
bool readLe16(std::span<const std::uint8_t> bytes, std::size_t offset,
              std::uint16_t *value);
bool readLe32(std::span<const std::uint8_t> bytes, std::size_t offset,
              std::uint32_t *value);
bool readLe64(std::span<const std::uint8_t> bytes, std::size_t offset,
              std::uint64_t *value);

// Legacy offline fixture wrapper only. Its extra type byte is never sent.
struct Message {
    MsgType type = MsgType::HelloReq;
    std::vector<std::uint8_t> payload;
};

std::vector<std::uint8_t> encodeMessage(const Message &message);
bool decodeMessage(std::span<const std::uint8_t> bytes, Message *message);

using MessageBody = std::variant<
    HelloReqPayload, HelloAckPayload, ErrorNackPayload,
    HeartbeatBatchPayload, CmdRequestPayload, CmdAckPayload,
    CmdQueryReqPayload, CmdQueryRespPayload, ShutdownNoticePayload,
    FreshSnapshotPayload, TelemetryBatchPayload,
    TelemetryGapNoticePayload, BackfillBatchPayload>;

struct TypedMessage {
    MsgType type = MsgType::HelloReq;
    MessageBody body = HelloReqPayload {};
};

// Inject/Clear: 4 bytes, InsertJob: 20, CancelJob: 8, SetSpeedMultiplier: 4.
std::vector<std::uint8_t> encodeCommandParams(CommandType type, const CommandParams &params);
bool decodeCommandParams(CommandType type, std::span<const std::uint8_t> bytes,
                         CommandParams *params);
// u8 scope | u32 device_id | u8 type | u32 params_len | params. No cmd_id or digest.
std::vector<std::uint8_t> encodeCanonicalCommandDigestInput(const CmdRequestPayload &request);

std::vector<std::uint8_t> encodeTypedMessage(const TypedMessage &message);
bool decodeTypedMessage(MsgType type, std::span<const std::uint8_t> bytes,
                        TypedMessage *message);
bool validateFrameAndBody(const FrameHeader &header, const TypedMessage &message,
                          ChannelRole boundSocketRole);

// API v1 wire widths for payload budgets. Fixed bytes include the count
// or length prefix, and exclude the frame header and CRC.
constexpr std::size_t kHeartbeatBatchFixedBytes = 3 * 8 + 3 * 4;
constexpr std::size_t kHeartbeatItemWireBytes = 4 + 1 + 4 + 8 + 4 + 1;
constexpr std::size_t kCmdRequestFixedBytes = 8 + 1 + 4 + 1 + 4 + 32;
constexpr std::size_t kChunkBatchFixedBytes = 16 + 4 + 4 + 4;
constexpr std::size_t kTelemetrySampleWireBytes = 103;
constexpr std::size_t kFreshSnapshotItemWireBytes =
    kHeartbeatItemWireBytes + kTelemetrySampleWireBytes + 8;

std::size_t computeMaxSamplesPerFrame(std::size_t fixedBytes,
                                      std::size_t sampleBytes,
                                      ChannelRole role = ChannelRole::Data);

struct FrameEvent {
    Frame frame; // Valid only if issue.error == DecodeError::None.
    DecodeIssue issue;
    bool disconnect = false;
};

class FrameDecoder {
public:
    // Offline diagnostics: slide one byte after an untrusted length.
    std::vector<Frame> push(std::span<const std::uint8_t> bytes);
    // TCP: process events in order. Disconnect on BadLength and reset only
    // for a new socket. On DATA, report via live CTRL or local log.
    std::vector<FrameEvent> pushOnline(std::span<const std::uint8_t> bytes);
    bool stopped() const { return stopped_; }
    const std::vector<DecodeIssue> &issues() const;
    void clearIssues();
    void reset();

private:
    std::vector<FrameEvent> parse(std::span<const std::uint8_t> bytes, bool online);
    std::vector<std::uint8_t> buffer_;
    std::vector<DecodeIssue> issues_;
    std::uint64_t offset_ = 0;
    bool in_bad_magic_ = false;
    bool stopped_ = false;
};

} // namespace fdm::common

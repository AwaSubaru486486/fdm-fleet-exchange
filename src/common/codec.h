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

std::vector<std::uint8_t> encodeTypedMessage(const TypedMessage &message);
bool decodeTypedMessage(MsgType type, std::span<const std::uint8_t> bytes,
                        TypedMessage *message);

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

class FrameDecoder {
public:
    std::vector<Frame> push(std::span<const std::uint8_t> bytes);
    const std::vector<DecodeIssue> &issues() const;
    void clearIssues();
    void reset();

private:
    std::vector<std::uint8_t> buffer_;
    std::vector<DecodeIssue> issues_;
};

} // namespace fdm::common

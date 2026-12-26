#pragma once

#include "types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace fdm::common {

struct FrameHeader {
    std::array<std::uint8_t, 4> magic = kFrameMagic; // [0..3]
    std::uint8_t proto_major = kProtocolMajor; // [4]
    std::uint8_t proto_minor = kProtocolMinor; // [5]
    ChannelRole channel_role = ChannelRole::Ctrl; // [6]
    MsgType msg_type = MsgType::HelloReq; // [7]
    std::uint16_t flags = 0; // [8..9], little-endian
    std::uint16_t reserved = 0; // [10..11], little-endian and must be zero
    // RFC 9562 network-order UUID bytes. Never copy a native Windows GUID.
    BatchId run_batch_id {}; // [12..27]
    std::uint32_t channel_gen = 0; // [28..31], little-endian
    std::uint32_t payload_len = 0; // [32..35], little-endian
    std::uint64_t channel_seq = 0; // [36..43], little-endian
};

struct Frame {
    FrameHeader header;
    std::vector<std::uint8_t> payload;
    std::uint32_t crc = 0;
};

enum class DecodeError : std::uint8_t {
    None = 0,
    NeedMoreData,
    BadMagic,
    BadVersion,
    BadLength,
    InvalidFlagsOrReserved,
    ChannelRoleMismatch,
    BadCrc,
    UnsupportedMessage
};

struct DecodeIssue {
    DecodeError error = DecodeError::None;
    std::uint64_t offset = 0; // Absolute byte offset since reset().
    std::string detail;
    bool has_message_type = false;
    MsgType received_type = MsgType::ErrorNack;
};

// Invalid roles have no channel limit. Callers must reject the role before
// applying a payload bound so an invalid byte cannot be misreported as DATA.
std::uint32_t maxFrameBytes(ChannelRole role);
bool validateHeader(const FrameHeader &header, std::string *detail = nullptr);
// Low-level raw frame for fixtures and diagnostics (can have an empty body).
std::vector<std::uint8_t> encodeFrame(const Frame &frame);
// Wire path: encodeFrame(header, encodeTypedMessage(message)). Never prepend
// another message type. An empty or inconsistent typed payload is rejected.
std::vector<std::uint8_t> encodeFrame(const FrameHeader &header,
                                      const std::vector<std::uint8_t> &payload);
DecodeError decodeFrame(std::span<const std::uint8_t> bytes,
                        Frame *frame,
                        std::size_t *consumed,
                        std::string *detail = nullptr);
bool shouldEmitErrorNack(MsgType receivedType, DecodeError error);
std::string describeFrame(const FrameHeader &header);

} // namespace fdm::common

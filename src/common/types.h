#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace fdm::common {

using BatchId = std::array<std::uint8_t, 16>;
using CommandDigest = std::array<std::uint8_t, 32>;

// Both TCP channels use one listener. HELLO identifies the socket role.
inline constexpr char kDefaultListenHost[] = "127.0.0.1";
constexpr std::uint16_t kDefaultListenPort = 18420;
inline constexpr char kConfigArg[] = "--config";
inline constexpr char kPortArg[] = "--port";
inline constexpr char kInstanceArg[] = "--instance";

enum class ChannelRole : std::uint8_t {
    Ctrl = 1,
    Data = 2
};

enum class MsgType : std::uint8_t {
    HelloReq = 1,
    HelloAck = 2,
    ErrorNack = 3,
    HeartbeatBatch = 10,
    CmdRequest = 11,
    CmdAck = 12,
    CmdQueryReq = 13,
    CmdQueryResp = 14,
    ShutdownNotice = 15,
    FreshSnapshot = 20,
    TelemetryBatch = 21,
    TelemetryGapNotice = 22,
    BackfillBatch = 23
};

enum class ErrorCode : std::uint16_t {
    None = 0,
    BadVersion = 1,
    BadLength = 2,
    BadCrc = 3,
    OldGeneration = 4,
    OldBatch = 5,
    UnsupportedMessage = 6,
    ChannelRoleMismatch = 7,
    InvalidFlagsOrReserved = 8,
    QueueOverflow = 9,
    InvalidPayload = 10
};

enum class DeviceState : std::uint8_t {
    Offline = 0,
    Idle = 1,
    Printing = 2,
    Paused = 3,
    Fault = 4,
    Stopping = 5
};

enum class FaultBit : std::uint32_t {
    None = 0,
    HotendOverTemperature = 1u << 0,
    BedOverTemperature = 1u << 1,
    NozzleClog = 1u << 2,
    FilamentRunout = 1u << 3,
    HeaterFailure = 1u << 4,
    MotorStall = 1u << 5
};

enum class AlarmSeverity : std::uint8_t {
    Info = 0,
    Warning = 1,
    Critical = 2
};

enum class CommandScope : std::uint8_t {
    SingleDevice = 1,
    Task = 2,
    Fleet = 3
};

enum class CommandType : std::uint8_t {
    InjectFault = 1,
    ClearFault = 2,
    InsertJob = 3,
    CancelJob = 4,
    SetSpeedMultiplier = 5
};

enum class CommandExecStatus : std::uint8_t {
    Accepted = 0,
    Executed = 1,
    RejectedConflict = 2,
    RejectedInvalid = 3,
    DuplicateReplay = 4,
    Unknown = 5,
    Expired = 6
};

enum class CmdQueryStatus : std::uint8_t {
    Found = 0,
    NotFoundInBatch = 1,
    EvidenceExpired = 2
};

enum class FieldStatus : std::uint8_t {
    Valid = 0,
    Missing = 1,
    Invalid = 2,
    NotApplicable = 3
};

enum class TelemetryFieldIndex : std::uint8_t {
    HotendTemperature = 0,
    BedTemperature = 1,
    HeaterPower = 2,
    FanSpeedCentiPct = 3,
    FeedRate = 4,
    MaterialFlow = 5,
    CurrentLayer = 6,
    TotalLayers = 7,
    Progress = 8,
    RemainingTime = 9,
    RemainingFilament = 10,
    ConsumedDelta = 11,
    JobId = 12,
    DeviceState = 13,
    FaultMask = 14,
    Count = 15
};

enum class GapReason : std::uint8_t {
    Backpressure = 1,
    CorruptFrame = 2,
    Reconnect = 3,
    QueueLimit = 4
};

enum class ShutdownReason : std::uint8_t {
    Normal = 1,
    Fault = 2,
    Restart = 3
};

constexpr std::uint8_t kProtocolMajor = 1;
constexpr std::uint8_t kProtocolMinor = 0;
constexpr std::size_t kFrameHeaderBytes = 44;
constexpr std::size_t kFrameTrailerBytes = 4;
constexpr std::uint32_t kMaxCtrlFrameBytes = 65536;
constexpr std::uint32_t kMaxDataFrameBytes = 262144;
constexpr std::size_t kMaxStateSummaryBytes = 1024;
constexpr std::uint32_t kMaxMaterialFlowMgPerMin = 100000u;
constexpr std::uint32_t kMaxFilamentSampleDtMs = 3600000u;

// Low-byte bits are mandatory semantics. High-byte bits are optional hints.
constexpr std::uint16_t kFlagAckRequired = 0x0001;
constexpr std::uint16_t kFlagChunked = 0x0002;
constexpr std::uint16_t kKnownMandatoryFlags =
    kFlagAckRequired | kFlagChunked;
constexpr std::uint16_t kKnownOptionalFlags = 0x0100;

// Candidate starting points. M2 measurements must calibrate these values.
constexpr std::uint32_t kCandidateMaxInFlightBytes = 4u * 1024u * 1024u;
// Candidate starting point for the bounded telemetry queue. M2 measurements
// must calibrate this value before it becomes a production limit.
constexpr std::uint32_t kCandidateMaxQueueBytes = kCandidateMaxInFlightBytes;
constexpr std::uint32_t kCandidateMaxQueueAgeMs = 5000;
// The byte and age limits evict the oldest telemetry at whichever limit hits
// first.
constexpr std::size_t kCandidateCommandEvidenceCapacity = 4096;

// Candidate reassembly limits, to be calibrated at M2. The storage budgets
// cover all pending sets in one reassembler, not each set separately.
constexpr std::uint32_t kCandidateMaxChunkCount = 512;
constexpr std::size_t kCandidateMaxPendingChunkSets = 64;
constexpr std::size_t kCandidateMaxReassemblyBytes = 4u * 1024u * 1024u;
constexpr std::size_t kCandidateMaxSnapshotItems = 4096;
constexpr std::size_t kCandidateMaxPendingSamples = 32768;

// REQ-B01c mandatory fault bits. Bits above bit 5 are reserved in API v1.
constexpr std::uint32_t kValidFaultMask = 0x3Fu;

constexpr std::array<std::uint8_t, 4> kFrameMagic = {
    0x46, 0x44, 0x4d, 0x31
};

constexpr bool isKnownFlags(std::uint16_t flags)
{
    const std::uint16_t unknownMandatory =
        static_cast<std::uint16_t>(flags & 0x00ffu & ~kKnownMandatoryFlags);
    return unknownMandatory == 0;
}

constexpr bool isMessageForRole(MsgType type, ChannelRole role)
{
    if (type == MsgType::HelloReq || type == MsgType::HelloAck
        || type == MsgType::ErrorNack) {
        return true;
    }
    if (role == ChannelRole::Ctrl) {
        return type == MsgType::HeartbeatBatch
            || type == MsgType::CmdRequest
            || type == MsgType::CmdAck
            || type == MsgType::CmdQueryReq
            || type == MsgType::CmdQueryResp
            || type == MsgType::ShutdownNotice;
    }
    if (role == ChannelRole::Data) {
        return type == MsgType::FreshSnapshot
            || type == MsgType::TelemetryBatch
            || type == MsgType::TelemetryGapNotice
            || type == MsgType::BackfillBatch;
    }
    return false;
}

constexpr std::uint32_t faultMask(FaultBit bit)
{
    return static_cast<std::uint32_t>(bit);
}

constexpr bool isValidFaultMask(std::uint32_t mask)
{
    return (mask & ~kValidFaultMask) == 0;
}

} // namespace fdm::common

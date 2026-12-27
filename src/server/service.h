#pragma once

#include "alarms.h"
#include "contract_state.h"
#include "heartbeat_history.h"
#include "observers.h"
#include "runtime.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <deque>
#include <set>

namespace fdm::server {

inline std::uint64_t utcNow()
{
    return QDateTime::currentMSecsSinceEpoch();
}

using ReceiptCallback = std::function<void(PersistReceipt)>;
using CommandCallback = std::function<void(CommandDispatchRecord)>;

struct StopRequest {
    BatchId batch {};
    std::uint32_t generation = 0;
    qint64 deadline = 0;
    bool draining = false;

    bool waiting() const { return generation != 0 && !draining; }
    bool active() const { return generation != 0; }
};

struct Peer {
    QTcpSocket *socket = nullptr;
    FrameDecoder decoder;
    ChannelRole role = ChannelRole::Ctrl;
    BatchId batch {};
    std::uint32_t generation = 0;
    std::uint64_t sent = 0;
    bool send(const TypedMessage &message);
};

struct Device {
    DeviceVisualState state;
    HeartbeatHistory coverage;
    struct PendingHistory {
        DeviceVisualState original;
        qint64 deadline;
    };
    std::deque<PendingHistory> pendingHistory;
    std::map<std::uint64_t, std::uint64_t> gaps;
    std::uint64_t liveStart = 0;
    std::uint64_t lastBeat = 0;
    bool seenValidBeat = false;
    bool timeoutReported = false;

    bool awaitingFirstBeat() const { return !seenValidBeat && !timeoutReported; }
};

class Service : public QObject {
public:
    Service(IDataRepository &repository, Options options, Observers &observers);
    ~Service() override;
    void restore();
    bool start(FleetInitConfig config);
    bool recover();
    void stop();
    void shutdown();
    void updateRule(AlarmRule rule, ReceiptCallback done);
    void acknowledge(const BatchId &batch, std::uint64_t event, ReceiptCallback done);
    void dispatch(std::uint64_t id, CmdRequestPayload intent, CommandCallback done);

    Observers &observers;
    ConsoleHealthState health;

private:
    using CommandKey = std::pair<BatchId, std::uint64_t>;
    using TaskKey = std::tuple<BatchId, std::uint32_t, std::uint64_t>;
    struct Numbers {
        std::uint64_t command = 0;
        std::uint64_t job = 0;
        std::map<std::uint32_t, std::uint64_t> lastLive;
    };

    void changeHealth(std::string detail = {});
    void publishVisual(const Device &device);
    void checkHeartbeat(Device &device, std::uint64_t now);
    void degraded(std::string reason = {});
    void save(std::function<PersistReceipt(IDataRepository &)> operation, ReceiptCallback done = {});
    void saveAlarms();
    void archive(const DeviceVisualState &state);
    bool resolvePendingMatch(Device &device, const DeviceVisualState &original);
    void archiveHistory(Device &device, const DeviceVisualState &original);
    void classifyAndArchive(const Device &device, DeviceVisualState copy);
    void flushHistory(Device &device, bool all);
    void flushHistory(bool all);
    void terminal(const TaskTerminalRecord &task);
    PersistReceipt commitTerminal(IDataRepository &repo, const TaskTerminalRecord &task);
    void initializeRules();
    void saveNextRule();
    void check();
    void cancelStop();
    void drainStop();
    void finishShutdown();
    void newPeer();
    void receive(Peer &peer);
    void disconnected(Peer &peer);
    bool hello(Peer &peer, const FrameHeader &header, const HelloReqPayload &request);
    void selectBatch(const BatchId &batch);
    void stale();
    void message(Peer &peer, const TypedMessage &msg);
    void heartbeat(const HeartbeatBatchPayload &body);
    void snapshot(const FreshSnapshotPayload &body);
    void sample(TelemetrySample sample, SampleSource source);
    void gap(std::uint32_t device, std::uint64_t from, std::uint64_t until);
    void consumeGaps(Device &device);
    bool sendCtrl(const TypedMessage &message);
    void restoreCommands(const std::vector<CommandDispatchRecord> &pending,
                         const std::vector<CommandDispatchRecord> &all);
    void reconcile();
    void conclude(CommandDispatchRecord record, const CommandStateEvidence *evidence);
    void acceptAck(const CmdAckPayload &body);
    void acceptQuery(const CmdQueryRespPayload &body);

    IDataRepository &repo_;
    ProcessGuard process_;
    QThread writerThread_;
    QObject *writer_ = nullptr;
    std::size_t outstanding_ = 0;
    bool closing_ = false;
    bool restored_ = false;
    bool rulesReady_ = false;
    std::string storageError_;
    StopRequest stop_;
    FleetInitConfig config_;
    QTcpServer *listener_;
    QTimer *timer_;
    QTimer *historyTimer_;
    QElapsedTimer clock_;
    ChannelSessionTracker sessions_;
    FreshSnapshotReassembler snapshots_;
    SampleBatchReassembler samples_;
    std::map<QTcpSocket *, Peer> peers_;
    Peer *ctrl_ = nullptr;
    Peer *data_ = nullptr;
    std::set<BatchId> retired_;
    BatchId token_ {};
    std::map<std::uint32_t, Device> devices_;
    AlarmBook alarms_;
    struct RuleUpdate {
        AlarmRule rule;
        ReceiptCallback done;
    };
    std::deque<RuleUpdate> ruleUpdates_;
    // Initialized once during restore, then owned exclusively by the writer.
    std::set<TaskKey> recordedTasks_;
    std::map<CommandKey, CommandDispatchRecord> pending_;
    std::set<std::uint64_t> queried_;
    std::map<BatchId, Numbers> numbers_;
};

} // namespace fdm::server

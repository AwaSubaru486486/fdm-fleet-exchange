#pragma once

#include "runtime.h"
#include "codec.h"

#include <QTemporaryDir>
#include <QSemaphore>
#include <QTcpSocket>
#include <QtTest>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>

namespace fdm::server::test {

inline constexpr BatchId batchA {1};
inline constexpr BatchId batchB {2};
inline constexpr BatchId instance {7};
using Life = CommandLifecycle;
using Phase = AlarmPhase;
using State = SimulatorProcessState;

struct Repository : IDataRepository {
    mutable std::mutex lock;
    std::vector<DeviceVisualState> rows;
    std::vector<AlarmRecord> events;
    std::vector<AlarmRecord> changes;
    std::vector<AlarmRule> limits;
    std::vector<CommandDispatchRecord> records;
    std::vector<TaskTerminalRecord> jobs;
    std::atomic_bool failRulesRead = false, failAlarmRead = false, failSave = false;
    std::atomic_bool failIntent = false, failResult = false, failAck = false;
    std::atomic_int delay = 0, delayIntent = 0, saves = 0;
    std::atomic_int failReadAt = 0, failSaveAt = 0, conflicts = 0, writes = 0;
    std::atomic_bool prematureSuccess = false, blockRule = false, blockTask = false;
    QSemaphore writeEntered, allowWrite;
    mutable std::atomic_int pendingReads = 0, fullReads = 0;

    std::vector<DeviceVisualState> history(const HistoryQueryFilter & = {}) const override;
    std::vector<AlarmRecord> alarms(const HistoryQueryFilter & = {}) const override;
    std::vector<AlarmRule> rules() const override;
    std::vector<CommandDispatchRecord> commands(const HistoryQueryFilter & = {}) const override;
    std::vector<TaskTerminalRecord> tasks(const HistoryQueryFilter & = {}) const override;
    StatsSummary statistics(const HistoryQueryFilter &) const override { return {}; }
    bool exportHistory(const HistoryQueryFilter &, const std::string &) const override { return false; }
    PersistReceipt commit(const DeviceVisualState &row) override;
    PersistReceipt commit(const AlarmRecord &record) override;
    PersistReceipt commit(const TaskTerminalRecord &task) override;
    PersistReceipt commit(const CommandDispatchRecord &record) override;
    PersistReceipt saveRule(const AlarmRule &rule) override;
    void close() override {}
};

struct Wire {
    QTcpSocket socket;
    FrameDecoder decoder;
    FrameHeader header;
    std::deque<TypedMessage> messages;
    bool connectTo(quint16 port, ChannelRole role, std::uint32_t gen, BatchId batch = batchA);
    bool send(const TypedMessage &msg, bool split = false);
    bool read(MsgType type, int timeout = 1500);
    bool hello(BatchId token = instance, quint64 hint = 0);
    bool beat(std::vector<std::uint32_t> ids = {1, 2}, std::uint32_t speed = 100,
              std::uint64_t last = 0, std::uint64_t sent = 0);
    bool backfill(const std::vector<TelemetrySample> &rows);
    bool snapshot(std::vector<std::uint32_t> ids = {1, 2}, std::uint64_t last = 0,
                  ChunkHeader chunk = {{1}, 0, 1});
    bool live(const std::vector<TelemetrySample> &rows, ChunkHeader chunk = {{2}, 0, 1});
};

quint16 freePort();
FleetInitConfig fleet();
TelemetrySample reading(std::uint64_t sequence, std::uint64_t time, int hot = 23000,
                        std::uint32_t device = 1);
CmdRequestPayload insertJob(std::uint64_t placeholder = 1);
CmdAckPayload executed(std::uint64_t cmd, std::uint32_t version = 10);

struct Fixture {
    QTemporaryDir directory {QDir::currentPath() + "/srv-test-XXXXXX"};
    Repository repo;
    Options options;
    FleetInitConfig config = fleet();
    std::mutex lock;
    ConsoleHealthState healthState;
    std::map<std::uint32_t, DeviceVisualState> states;
    std::vector<CommandDispatchRecord> results;
    std::atomic_int notifications = 0, launches = 0;
    Wire ctrl, data;
    std::unique_ptr<IConsoleController> controller;

    Fixture();
    void create();
    bool start();
    bool connectBoth();
    ConsoleHealthState health();
    DeviceVisualState view(std::uint32_t id = 1);
    std::vector<CommandDispatchRecord> outcomes();
};

class ServerTests : public QObject {
    Q_OBJECT
private slots:
    void channelsAndSnapshot();
    void generationsAndGaps();
    void halfDisconnectAndSlowWriter();
    void observers();
    void reentrantDetach_data();
    void reentrantDetach();
    void diagnosticFrames();
    void futureGaps();
    void backfillCoverage();
    void completionSources_data();
    void completionSources();
    void completionRecovery();
    void shortExcursion_data();
    void shortExcursion();
    void suppression_data();
    void suppression();
    void realReminderRestart();
    void ruleBoundaryAndMissing();
    void failedAcknowledgement();
    void lowMaterialAndCompletion();
    void editLowMaterial();
    void dispatchAndArchive();
    void intentFailure();
    void generationChangesDuringCommit();
    void inconsistentAck();
    void reconnectQuery();
    void restartAndBatchChange();
    void restartSuppression();
    void rulesReadFailure();
    void restoreIsolation_data();
    void restoreIsolation();
    void bootstrapRecovery_data();
    void bootstrapRecovery();
    void ruleStructureConflict();
    void acknowledgementBeforeHello();
    void exclusiveRestore();
    void deviceRuleVersions();
    void concurrentRuleVersions();
    void interruptedStart();
    void pendingHistory();
    void snapshotDuringOutage();
    void pendingHistoryDrain_data();
    void pendingHistoryDrain();
    void dataBeforeHeartbeat();
    void heartbeatBeforeData();
    void firstHeartbeatTimeout();
    void firstHeartbeatAfterRestart();
    void lateLiveAfterFirstBeat();
    void firstBeatBoundary();
    void firstHeartbeatDrain_data();
    void firstHeartbeatDrain();
    void configuredDeviceRule();
    void configuredRuleVersions();
    void conflictingRuleEdits();
    void restartDuringRuleUpdate();
    void storedRuleConflict_data();
    void storedRuleConflict();
    void immediateStopClose();
    void unconfirmedStopClose();
    void confirmedExitCode_data();
    void confirmedExitCode();
    void startup();
    void detachedProcess();
    void stopRetryAndTail();
    void stopDeadline();
};

int runPeer(const QStringList &args);

} // namespace fdm::server::test

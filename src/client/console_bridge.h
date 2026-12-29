#pragma once

#include "action_worker.h"
#include "client_models.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>
#include <optional>

namespace fdm::client {

class ConsoleBridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool preview READ preview CONSTANT)
    Q_PROPERTY(QVariantMap previewData READ previewData CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool closing READ closing NOTIFY changed)
    Q_PROPERTY(bool stopping READ stopping NOTIFY changed)
    Q_PROPERTY(bool ruleEditLocked READ ruleEditLocked NOTIFY changed)
    Q_PROPERTY(bool canRetryRulesReload READ canRetryRulesReload NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantMap health READ health NOTIFY changed)
    Q_PROPERTY(int online READ online NOTIFY changed)
    Q_PROPERTY(int inFlightRevision READ inFlightRevision NOTIFY changed)
    Q_PROPERTY(QVariantMap results READ results NOTIFY resultsChanged)
    Q_PROPERTY(QAbstractItemModel *devices READ devices CONSTANT)
    Q_PROPERTY(QAbstractItemModel *curve READ curve CONSTANT)
    Q_PROPERTY(QAbstractItemModel *commands READ commands CONSTANT)
    Q_PROPERTY(QAbstractItemModel *alarms READ alarms CONSTANT)
    Q_PROPERTY(QAbstractItemModel *rules READ rules CONSTANT)
    Q_PROPERTY(int expandedZone READ expandedZone NOTIFY selectionChanged)
    Q_PROPERTY(unsigned selectedDevice READ selectedDevice NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap commandTarget READ commandTarget NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap confirmation READ confirmation NOTIFY confirmationChanged)

public:
    ConsoleBridge(const ClientOptions &options, Factories factories);
    ~ConsoleBridge() override;
    void begin();
    bool preview() const { return preview_; }
    Q_INVOKABLE qint64 elapsedMs() const { return uiClock_.elapsed(); }
    QVariantMap previewData() const;
    bool ready() const { return startup_.ready && !closing_; }
    bool busy() const { return busy_ || stopping_ || pendingAction_.has_value(); }
    bool closing() const { return closing_; }
    bool stopping() const { return stopping_; }
    bool ruleEditLocked() const { return ruleEdit_ != RuleEdit::Idle; }
    bool canRetryRulesReload() const { return ruleEdit_ == RuleEdit::Failed && !closing_; }
    QString message() const { return message_; }
    QVariantMap health() const;
    int online() const { return devices_.online(); }
    int inFlightRevision() const { return inFlightRevision_; }
    Q_INVOKABLE bool commandInFlight(unsigned device, int cmdType,
                                     const QString &detail = QString()) const;
    QVariantMap results() const { return results_; }
    FleetDeviceModel *devices() { return &devices_; }
    DeviceCurveModel *curve() { return &devices_.curve; }
    CommandModel *commands() { return &commands_; }
    AlarmModel *alarms() { return &alarms_; }
    RuleModel *rules() { return &rules_; }
    const common::ConsoleHealthState &snapshot() const { return health_; }

    int expandedZone() const { return expandedZone_; }
    unsigned selectedDevice() const { return selectedDevice_; }
    QVariantMap commandTarget() const;
    QVariantMap confirmation() const { return confirmation_; }
    Q_INVOKABLE bool selectDevice(unsigned id);
    Q_INVOKABLE bool setExpandedZone(int zone);
    Q_INVOKABLE bool requestStop();
    Q_INVOKABLE bool requestInjectFault(const QVariantMap &target, unsigned bit);
    Q_INVOKABLE bool requestClearFault(const QVariantMap &target, unsigned bit);
    Q_INVOKABLE bool requestInsertJob(const QVariantMap &target, unsigned layers, unsigned seconds, unsigned mg);
    Q_INVOKABLE bool requestCancelJob(const QVariantMap &target, const QString &jobId);
    Q_INVOKABLE bool resolveConfirmation(const QString &ticket, bool accepted);
    Q_INVOKABLE bool queryAlarmHistory(const QString &batchId, const QString &eventId);
    Q_INVOKABLE void printShift(QObject *page);
    Q_INVOKABLE bool exportPreview(const QUrl &destination, const QString &kind,
                                   const QVariantList &rows);

    Q_INVOKABLE bool startSimulator();
    Q_INVOKABLE bool recoverSimulator();
    // Trusted C++ callers (including the supervised self-test) have no UI.
    // Only the target-checked request methods above are exposed to QML.
    bool stopSimulator();
    bool injectFault(unsigned device, unsigned bit);
    bool clearFault(unsigned device, unsigned bit);
    bool insertJob(unsigned device, unsigned layers, unsigned seconds, unsigned mg);
    bool cancelJob(unsigned device, const QString &jobId);
    Q_INVOKABLE bool setSpeed(unsigned multiplier);
    Q_INVOKABLE bool acknowledge(const QString &batchId, const QString &eventId);
    Q_INVOKABLE bool updateRule(const QString &ruleId, unsigned device, const QVariantMap &changes);
    Q_INVOKABLE bool retryRulesReload();
    Q_INVOKABLE bool query(const QString &name, const QVariantMap &filter);
    Q_INVOKABLE bool freezeHistory(const QString &generation);
    Q_INVOKABLE bool exportFrozenHistory(const QString &generation, const QUrl &destination);
    Q_INVOKABLE void discardFrozenHistory() { frozenHistory_.clear(); }
    bool exportHistory(const QVariantMap &filter, const QString &path);
    Q_INVOKABLE bool exportAlarmsCsv(const QVariantMap &filter, const QString &path);
    Q_INVOKABLE void setExtensionVisible(bool visible);
    Q_INVOKABLE void requestExit();

signals:
    void changed();
    void selectionChanged();
    void confirmationChanged();
    void resultsChanged();
    void initialized();
    void closed();
    void closeError(const QString &message);

private:
    void refresh();
    void actionFinished(const ActionReply &reply);
    bool send(Action action);
    bool dispatch(common::CommandType type, unsigned device, common::CommandParams params);
    bool reject(const QString &reason);
    void acceptResult(const QueryResult &result);
    bool request(QueryKind kind, const QVariantMap &filter, const QString &path = {});
    bool enqueue(QueryKind kind, common::HistoryQueryFilter filter,
                 const QString &path = {}, bool background = false, bool ruleReadback = false,
                 QVariantList frozenHistory = {});
    void reloadRules();
    void poll();
    void invalidateExtension();
    unsigned checkedDevice(const QVariantMap &target);
    void dismissConfirmation();
    struct InFlightKey {
        common::BatchId batch {};
        unsigned device = 0;
        common::CommandType type = common::CommandType::InjectFault;
        std::uint64_t detail = 0;
        auto operator<=>(const InFlightKey &) const = default;
    };
    struct InFlightGuard {
        std::uint64_t requestId = 0;
        std::uint64_t cmdId = 0;
        std::uint32_t expectedDeviceVersion = 0;
        std::uint32_t expectedGlobalVersion = 0;
        unsigned expectedSpeed = 0;
        std::uint64_t receiptRevision = 0;
        std::uint64_t submittedRevision = 0;
        std::uint64_t assignedJob = 0;
        bool verificationNotified = false;
        bool executed = false;
    };
    static InFlightKey makeInFlightKey(const common::BatchId &batch,
                                       const common::CmdRequestPayload &command);
    bool updateInFlight(const common::CommandDispatchRecord &record);
    bool pruneInFlight();

    Inbox inbox_;
    ActionWorker worker_;
    QTimer timer_;
    FleetDeviceModel devices_;
    CommandModel commands_;
    AlarmModel alarms_;
    RuleModel rules_;
    common::ConsoleHealthState health_;
    Startup startup_;
    QString message_ = "正在连接数据仓库";
    bool started_ = false;
    const bool preview_;
    bool closing_ = false;
    bool busy_ = true;
    bool stopping_ = false;
    common::BatchId stoppingBatch_ {};
    QElapsedTimer stopClock_;
    QElapsedTimer uiClock_;
    quint64 nextRequest_ = 0;
    int expandedZone_ = -1;
    unsigned selectedDevice_ = 0;
    std::optional<Action> pendingAction_;
    QVariantMap confirmation_;
    quint64 nextTicket_ = 0;
    std::map<InFlightKey, InFlightGuard> inFlight_;
    int inFlightRevision_ = 0;
    bool manualNoticePending_ = false;

    QVariantMap results_;
    QVariantMap frozenHistory_;
    common::BatchId lastExtensionBatch_ {};
    QVariantMap lastExtensionDetails_;
    QVariantMap lastExtensionMeta_;
    quint64 generation_ = 0;
    std::map<QueryKind, quint64> pending_;
    enum class RuleEdit { Idle, Submitting, Reading, Failed };
    RuleEdit ruleEdit_ = RuleEdit::Idle;
    std::optional<common::AlarmRule> submittedRule_; // Start reloads the whole table without an edit target.
    quint64 ruleReadGeneration_ = 0;
    common::HistoryQueryFilter alarmFilter_;
    bool alarmsDirty_ = false;
    bool alarmPollingPaused_ = false;
    QElapsedTimer alarmClock_;
    bool extensionVisible_ = false;
    QElapsedTimer extensionClock_;
    int extensionInterval_ = 2000;
};

} // namespace fdm::client

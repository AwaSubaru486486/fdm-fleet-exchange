#pragma once

#include "console_bridge.h"

#include <QSemaphore>
#include <QTemporaryDir>

namespace client_test {
using namespace fdm::client;
using namespace fdm::common;

struct FakeState {
    enum Mode { Data, Empty, Failure };
    ConsoleHealthState initial;
    std::optional<ConsoleHealthState> followupHealth;
    std::function<void(const DeviceVisualState &)> visual;
    std::function<void(const ConsoleHealthState &)> health;
    std::function<void(const CommandDispatchRecord &)> command;
    std::function<void(CommandDispatchRecord &)> onReceipt;
    bool startResult = true;
    bool seedOverrideOnStart = false;
    bool recoverResult = false;
    bool stoppedSinceSnapshot = false;
    std::atomic<int> newBatches = 0;
    bool withExtension = false;
    bool slowClose = false;
    bool deferDetach = false;
    bool throwOnCommandObserver = false;
    bool slowRepository = false;
    QSemaphore creatingRepository;
    std::atomic<int> starts = 0, stops = 0, recoveries = 0, dispatches = 0;
    std::atomic<int> alarmReads = 0, reports = 0, exports = 0, edits = 0, acks = 0;
    std::atomic<int> reportDelay = 0;
    std::atomic<Mode> mode = Data;
    std::atomic_bool holdHistory = false, holdExport = false, holdAlarms = false;
    std::atomic_bool holdRules = false, failRules = false, omitOverrides = false;
    std::atomic<int> ruleReads = 0;
    std::atomic_bool wrongThread = false;
    QSemaphore readEntered, resumeRead, resumeDetach, detachEntered;
    QString reportJson;
    QString database;
    unsigned startedPort = 0;
    QStringList trace;
    HistoryQueryFilter lastHistory, lastAlarms, lastReport;
    std::vector<DeviceVisualState> historyData;
    std::vector<std::pair<BatchId, std::uint64_t>> acknowledgements;
    std::map<std::pair<std::uint64_t, unsigned>, AlarmRule> ruleTable;
    QThread *actionThread = nullptr;
    QThread *queryThread = nullptr;
    std::mutex mutex;

    FakeState();
    AlarmRule storedRule(unsigned device);
    void note(const QString &event, bool query = false);
    QStringList events();
    Factories factories();
    static QString validReport(const BatchId &batch);
};

struct Session {
    QTemporaryDir dir;
    ClientOptions options;
    FakeState fake;
    std::unique_ptr<ConsoleBridge> ui;
    bool initialized = false;
    bool closed = false;

    Session();
    ~Session();
    void begin();
    void finish();
    QVariantMap result(const QString &name) const;
};

} // namespace client_test

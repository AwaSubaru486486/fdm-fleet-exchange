#pragma once

#include "inbox.h"
#include "query_worker.h"

#include <atomic>
#include <optional>

namespace fdm::client {

// Only the executable supplies the real factories. Standalone tests inject
// independent implementations of the same public contracts.
struct Factories {
    std::function<std::unique_ptr<common::IDataRepository>(const std::string &)> repository;
    std::function<std::unique_ptr<common::IConsoleController>(common::IDataRepository &)> controller;
    std::function<std::unique_ptr<common::IExtensionProvider>()> extension;
};

enum class ActionKind { Start, Recover, Stop, Dispatch, UpdateRule, Acknowledge };

struct Action {
    ActionKind kind = ActionKind::Start;
    common::BatchId batch {};
    common::CmdRequestPayload command;
    common::AlarmRule rule;
    quint64 eventId = 0;
    quint64 requestId = 0;
    quint64 jobId = 0;
};

common::CmdRequestPayload makeCommand(common::CommandType type, unsigned device,
                                      common::CommandParams parameters);

struct Startup {
    bool canRead = false;
    bool ready = false;
    bool hasExtension = false;
    bool listenAttempted = false;
    QString message;
};

struct ActionReply {
    ActionKind kind;
    bool accepted = false;
    QString message;
    bool listenAttempted = false;
};

class ActionWorker final : public QThread {
    Q_OBJECT
public:
    ActionWorker(ClientOptions options, Factories factories, Inbox &inbox);
    void submit(Action action);
    void requestClose();
    QueryWorker queries;

signals:
    void initialized(const fdm::client::Startup &state);
    void replied(const fdm::client::ActionReply &reply);
    void closeError(const QString &error);

private:
    void run() override;
    void initialize(Startup &startup);
    bool startOnce(const Action &action);
    void execute(const Action &action);
    void check(const Action &action) const;
    void shutdown();

    ClientOptions options_;
    Factories factories_;
    Inbox &inbox_;
    common::FleetInitConfig config_;
    common::ConsoleHealthState initialHealth_;
    bool listenAttempted_ = false;
    std::unique_ptr<common::IDataRepository> repo_;
    std::unique_ptr<common::IConsoleController> controller_;
    std::unique_ptr<common::IExtensionProvider> extension_;
    std::optional<Action> pending_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::atomic_bool closing_ = false;
};

} // namespace fdm::client

Q_DECLARE_METATYPE(fdm::client::Startup)
Q_DECLARE_METATYPE(fdm::client::ActionReply)

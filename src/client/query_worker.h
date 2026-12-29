#pragma once

#include "client_options.h"

#include <QThread>
#include <QVariantMap>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace fdm::client {

enum class QueryKind { History, Alarms, Rules, Commands, Tasks, Statistics,
                       ExportHistory, ExportAlarms, Extension };

QString queryName(QueryKind kind);
bool isExport(QueryKind kind);
common::HistoryQueryFilter boundedHistory(common::HistoryQueryFilter filter);

struct QueryRequest {
    QueryKind kind = QueryKind::History;
    quint64 generation = 0;
    common::HistoryQueryFilter filter;
    QString path;
    bool background = false;
    QVariantList frozenHistory = {};
};

struct QueryResult {
    QueryRequest request;
    QVariantList rows;
    std::vector<common::AlarmRule> rules;
    QVariantMap details;
    QString error;
    qint64 elapsedMs = 0;
};

void checkExportPath(const ClientOptions &options, const QString &path);
void exportHistoryCsv(const ClientOptions &options, const QVariantList &rows, const QString &path);
void exportAlarmsCsv(const ClientOptions &options, const common::IDataReadRepository &repo,
                     const common::HistoryQueryFilter &filter, const QString &path);
QVariantMap parseReport(const std::string &json, const common::HistoryQueryFilter &filter,
                        const std::vector<common::FleetDeviceConfig> &devices);

class QueryWorker final : public QThread {
    Q_OBJECT
public:
    explicit QueryWorker(ClientOptions options);
    void begin(const common::IDataReadRepository &repo, const common::IExtensionProvider *provider,
               const std::vector<common::FleetDeviceConfig> &devices);
    void submit(QueryRequest request);
    void cancelExtension();
    void closeAdmission();
    void drainAndStop();

signals:
    void completed(const fdm::client::QueryResult &result);

private:
    void run() override;
    void read(QueryResult &result) const;

    ClientOptions options_;
    const common::IDataReadRepository *repo_ = nullptr;
    const common::IExtensionProvider *provider_ = nullptr;
    std::vector<common::FleetDeviceConfig> devices_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<QueryRequest> queue_;
    enum class Phase { Open, AwaitingDetach, Draining };
    Phase phase_ = Phase::Open;
};

} // namespace fdm::client

Q_DECLARE_METATYPE(fdm::client::QueryResult)

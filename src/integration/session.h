#pragma once

#include "console_contracts.h"

#include <QDebug>
#include <QDir>
#include <QtCore/qtestsupport_core.h>
#include <stdexcept>

namespace wave {

using namespace fdm::common;

// 工程补充：断言抛给本用例的入口，栈展开时仍先解绑回调、关闭两个工厂对象。
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error( \
    std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #condition); } while (false)

template<class... Args>
void log(QString line, const Args &...values)
{
    ((line = line.arg(values)), ...);
    qInfo().noquote() << line;
}

QString argument(const QString &name);
unsigned launchedProcesses();
QString batchHex(const BatchId &batch);
void printSample(const QString &origin, const DeviceVisualState &state);
DeviceVisualState findSample(const std::vector<DeviceVisualState> &rows, std::uint64_t seq);
CmdRequestPayload intent(CommandType type, const CommandParams &params);
CmdRequestPayload insertJob(std::uint32_t layers = 60);
std::uint64_t jobId(const CommandDispatchRecord &record);

class SimHandle {
public:
    SimHandle() = default;
    SimHandle(const SimHandle &) = delete;
    SimHandle &operator=(const SimHandle &) = delete;
    ~SimHandle();
    void bind(qint64 pid);
    bool alive() const;
    unsigned exitCode() const;
    qint64 pid = 0;
    quint64 creation = 0;

private:
    void *handle_ = nullptr;
};

class Session {
public:
    Session();
    ~Session();
    void open();
    void start(bool expectDegradation = false);
    void stop(bool expectDegradation = false);
    void close();
    void waitReady(bool expectDegradation = false);
    HistoryQueryFilter filter() const;
    CommandDispatchRecord send(const CmdRequestPayload &request);
    CommandDispatchRecord result(const CommandDispatchRecord &sent);
    CommandDispatchRecord execute(const CmdRequestPayload &request);
    DeviceVisualState live(const std::function<bool(const TelemetrySample &)> &accept);

    const QDir directory {argument("--data-dir")};
    const QString database = directory.filePath("history.sqlite");
    const QString instance = argument("--instance");
    const QString marker = directory.filePath("runtime_simulator_" + instance + ".json");
    FleetInitConfig config;
    SimHandle process;
    std::unique_ptr<IDataRepository> repo;
    std::unique_ptr<IConsoleController> controller;
    ConsoleHealthState health;
    std::vector<DeviceVisualState> visuals;
    std::vector<CommandDispatchRecord> receipts;

private:
    bool sawDegradation_ = false;
    std::unique_ptr<QObject> inbox_;
    std::uint64_t nextRequest_ = 1000;
};

} // namespace wave

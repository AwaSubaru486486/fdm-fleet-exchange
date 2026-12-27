#include "session.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtCore/qt_windows.h>
#include <algorithm>

namespace wave {

unsigned launchedProcesses()
{
    // 当前用例 Job 的累计值也包括迅速退出的子进程，比仅核对存活 PID 更严格。
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info {};
    CHECK(QueryInformationJobObject(nullptr, JobObjectBasicAccountingInformation,
                                    &info, sizeof(info), nullptr));
    return info.TotalProcesses;
}

SimHandle::~SimHandle()
{
    if (handle_) {
        CloseHandle(handle_);
    }
}

void SimHandle::bind(qint64 id)
{
    CHECK(id > 0 && id <= MAXDWORD);
    if (handle_) {
        CHECK(!alive() || id == pid);
        CloseHandle(handle_);
    }
    handle_ = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(id));
    CHECK(handle_ && alive());
    wchar_t image[32768];
    DWORD size = 32768;
    CHECK(QueryFullProcessImageNameW(handle_, 0, image, &size));
    const QString actual = QDir::fromNativeSeparators(QString::fromWCharArray(image, size));
    CHECK(actual.compare(argument("--simulator-path"), Qt::CaseInsensitive) == 0);
    FILETIME created, exited, kernel, user;
    CHECK(GetProcessTimes(handle_, &created, &exited, &kernel, &user));
    creation = (quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    pid = id;
}

bool SimHandle::alive() const
{
    CHECK(handle_);
    const auto result = WaitForSingleObject(handle_, 0);
    CHECK(result == WAIT_TIMEOUT || result == WAIT_OBJECT_0);
    return result == WAIT_TIMEOUT;
}

unsigned SimHandle::exitCode() const
{
    DWORD code = STILL_ACTIVE;
    CHECK(!alive() && GetExitCodeProcess(handle_, &code));
    return code;
}

void Session::waitReady(bool expectDegradation)
{
    CHECK(QTest::qWaitFor([&] {
        return health.simulator_state == SimulatorProcessState::RunningVerified
            && health.ctrl_handshake_ready && health.data_handshake_ready
            && health.active_batch_id != BatchId{} && !visuals.empty()
            && visuals.back().run_batch_id == health.active_batch_id
            && !visuals.back().data_stale && !visuals.back().offline;
    }, 9000));
    CHECK(health.storage_degraded == expectDegradation);
    CHECK(health.can_dispatch_command == !expectDegradation);
    CHECK(std::any_of(visuals.begin(), visuals.end(), [&](const DeviceVisualState &state) {
        return state.run_batch_id == health.active_batch_id && state.sample.device_id == 37
            && state.source == SampleSource::Snapshot && !state.data_stale;
    }));
    QFile file(marker);
    CHECK(file.open(QIODevice::ReadOnly));
    const auto record = QJsonDocument::fromJson(file.readAll()).object();
    const auto pid = record["pid"].toString().toLongLong();
    process.bind(pid);
    CHECK(record["creation"].toString().toULongLong() == process.creation);
    CHECK(record["batch"].toString() == batchHex(health.active_batch_id));
    log("ready pid=%1 batch=%2 ctrlGen=%3 dataGen=%4 FreshSnapshot=1 verified=1",
        pid, batchHex(health.active_batch_id), record["ctrlGen"].toInt(), record["dataGen"].toInt());
}

void Session::stop(bool expectDegradation)
{
    CHECK(process.alive() && health.ctrl_handshake_ready);
    controller->stopSimulator();
    CHECK(QTest::qWaitFor([&] {
        return health.simulator_state == SimulatorProcessState::Stopped && !process.alive()
            && !health.ctrl_handshake_ready && !health.data_handshake_ready;
    }, 6000));
    CHECK(process.exitCode() == 0 && !health.can_recover_simulator);
    CHECK(sawDegradation_ == expectDegradation);
    log("stop pid=%1 state=Stopped exit=0 degraded=%2", process.pid, int(sawDegradation_));
}

} // namespace wave

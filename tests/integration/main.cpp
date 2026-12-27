#include "session.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QUuid>
#include <QtCore/qt_windows.h>
#include <cstdio>
#include <iostream>

namespace wave {

void roundTrip();
void motionAndExport();
void alarmsAndRules();
void resume();
void silence();
void halfOpen();
void reconcile();
void failedIntent();
void recovery();
void invalidNotices();
void overflowGap();
void readFailure();
void partialRules();
void observerBarrier();
void boundIdentity();
void backfillCompletion();
void shutdownTail();
void lowFilament();
void onlineTime();
void offlineTime();
void unknownTime();
void exclusiveRestore();
void firstOverrides();
void interruptedStart();
void beforeCoverage();
void snapshotAfterOutage();
void immediateClose();
void confirmedAbnormal();
void dataFirst();
void silentFirst();
void restartFirst();
void concurrentReads();
void configuredOverride();
void legacyOverride();
int exitPeer();

struct Case {
    QString name;
    void (*run)();
};

const Case cases[] = {
    {"roundTrip", roundTrip},
    {"motionAndExport", motionAndExport},
    {"alarmsAndRules", alarmsAndRules},
    {"resume", resume},
    {"silence", silence},
    {"halfOpen", halfOpen},
    {"reconcile", reconcile},
    {"failedIntent", failedIntent},
    {"recovery", recovery},
    {"invalidNotices", invalidNotices},
    {"overflowGap", overflowGap},
    {"readFailure", readFailure},
    {"partialRules", partialRules},
    {"observerBarrier", observerBarrier},
    {"boundIdentity", boundIdentity},
    {"backfillCompletion", backfillCompletion},
    {"shutdownTail", shutdownTail},
    {"lowFilament", lowFilament},
    {"onlineTime", onlineTime},
    {"offlineTime", offlineTime},
    {"unknownTime", unknownTime},
    {"exclusiveRestore", exclusiveRestore},
    {"firstOverrides", firstOverrides},
    {"interruptedStart", interruptedStart},
    {"beforeCoverage", beforeCoverage},
    {"snapshotAfterOutage", snapshotAfterOutage},
    {"immediateClose", immediateClose},
    {"confirmedAbnormal", confirmedAbnormal},
    {"dataFirst", dataFirst},
    {"silentFirst", silentFirst},
    {"restartFirst", restartFirst},
    {"concurrentReads", concurrentReads},
    {"configuredOverride", configuredOverride},
    {"legacyOverride", legacyOverride},
};

// 工程补充：由外层进程持有独立 Windows Job。子宿主等收到 GO 才能启动 02，
// 连 startDetached 的后代也在本用例内。异常或超时时仅此 Job 会被系统收回。
void launch(const Case &test, const QDir &root)
{
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    CHECK(job && SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                         &limits, sizeof(limits)));
    QTcpServer reserved;
    CHECK(reserved.listen(QHostAddress::LocalHost, 0));
    const auto port = reserved.serverPort();
    const QString instance = "w1-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString dir = root.filePath(test.name + "-设备 37");
    CHECK(root.mkdir(QFileInfo(dir).fileName()));
    QProcess worker;
    worker.setProcessChannelMode(QProcess::ForwardedChannels);
    const QString program = test.run == confirmedAbnormal
        ? QCoreApplication::applicationFilePath() : QString(FDM_SIMULATOR_EXE);
    worker.start(QCoreApplication::applicationFilePath(),
                 {"--case", test.name, "--data-dir", dir, "--simulator-path", program,
                  "--instance", instance, "--port", QString::number(port)});
    CHECK(worker.waitForStarted(5000));
    Handle child(OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                             DWORD(worker.processId())), CloseHandle);
    CHECK(child && AssignProcessToJobObject(job.get(), child.get()));
    log("BEGIN case=%1 host=%2 instance=%3 port=%4 dir=%5", test.name, worker.processId(),
        instance, port, dir);
    reserved.close();
    CHECK(worker.write("GO\n") == 3);
    worker.closeWriteChannel();
    CHECK(worker.waitForFinished(60000));
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info {};
    const bool drained = QTest::qWaitFor([&] {
        CHECK(QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation,
                                        &info, sizeof(info), nullptr));
        return info.ActiveProcesses == 0;
    }, 2000);
    log("END case=%1 exit=%2 processes=%3 survivors=%4", test.name, worker.exitCode(),
        info.TotalProcesses, info.ActiveProcesses);
    CHECK(worker.exitStatus() == QProcess::NormalExit && worker.exitCode() == 0);
    CHECK(info.TotalProcesses >= 2 && drained);
}

int run()
{
    const auto args = QCoreApplication::arguments();
    if (args.contains("--config") && args.contains("--instance") && args.contains("--port")) {
        return exitPeer();
    }
    QElapsedTimer timer;
    timer.start();
    if (args.contains("--case")) {
        std::string signal;
        CHECK(std::getline(std::cin, signal) && signal == "GO");
        for (const auto &test : cases) {
            if (test.name == argument("--case")) {
                test.run();
                log("PASS case=%1 elapsed_ms=%2", test.name, timer.elapsed());
                return 0;
            }
        }
        return 2;
    }
    CHECK(args.size() <= 2 && QFileInfo(FDM_SIMULATOR_EXE).isExecutable());
    QTemporaryDir root(QCoreApplication::applicationDirPath() + "/wave1-XXXXXX");
    CHECK(root.isValid());
    root.setAutoRemove(false); // 实测数据库、导出与运行配置留在本次隔离构建目录。
    log("wave1 simulator=%1 evidence=%2", FDM_SIMULATOR_EXE, root.path());
    int passed = 0;
    for (const auto &test : cases) {
        if (args.size() == 1 || test.name == args[1]) {
            launch(test, QDir(root.path()));
            ++passed;
        }
    }
    CHECK(passed > 0);
    log("wave1 passed=%1 elapsed_ms=%2", passed, timer.elapsed());
    return 0;
}

} // namespace wave

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // CTest 通过管道收集日志，Windows 的默认 Qt 调试输出可能不可见或为本地编码。
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &text) {
        const auto line = text.toUtf8() + '\n';
        std::fwrite(line.constData(), 1, size_t(line.size()), stderr);
        std::fflush(stderr);
    });
    try {
        return wave::run();
    } catch (const std::exception &e) {
        qCritical().noquote() << "FAIL" << e.what();
        return 1;
    }
}

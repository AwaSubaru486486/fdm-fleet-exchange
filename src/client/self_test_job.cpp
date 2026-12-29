#include "self_test.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QUuid>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace fdm::client {
#ifdef Q_OS_WIN

using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

static std::wstring jobName(const QString &instance)
{
    return ("Local\\fdm-console-test-" + instance).toStdWString();
}

void verifySelfTestChild(const ClientOptions &options)
{
    if (!options.selfTestChild || !options.port || !QDir::isAbsolutePath(options.directory)) {
        throw std::runtime_error("自检子宿主缺少隔离参数");
    }
    // A command-line flag alone must not enable an unsupervised launch.
    Handle job(OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, jobName(options.instance).c_str()), CloseHandle);
    BOOL member = FALSE;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    if (!job || !IsProcessInJob(GetCurrentProcess(), job.get(), &member) || !member
        || !QueryInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                      &limits, sizeof(limits), nullptr)
        || !(limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE)) {
        throw std::runtime_error("自检子宿主未加入专属 Job，拒绝启动");
    }
}

static std::wstring commandLine(QStringList arguments)
{
    // Paths and fixed flags contain no literal double quotes on Windows.
    // Double trailing backslashes before the closing quote of each argument.
    for (auto &arg : arguments) {
        if (arg.contains('"')) {
            throw std::invalid_argument("自检参数不能包含双引号");
        }
        int trailing = 0;
        while (trailing < arg.size() && arg.at(arg.size() - 1 - trailing) == '\\') {
            ++trailing;
        }
        arg = '"' + arg + QString(trailing, '\\') + '"';
    }
    return arguments.join(' ').toStdWString();
}

static bool waitForEmpty(HANDLE job, JOBOBJECT_BASIC_ACCOUNTING_INFORMATION &info, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    do {
        if (!QueryInformationJobObject(job, JobObjectBasicAccountingInformation,
                                       &info, sizeof(info), nullptr)) {
            return false;
        }
        if (!info.ActiveProcesses) {
            return true;
        }
        QThread::msleep(20);
    } while (clock.elapsed() < timeoutMs);
    return false;
}

int superviseSelfTest(const ClientOptions &options)
{
    if (!options.selfTest || options.selfTestChild) {
        throw std::invalid_argument("自检监督参数无效");
    }
    QTemporaryDir directory(QDir::tempPath() + "/fdm-client-XXXXXX");
    if (!directory.isValid()) {
        throw std::runtime_error("无法创建自检临时目录");
    }
    const QString instance = "client-" + QUuid::createUuid().toString(QUuid::Id128);
    Handle job(CreateJobObjectW(nullptr, jobName(instance).c_str()), CloseHandle);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || GetLastError() == ERROR_ALREADY_EXISTS
        || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        throw std::runtime_error("无法创建独立清场 Job");
    }

    auto line = commandLine(isolatedArguments(options, directory.path(), instance));
    const auto exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process {};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED,
                        nullptr, nullptr, &startup, &process)) {
        throw std::runtime_error("无法创建挂起的自检子宿主");
    }
    Handle child(process.hProcess, CloseHandle);
    Handle thread(process.hThread, CloseHandle);
    if (!AssignProcessToJobObject(job.get(), child.get())) {
        // No child code has run and the job cannot terminate a non-member.
        const DWORD error = GetLastError();
        const bool stopped = TerminateProcess(child.get(), 2)
            && WaitForSingleObject(child.get(), 5000) == WAIT_OBJECT_0;
        QTextStream(stderr) << "JOB_ASSIGN_FAILED error=" << error
                            << " suspended_child_terminated=" << stopped << Qt::endl;
        return 2;
    }

    DWORD code = 2;
    if (ResumeThread(thread.get()) != DWORD(-1)) {
        const DWORD wait = WaitForSingleObject(child.get(), 100000);
        if (wait == WAIT_TIMEOUT) {
            code = 124;
        } else if (wait == WAIT_OBJECT_0 && !GetExitCodeProcess(child.get(), &code)) {
            code = 2;
        }
    }
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info {};
    bool empty = waitForEmpty(job.get(), info, code == 0 ? 2000 : 0);
    if (!empty) {
        QTextStream(stdout) << "CLEANUP=TerminateJobObject ActiveBefore=" << info.ActiveProcesses
                            << " host_exit=" << code << Qt::endl;
        TerminateJobObject(job.get(), 1);
        empty = waitForEmpty(job.get(), info, 5000);
        if (code == 0) {
            code = 1; // a normal run must drain without forced cleanup
        }
    }
    if (!empty) {
        QTextStream(stderr) << "JOB_DRAIN_FAILED ORPHAN_SIMS=unverified" << Qt::endl;
        return code ? int(code) : 1;
    }
    if (code == 0 && info.TotalProcesses < 2) {
        code = 1; // the simulator must actually have joined this job
    }
    QTextStream(stdout) << "JOB TotalProcesses=" << info.TotalProcesses
                        << " ActiveProcesses=" << info.ActiveProcesses << " ORPHAN_SIMS=0"
                        << " exit=" << code << " SELF_TEST=" << (code ? "FAIL" : "PASS") << Qt::endl;
    return int(code);
}

#else
void verifySelfTestChild(const ClientOptions &)
{
    throw std::runtime_error("自检需要 Windows Job");
}

int superviseSelfTest(const ClientOptions &)
{
    throw std::runtime_error("自检需要 Windows Job");
}
#endif

} // namespace fdm::client

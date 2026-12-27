#include "runtime.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace fdm::server {

using State = SimulatorProcessState;

ProcessGuard::ProcessGuard(Options options)
    : options_(std::move(options)), lock_(options_.processPath() + ".lock")
{
    lock_.setStaleLockTime(0);
}

ProcessGuard::~ProcessGuard()
{
    releaseHandle(); // Borrow the process lifetime. Never terminate the simulator.
}

void ProcessGuard::releaseHandle()
{
#ifdef Q_OS_WIN
    if (handle_) {
        CloseHandle(handle_);
    }
#endif
    handle_ = nullptr;
}

bool ProcessGuard::remember(const QString &state)
{
    return remember(state, binding_);
}

bool ProcessGuard::remember(const QString &state, const Binding &binding)
{
    // Store exact creation ticks, not a rounded JSON double or a PID alone.
    const QJsonObject record {
        {"state", state}, {"instance", options_.instance}, {"pid", QString::number(pid_)},
        {"creation", QString::number(creation_)}, {"program", options_.program},
        {"batch", binding.batch}, {"instanceFingerprint", binding.fingerprint},
        {"ctrlGen", qint64(binding.ctrlGen)}, {"dataGen", qint64(binding.dataGen)}
    };
    const QByteArray bytes = QJsonDocument(record).toJson();
    QSaveFile file(options_.processPath());
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool ProcessGuard::acquire()
{
    if (lock_.isLocked()) {
        return true;
    }
    if (!QDir().mkpath(options_.directory) || !lock_.tryLock(0)) {
        return false;
    }
    QFile file(options_.processPath());
    if (!file.exists()) {
        return true;
    }
    state_ = State::LinkLostUnverified;
    if (!file.open(QIODevice::ReadOnly)) {
        return true;
    }
    const QJsonObject record = QJsonDocument::fromJson(file.readAll()).object();
    const QString state = record["state"].toString();
    // Older markers identify the instance through the locked file name.
    if (record.contains("instance") && record["instance"].toString() != options_.instance) {
        return true;
    }
    if (state == "stopped") {
        state_ = State::Stopped;
    } else if (record["program"].toString() == options_.program) {
        if (state == "starting") {
            // Require the exact empty launch record. Missing or malformed
            // identity fields must not turn a damaged binding into a claim.
            pendingStartClaim_ = record["pid"] == QJsonValue("0")
                && record["creation"] == QJsonValue("0")
                && record["batch"] == QJsonValue("")
                && record["instanceFingerprint"] == QJsonValue("")
                && record["ctrlGen"].toInteger(-1) == 0
                && record["dataGen"].toInteger(-1) == 0;
            return true;
        }
        if (state != "started" && state != "exited" && state != "stopping") {
            return true;
        }
        pid_ = record["pid"].toString().toULongLong();
        creation_ = record["creation"].toString().toULongLong();
        if (!pid_ || !creation_) {
            pid_ = creation_ = 0;
            return true;
        }
        binding_.batch = record["batch"].toString();
        binding_.fingerprint = record["instanceFingerprint"].toString();
        binding_.ctrlGen = record["ctrlGen"].toInteger();
        binding_.dataGen = record["dataGen"].toInteger();
        normal_ = state == "stopping";
        if (state == "exited") {
            state_ = State::CrashedExited;
        } else {
            openIdentity(pid_, creation_, 0);
        }
    }
    return true;
}

bool ProcessGuard::openIdentity(quint64 pid, quint64 expectedCreation, quint64 hintMs)
{
#ifdef Q_OS_WIN
    if (pid == 0 || pid > MAXDWORD) {
        return false;
    }
    HANDLE candidate = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                   FALSE, static_cast<DWORD>(pid));
    if (!candidate) {
        // Access denied cannot establish exit. A previously verified PID that
        // no longer exists can, even when the console was closed at exit.
        if (expectedCreation && GetLastError() == ERROR_INVALID_PARAMETER && !normal_) {
            state_ = State::CrashedExited;
            remember("exited");
        }
        return false;
    }
    FILETIME created, exited, kernel, user;
    wchar_t path[32768];
    DWORD size = 32768;
    if (!GetProcessTimes(candidate, &created, &exited, &kernel, &user)
        || !QueryFullProcessImageNameW(candidate, 0, path, &size)) {
        CloseHandle(candidate);
        return false;
    }
    const quint64 ticks = (quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    const quint64 utcMs = ticks / 10000 - 11644473600000ULL;
    const quint64 delta = utcMs > hintMs ? utcMs - hintMs : hintMs - utcMs;
    const QString image = QDir::fromNativeSeparators(QString::fromWCharArray(path, size));
    const QString expected = QDir::cleanPath(QDir::fromNativeSeparators(options_.program));
    // The simulator's application-level start hint may follow OS creation.
    // Across restarts require an exact match of the previously captured ticks.
    if ((expectedCreation && ticks != expectedCreation) || (hintMs && delta > 5000)
        || (pendingStartClaim_ && WaitForSingleObject(candidate, 0) != WAIT_TIMEOUT)
        || expected.compare(image, Qt::CaseInsensitive) != 0) {
        CloseHandle(candidate);
        return false;
    }
    releaseHandle();
    handle_ = candidate;
    pid_ = pid;
    creation_ = ticks;
    state_ = State::RunningVerified;
    return true;
#else
    Q_UNUSED(pid)
    Q_UNUSED(expectedCreation)
    Q_UNUSED(hintMs)
    return false;
#endif
}

SimulatorProcessState ProcessGuard::poll(bool draining)
{
    // A buffered confirmation can arrive after we already observed exit.
    bool exited = normal_ && state_ == State::CrashedExited && exitCode_ == 0;
#ifdef Q_OS_WIN
    if (handle_) {
        const DWORD result = WaitForSingleObject(handle_, 0);
        if (result == WAIT_OBJECT_0) {
            if (!exitCode_) {
                DWORD code = 0;
                if (!GetExitCodeProcess(handle_, &code)) {
                    releaseHandle();
                    state_ = State::LinkLostUnverified;
                    return state_;
                }
                exitCode_ = code;
            }
            exited = true;
        } else if (result != WAIT_TIMEOUT) {
            state_ = State::LinkLostUnverified;
        }
    }
#endif
    if (exited) {
        // Keep the signaled handle and the "stopping" marker until the
        // service has consumed DATA and received every archive receipt.
        if (draining) {
            return State::LinkLostUnverified;
        }
        releaseHandle();
        state_ = normal_ && exitCode_ == 0 ? State::Stopped : State::CrashedExited;
        remember(state_ == State::Stopped ? "stopped" : "exited");
    }
    return state_;
}

bool ProcessGuard::start(quint16 port, bool recovery)
{
    const State required = recovery ? State::CrashedExited : State::Stopped;
    if (!lock_.isLocked() || poll() != required || handle_) {
        return false;
    }
    // A console crash in the middle of launch leaves a conservative marker.
    // A subsequent console must first wait for the existing peer to reconnect.
    pid_ = creation_ = 0;
    binding_ = {};
    normal_ = false;
    exitCode_.reset();
    if (!remember("starting")) {
        return false;
    }
    const QStringList args {kConfigArg, options_.configPath(), kPortArg,
                            QString::number(port), kInstanceArg, options_.instance};
    qint64 pid = 0;
    if (!options_.launch(options_.program, args, &pid)) {
        remember("stopped");
        state_ = State::Stopped;
        return false;
    }
    state_ = State::LinkLostUnverified;
    if (pid > 0) {
        pid_ = pid;
        openIdentity(pid_, 0, 0);
    }
    remember("started");
    return true;
}

bool ProcessGuard::bind(const HelloReqPayload &hello, const BatchId &batch, ChannelRole role,
                        bool repeated)
{
    if (normal_ || state_ == State::Stopped || state_ == State::CrashedExited
        || (!pendingStartClaim_ && (!pid_ || hello.pid_clue != pid_))) {
        return false;
    }
    const auto &token = hello.instance_token;
    const QByteArray bytes(reinterpret_cast<const char *>(token.data()), token.size());
    if (pendingStartClaim_ && (repeated || !hello.start_time_hint_utc_ms
        || bytes != QCryptographicHash::hash(options_.instance.toUtf8(),
                                             QCryptographicHash::Sha256).left(16))) {
        return false;
    }
    const QString fingerprint = QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    const QString batchId = QString::fromLatin1(
        QByteArray(reinterpret_cast<const char *>(batch.data()), batch.size()).toHex());
    // This binding belongs to the OS identity, even before the new console
    // has an active batch. Only start() after a verified exit can clear it.
    if ((!binding_.batch.isEmpty() && batchId != binding_.batch)
        || (!binding_.fingerprint.isEmpty() && fingerprint != binding_.fingerprint)) {
        return false;
    }
    Binding next = binding_;
    auto &previous = role == ChannelRole::Ctrl ? next.ctrlGen : next.dataGen;
    if (repeated ? hello.requested_gen != previous : hello.requested_gen <= previous) {
        return false;
    }
    if (!openIdentity(hello.pid_clue, creation_, hello.start_time_hint_utc_ms)
        || (!pendingStartClaim_ && poll() != State::RunningVerified)) {
        return false;
    }
    if (!repeated) {
        next.batch = batchId;
        next.fingerprint = fingerprint;
        previous = hello.requested_gen;
        if (!remember("started", next)) {
            if (pendingStartClaim_) {
                releaseHandle();
                pid_ = creation_ = 0;
                state_ = State::LinkLostUnverified;
            }
            return false;
        }
        binding_ = std::move(next);
        pendingStartClaim_ = false;
    }
    return true;
}

void ProcessGuard::normalStop()
{
    // A matching CTRL notice proves intent, not process exit. Keep polling
    // the handle until the operating system signals actual termination.
    normal_ = true;
    if (state_ != State::CrashedExited || exitCode_ == 0) {
        remember("stopping");
    }
}

} // namespace fdm::server

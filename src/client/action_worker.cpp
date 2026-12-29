#include "action_worker.h"

#include "codec.h"
#include "command_digest.h"

#include <QDir>
#include <algorithm>
#include <stdexcept>

namespace fdm::client {
using namespace common;
using State = SimulatorProcessState;

CmdRequestPayload makeCommand(CommandType type, unsigned device, CommandParams parameters)
{
    CmdRequestPayload command;
    command.cmd_type = type;
    command.device_id = device;
    if (type == CommandType::SetSpeedMultiplier) {
        command.target_scope = CommandScope::Fleet;
    }
    if (type == CommandType::InsertJob) {
        if (auto *job = std::get_if<InsertJobCommandParams>(&parameters)) {
            job->job_id = 1; // 03 allocates the real number and recomputes the digest.
        }
    }
    command.params = encodeCommandParams(type, parameters);
    command.param_digest = computeCommandParamDigest(command);
    if (command.params.empty() || !verifyCommandParamDigest(command)) {
        throw std::invalid_argument("遥控目标或参数无效");
    }
    return command;
}

ActionWorker::ActionWorker(ClientOptions options, Factories factories, Inbox &inbox)
    : queries(options), options_(std::move(options)), factories_(std::move(factories)), inbox_(inbox)
{
}

void ActionWorker::submit(Action action)
{
    std::lock_guard lock(mutex_);
    if (!closing_) {
        pending_ = std::move(action); // GUI admits one action until replied().
        wake_.notify_one();
    }
}

void ActionWorker::requestClose()
{
    {
        std::lock_guard lock(mutex_);
        if (closing_) {
            return;
        }
        queries.closeAdmission();
        closing_ = true;
        pending_.reset();
    }
    wake_.notify_one();
}

void ActionWorker::initialize(Startup &startup)
{
    if (!QDir().mkpath(options_.directory)) {
        throw std::runtime_error("无法创建数据目录");
    }
    repo_ = factories_.repository(options_.databasePath().toStdString());
    if (!repo_) {
        throw std::runtime_error("数据仓库创建失败");
    }
    if (closing_) {
        return;
    }
    controller_ = factories_.controller(*repo_);
    if (!controller_) {
        throw std::runtime_error("控制器创建失败");
    }
    // Registration may synchronously call back. Never hold the queue or
    // inbox lock across any call to the controller.
    controller_->observe([this](const DeviceVisualState &v) { inbox_.post(v); });
    controller_->observeCommand([this](const CommandDispatchRecord &r) { inbox_.post(r); });
    controller_->observeHealth([this](const ConsoleHealthState &h) { inbox_.post(h); });
    initialHealth_ = inbox_.initialSnapshot();
    if (initialHealth_.storage_degraded) {
        startup.message = "初始存储降级，仅允许查询 " + QString::fromStdString(initialHealth_.status_summary);
        return;
    }
    const bool resume = initialHealth_.simulator_state != State::Stopped;
    config_ = ConfigResolver::load(options_, resume);
    startup.ready = true;
    startup.message = resume ? "运行配置已校验，请显式建立监听或续接" : "已就绪，等待启动";
}

bool ActionWorker::startOnce(const Action &action)
{
    // 03 can discover a normal exit inside startSimulator and start a new
    // batch. Require explicit authorization even for a non-Stopped snapshot.
    if (initialHealth_.simulator_state != State::Stopped
        || inbox_.snapshot().simulator_state != State::Stopped) {
        config_ = ConfigResolver::load(options_, true);
    }
    check(action);
    if (closing_) {
        return false;
    }
    listenAttempted_ = true; // false can still mean that 03 is listening
    return controller_->startSimulator(config_);
}

void ActionWorker::run()
{
    Startup startup;
    try {
        initialize(startup);
        if (startup.ready && options_.autoStart && !options_.selfTest && !closing_) {
            Action start;
            start.kind = ActionKind::Start;
            start.batch = initialHealth_.active_batch_id;
            const bool started = startOnce(start);
            startup.message = started ? "已请求启动或续接，请查看健康状态"
                                      : "启动或续接未确认，请查看监听与进程状态";
        }
    } catch (const std::exception &e) {
        startup.ready = false;
        startup.message = QString::fromUtf8(e.what());
    } catch (...) {
        startup.ready = false;
        startup.message = "控制台初始化异常";
    }
    startup.listenAttempted = listenAttempted_;
    if (repo_ && !closing_) {
        if (factories_.extension && startup.ready) {
            try {
                extension_ = factories_.extension();
            } catch (...) {
                startup.message += "，扩展不可用";
            }
        }
        startup.hasExtension = bool(extension_);
        queries.begin(*repo_, extension_.get(), config_.devices);
        startup.canRead = true;
    }
    emit initialized(startup);
    while (!closing_) {
        Action action;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return closing_ || pending_.has_value(); });
            if (closing_) {
                break;
            }
            action = std::move(*pending_);
            pending_.reset();
        }
        if (startup.ready && !closing_) {
            execute(action);
        }
    }
    shutdown();
}

void ActionWorker::shutdown()
{
    // Each step is independent so even a failing close cannot skip the
    // remaining owners. Normal shutdown is asynchronous for the GUI.
    auto attempt = [this](const char *name, const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &e) {
            emit closeError(QString::fromUtf8(name) + " " + QString::fromUtf8(e.what()));
        } catch (...) {
            emit closeError(QString::fromUtf8(name) + " 异常");
        }
    };
    if (controller_) {
        attempt("解绑设备", [this] { controller_->observe({}); });
        attempt("解绑指令", [this] { controller_->observeCommand({}); });
        attempt("解绑健康", [this] { controller_->observeHealth({}); });
    }
    // Only after the last detach returns may queued exports drain and
    // the reader exit. No borrowed repository or provider may outlive it.
    queries.drainAndStop();
    queries.wait();
    extension_.reset();
    if (controller_) {
        attempt("关闭控制器", [this] { controller_->close(); });
        controller_.reset();
    }
    if (repo_) {
        attempt("关闭仓库", [this] { repo_->close(); });
        repo_.reset();
    }
}

void ActionWorker::check(const Action &action) const
{
    const auto h = inbox_.snapshot();
    // Alarm identity is historical. All other actions target the live batch.
    if (action.kind != ActionKind::Acknowledge && h.active_batch_id != action.batch) {
        throw std::runtime_error("批次已切换，操作已取消");
    }
    if (initialHealth_.storage_degraded || (h.storage_degraded && action.kind != ActionKind::Stop)) {
        throw std::runtime_error("存储降级，拒绝新操作");
    }
    if (action.kind == ActionKind::Stop) {
        if (h.simulator_state == State::Stopped || !h.ctrl_handshake_ready) {
            throw std::runtime_error("模拟器已停止或控制通道未就绪，无法请求停机");
        }
        return;
    }
    if (action.kind == ActionKind::Start && listenAttempted_) {
        throw std::runtime_error("本次主控已请求监听，禁止重复启动");
    }
    if (action.kind == ActionKind::Recover && (!listenAttempted_ || !h.can_recover_simulator)) {
        throw std::runtime_error("请先建立监听并核实异常退出，再显式恢复");
    }
    if (action.kind == ActionKind::Dispatch) {
        if (action.batch == BatchId{} || !h.can_dispatch_command || !h.ctrl_handshake_ready) {
            throw std::runtime_error("当前没有遥控权限或控制通道未就绪");
        }
        if (action.command.cmd_type == CommandType::CancelJob
            && !inbox_.currentJob(action.batch, action.command.device_id, action.jobId)) {
            throw std::runtime_error("目标任务已变化或数据过期，请重新选择");
        }
    }
    const unsigned device = action.kind == ActionKind::UpdateRule
        ? action.rule.device_id : action.command.device_id;
    if (device && std::none_of(config_.devices.begin(), config_.devices.end(),
                               [device](const auto &d) { return d.device_id == device; })) {
        throw std::runtime_error("设备不在当前配置中");
    }
}

void ActionWorker::execute(const Action &action)
{
    ActionReply reply {action.kind, false, {}};
    bool receivedRecord = false;
    try {
        if (action.kind != ActionKind::Start) {
            check(action);
        }
        switch (action.kind) {
        case ActionKind::Start:
            reply.accepted = startOnce(action);
            reply.message = reply.accepted ? "已请求启动或续接，请查看健康状态"
                                           : "启动或续接未确认，请查看监听与进程状态";
            break;
        case ActionKind::Recover:
            reply.accepted = controller_->recoverSimulator();
            reply.message = reply.accepted ? "已请求恢复，等待新批次" : "未恢复，请查看健康状态";
            break;
        case ActionKind::Stop:
            controller_->stopSimulator();
            reply.accepted = true;
            reply.message = "已请求停机，等待确认和数据排空";
            break;
        case ActionKind::Dispatch: {
            const auto record = controller_->dispatch(action.requestId, action.command);
            inbox_.post(record);
            receivedRecord = true;
            reply.accepted = record.lifecycle != CommandLifecycle::NotSent;
            reply.message = QString::fromStdString(record.status_detail);
            if (reply.message.isEmpty()) {
                reply.message = reply.accepted ? "已发送，请查看指令结果" : "指令未发送";
            }
            break;
        }
        case ActionKind::UpdateRule:
        case ActionKind::Acknowledge: {
            const auto receipt = action.kind == ActionKind::UpdateRule
                ? controller_->updateRule(action.rule)
                : controller_->acknowledge(action.batch, action.eventId);
            reply.accepted = receipt.status == ArchiveStatus::Committed;
            reply.message = (reply.accepted ? "已保存 " : "未保存 ") + QString::fromStdString(receipt.detail);
            break;
        }
        }
    } catch (const std::exception &e) {
        reply.message = QString::fromUtf8(e.what());
    } catch (...) {
        reply.message = "执行操作时发生未知异常";
    }
    if (action.kind == ActionKind::Dispatch && !receivedRecord) {
        CommandDispatchRecord rejected;
        rejected.run_batch_id = action.batch;
        rejected.request_id = action.requestId;
        rejected.request = action.command;
        rejected.status_detail = reply.message.toStdString();
        inbox_.post(rejected);
    }
    reply.listenAttempted = listenAttempted_;
    emit replied(reply);
}

} // namespace fdm::client

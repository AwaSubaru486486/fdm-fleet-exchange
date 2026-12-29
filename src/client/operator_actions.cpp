#include "console_bridge.h"
#include "strict_ids.h"

namespace fdm::client {
using namespace common;

namespace {
constexpr int zoneCount = 4;
constexpr unsigned devicesPerZone = 25;

int zoneOf(unsigned device)
{
    return device ? int((device - 1) / devicesPerZone) : -1;
}

} // namespace

bool ConsoleBridge::setExpandedZone(int zone)
{
    if (closing_ || zone < -1 || zone >= zoneCount) {
        return false;
    }
    if (zone == expandedZone_) {
        return true;
    }
    expandedZone_ = zone;
    emit selectionChanged();
    return true;
}

bool ConsoleBridge::selectDevice(unsigned id)
{
    if (closing_ || id > zoneCount * devicesPerZone) {
        return false;
    }
    if (id == selectedDevice_) {
        return true;
    }
    if (id && expandedZone_ >= 0) {
        expandedZone_ = zoneOf(id);
    }
    selectedDevice_ = id;
    devices_.curve.select(id);
    emit selectionChanged();
    return true;
}

QVariantMap ConsoleBridge::commandTarget() const
{
    if (!selectedDevice_ || health_.active_batch_id == BatchId{}) {
        return {};
    }
    return {{"deviceId", selectedDevice_}, {"batchId", batchHex(health_.active_batch_id)}};
}

unsigned ConsoleBridge::checkedDevice(const QVariantMap &target)
{
    const auto id = parseStrictNonZeroU64(target.value("deviceId").toString());
    const auto batch = parseStrictBatchHex(target.value("batchId").toString());
    const auto latest = inbox_.snapshot();
    if (!id || *id > zoneCount * devicesPerZone || !batch
        || *batch != health_.active_batch_id || *batch != latest.active_batch_id) {
        reject("目标设备或批次无效，请重新核对指令");
        return 0;
    }
    if (!ready() || busy()) {
        return 0;
    }
    if (!latest.can_dispatch_command || !latest.ctrl_handshake_ready || latest.storage_degraded) {
        reject("当前无法下发指令");
        return 0;
    }
    return unsigned(*id);
}

bool ConsoleBridge::requestClearFault(const QVariantMap &target, unsigned bit)
{
    const auto id = checkedDevice(target);
    return id && clearFault(id, bit);
}

bool ConsoleBridge::requestInsertJob(const QVariantMap &target, unsigned layers, unsigned seconds,
                                     unsigned mg)
{
    const auto id = checkedDevice(target);
    return id && insertJob(id, layers, seconds, mg);
}

bool ConsoleBridge::requestInjectFault(const QVariantMap &target, unsigned bit)
{
    const auto id = checkedDevice(target);
    return id && injectFault(id, bit);
}

bool ConsoleBridge::requestCancelJob(const QVariantMap &target, const QString &jobId)
{
    const auto id = checkedDevice(target);
    if (!id) {
        return false;
    }
    const auto job = parseStrictNonZeroU64(jobId);
    if (!job || !inbox_.currentJob(health_.active_batch_id, id, *job)) {
        return reject("目标任务已变化或数据过期，请重新选择");
    }
    return cancelJob(id, jobId);
}

bool ConsoleBridge::requestStop()
{
    if (!ready() || busy() || !health().value("canStop").toBool()) {
        return false;
    }
    Action action;
    action.kind = ActionKind::Stop;
    const QString title = "停止模拟器";
    const QString detail = "停止全部设备并结束当前批次？尚未恢复的告警将标记为“批次结束，恢复未知”。";
    action.batch = health_.active_batch_id;
    pendingAction_ = std::move(action);
    confirmation_ = {{"ticket", QString::number(++nextTicket_)}, {"title", title}, {"detail", detail}};
    emit confirmationChanged();
    emit changed();
    return true;
}

void ConsoleBridge::dismissConfirmation()
{
    if (pendingAction_) {
        resolveConfirmation(confirmation_.value("ticket").toString(), false);
    }
}

bool ConsoleBridge::resolveConfirmation(const QString &ticket, bool accepted)
{
    if (!pendingAction_ || ticket != confirmation_.value("ticket").toString()) {
        return false;
    }
    auto action = std::move(*pendingAction_);
    pendingAction_.reset();
    confirmation_.clear();
    bool result = true;
    if (accepted) {
        // The observer can already be ahead of the GUI refresh timer.
        const auto latest = inbox_.snapshot();
        if (action.batch != health_.active_batch_id || action.batch != latest.active_batch_id) {
            result = reject("批次已切换，操作已取消");
        } else if (!latest.ctrl_handshake_ready || latest.simulator_state == SimulatorProcessState::Stopped) {
            result = reject("控制通道未就绪或模拟器已停止");
        } else {
            result = send(std::move(action));
        }
    } else {
        emit changed();
    }
    emit confirmationChanged();
    return result;
}

} // namespace fdm::client

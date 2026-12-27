#include "service.h"

#include "command_digest.h"

#include <algorithm>

namespace fdm::server {

using Life = CommandLifecycle;

void Service::restoreCommands(const std::vector<CommandDispatchRecord> &pending,
                              const std::vector<CommandDispatchRecord> &all)
{
    for (const auto &record : pending) {
        if (record.lifecycle == Life::SentPending) {
            pending_[{record.run_batch_id, record.request.cmd_id}] = record;
        }
    }
    for (const auto &record : all) {
        auto &numbers = numbers_[record.run_batch_id];
        const auto &request = record.request;
        numbers.command = std::max(numbers.command, request.cmd_id);
        CommandParams params;
        if (decodeCommandParams(request.cmd_type, request.params, &params)) {
            if (const auto *job = std::get_if<InsertJobCommandParams>(&params)) {
                numbers.job = std::max(numbers.job, job->job_id);
            } else if (const auto *cancel = std::get_if<CancelJobCommandParams>(&params)) {
                numbers.job = std::max(numbers.job, cancel->job_id);
            }
        }
    }
}

void Service::dispatch(std::uint64_t id, CmdRequestPayload intent, CommandCallback done)
{
    CommandDispatchRecord record;
    record.request_id = id;
    record.run_batch_id = health.active_batch_id;
    record.request = std::move(intent);
    auto &request = record.request;
    request.cmd_id = 0;
    if (!health.can_dispatch_command || !ctrl_) {
        record.status_detail = health.storage_degraded ? "存储降级，无法登记遥控" : "控制通道未就绪";
        done(record);
        return;
    }
    auto &numbers = numbers_[record.run_batch_id];
    CommandParams params;
    if (!decodeCommandParams(request.cmd_type, request.params, &params)
        || numbers.command == UINT64_MAX) {
        record.status_detail = "参数无效或命令号已耗尽";
        done(record);
        return;
    }
    if (request.cmd_type == CommandType::SetSpeedMultiplier) {
        request.target_scope = CommandScope::Fleet;
        request.device_id = 0;
    } else if (!devices_.contains(request.device_id)
               || request.target_scope != CommandScope::SingleDevice) {
        record.status_detail = "设备目标无效";
        done(record);
        return;
    }
    if (auto *insert = std::get_if<InsertJobCommandParams>(&params)) {
        if (numbers.job == UINT64_MAX) {
            record.status_detail = "任务号已耗尽";
            done(record);
            return;
        }
        insert->job_id = ++numbers.job;
        request.params = encodeCommandParams(request.cmd_type, params);
    }
    request.cmd_id = ++numbers.command;
    request.param_digest = computeCommandParamDigest(request);
    record.issued_utc_ms = utcNow();
    record.issued_ctrl_gen = ctrl_->generation;
    record.lifecycle = Life::SentPending;
    save([record](IDataRepository &repo) { return repo.commit(record); },
         [this, record, done](PersistReceipt receipt) mutable {
        record.archive_status = receipt.status;
        if (receipt.status != ArchiveStatus::Committed) {
            record.lifecycle = Life::NotSent;
            record.status_detail = "意图未提交，未发送";
            done(record);
            return;
        }
        // CTRL may have changed while the writer was busy. Never silently
        // redirect a registered command to a different generation or batch.
        if (closing_ || !health.can_dispatch_command || !ctrl_
            || ctrl_->batch != record.run_batch_id || ctrl_->generation != record.issued_ctrl_gen
            || !sendCtrl({MsgType::CmdRequest, record.request})) {
            record.lifecycle = Life::NotSent;
            record.status_detail = "控制通道已变更或写入失败，未发送";
            record.archive_status = ArchiveStatus::Pending;
            save([record](IDataRepository &repo) { return repo.commit(record); },
                 [record, done](PersistReceipt result) mutable {
                record.archive_status = result.status;
                done(record);
            });
            return;
        }
        pending_[{record.run_batch_id, record.request.cmd_id}] = record;
        done(record);
    });
}

void Service::reconcile()
{
    queried_.clear();
    for (const auto &[key, record] : pending_) {
        if (key.first != ctrl_->batch || record.issued_ctrl_gen >= ctrl_->generation) {
            continue;
        }
        const CmdQueryReqPayload query {key.second, key.first};
        if (sendCtrl({MsgType::CmdQueryReq, query})) {
            queried_.insert(key.second);
        }
    }
}

void Service::acceptAck(const CmdAckPayload &ack)
{
    const auto it = pending_.find({ctrl_->batch, ack.cmd_id});
    if (it == pending_.end() || it->second.issued_ctrl_gen != ctrl_->generation
        || ack.evidence.cmd_id != it->second.request.cmd_id
        || ack.evidence.exec_status != ack.exec_status) {
        return;
    }
    const auto record = it->second;
    pending_.erase(it);
    conclude(record, &ack.evidence);
}

void Service::acceptQuery(const CmdQueryRespPayload &response)
{
    const auto it = pending_.find({ctrl_->batch, response.cmd_id});
    if (it == pending_.end() || !queried_.contains(response.cmd_id)
        || it->second.issued_ctrl_gen >= ctrl_->generation) {
        return;
    }
    const bool found = response.query_status == CmdQueryStatus::Found;
    if (found && response.evidence.cmd_id != it->second.request.cmd_id) {
        return;
    }
    const auto record = it->second;
    pending_.erase(it);
    queried_.erase(response.cmd_id);
    conclude(record, found ? &response.evidence : nullptr);
}

void Service::conclude(CommandDispatchRecord record, const CommandStateEvidence *evidence)
{
    record.lifecycle = evidence ? Life::Concluded : Life::UnknownStopped;
    record.has_evidence = evidence != nullptr;
    record.exec_status = evidence ? evidence->exec_status : CommandExecStatus::Unknown;
    record.evidence = evidence ? *evidence : CommandStateEvidence{};
    record.status_detail = evidence ? "已收到执行证据" : "结果未知，停止自动对账";
    record.archive_status = ArchiveStatus::Pending;
    const auto &request = record.request;
    if (request.cmd_type == CommandType::CancelJob && record.exec_status == CommandExecStatus::Executed) {
        CommandParams params;
        if (decodeCommandParams(request.cmd_type, request.params, &params)) {
            terminal({record.run_batch_id, request.device_id,
                      std::get<CancelJobCommandParams>(params).job_id, 0, request.cmd_id,
                      record.evidence.evidence_time_utc_ms, TaskTerminalState::Canceled});
        }
    }
    save([record](IDataRepository &repo) { return repo.commit(record); },
         [this, record](PersistReceipt receipt) mutable {
        // Execution evidence and the archive receipt are independent facts.
        record.archive_status = receipt.status;
        observers.commands.post(this, record);
    });
}

} // namespace fdm::server

#include "session.h"
#include "command_digest.h"

#include <QFileInfo>

namespace wave {

void roundTrip()
{
    Session s;
    s.start();
    const auto filter = s.filter();
    // 新批次的首个合法任务号也可能为 1。先用真实插单和取消占用首号。
    const auto first = jobId(s.execute(insertJob()));
    s.execute(intent(CommandType::CancelJob, CancelJobCommandParams{first}));
    auto placeholder = insertJob();
    placeholder.param_digest = computeCommandParamDigest(placeholder);
    const auto accepted = s.execute(placeholder);
    const auto job = jobId(accepted);
    CHECK(job > first && job != 1);
    CHECK(accepted.request.param_digest != placeholder.param_digest);
    CHECK(verifyCommandParamDigest(accepted.request));
    const auto live = s.live([job](const TelemetrySample &sample) {
        return sample.job_id == job && sample.device_state == DeviceState::Printing
            && sample.filament_consumed_delta_mg > 0;
    });
    CHECK(live.run_batch_id == filter.run_batch_id && !live.data_stale && !live.offline);
    CHECK(live.sample.device_version == accepted.evidence.applied_device_version);
    printSample("observe", live);
    s.stop();
    s.close();

    CHECK(QFileInfo(s.database).size() > 0);
    auto reopened = createDataRepository(s.database.toStdString());
    const auto rows = reopened->history(filter);
    const auto stored = findSample(rows, live.sample.sample_seq);
    printSample("reopen", stored);
    CHECK(stored.run_batch_id == live.run_batch_id && stored.source == SampleSource::Live);
    // TelemetrySample 的默认等号逐成员比较，包括原始时间、接收时间和字段有效位。
    CHECK(stored.sample == live.sample);
    CHECK(stored.active_fault_mask == live.active_fault_mask);
    CHECK(stored.data_stale == live.data_stale && stored.offline == live.offline);
    CHECK(stored.effective_rule_version == live.effective_rule_version);
    CHECK(stored.unacknowledged_count == live.unacknowledged_count);
    CHECK(stored.highest_unacknowledged == live.highest_unacknowledged);
    const auto records = reopened->commands(filter);
    CHECK(records.size() == 3 && records.back().request.cmd_id == accepted.request.cmd_id);
    CHECK(records.back().has_evidence && records.back().evidence == accepted.evidence);
    CHECK(records.back().request.param_digest == accepted.request.param_digest);
    for (const auto &record : records) {
        CHECK(record.lifecycle == CommandLifecycle::Concluded && record.has_evidence);
        CHECK(record.archive_status == ArchiveStatus::Committed);
    }
    log("B05 reopen normal Concluded=3 archive=Committed");
    reopened->close();
    log("history rows=%1 key=(%2,37,%3) placeholder=1 job=%4 digest=recomputed all_fields=equal",
        rows.size(), batchHex(filter.run_batch_id), live.sample.sample_seq, job);
}

} // namespace wave

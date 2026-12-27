#include "rules.h"

#include <QElapsedTimer>
#include <QFile>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <atomic>
#include <future>
#include <latch>
#include <thread>

namespace wave {

namespace {

// 仅在本用例的临时目录操作。辅助连接与 04 的工作连接独立，均在各自所属线程关闭。
void fixture(const Session &s, const std::function<void(QSqlQuery &)> &run)
{
    const auto name = s.instance + "-fixture";
    const auto remove = qScopeGuard([&] { QSqlDatabase::removeDatabase(name); });
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    db.setDatabaseName(s.database);
    CHECK(db.open());
    QSqlQuery query(db);
    run(query);
}

QVariantList commandRow(QSqlQuery &query)
{
    CHECK(query.exec("SELECT * FROM commands") && query.next());
    QVariantList values;
    for (int i = 0; i < query.record().count(); ++i) {
        values.append(query.value(i));
    }
    CHECK(query.value("cmd_id").toString() == "1" && query.value("param_digest").toString() == "abc");
    CHECK(!query.next());
    return values;
}

} // namespace

void readFailure()
{
    Session s;
    s.open();
    CHECK(s.repo->rules().empty() && s.repo->commands({}).empty() && !s.health.storage_degraded);
    s.start();
    const auto f = s.filter();
    const auto pid = s.process.pid;
    const auto first = s.execute(insertJob());
    CHECK(first.request.cmd_id == 1 && s.repo->rules().size() == 6);
    const auto printing = s.live([&](const auto &a) { return a.job_id == jobId(first); });
    s.close();
    CHECK(s.process.alive());
    log("B01 empty rules=0 commands=0 initialized_rules=6 dispatch=1 cmd=1 pid=%1", pid);

    QVariantList damaged;
    fixture(s, [&](QSqlQuery &q) {
        CHECK(q.exec("UPDATE commands SET param_digest='abc' WHERE cmd_id='1'") && q.numRowsAffected() == 1);
        // 保留旧规则作为旁证，令 04 重开后有一张确实为空的规则表。
        CHECK(q.exec("ALTER TABLE rules RENAME TO original_rules"));
        damaged = commandRow(q);
    });
    s.open();
    bool failed = false;
    try {
        (void)s.repo->commands({});
    } catch (const std::runtime_error &) {
        failed = true;
    }
    CHECK(failed && s.health.storage_degraded && !s.health.can_dispatch_command);
    s.start(true);
    CHECK(s.process.pid == pid && s.health.active_batch_id == f.run_batch_id);
    const auto denied = s.controller->dispatch(5001, insertJob());
    CHECK(denied.lifecycle == CommandLifecycle::NotSent && !denied.request.cmd_id);
    const auto readonly = s.live([&](const auto &a) { return a.sample_seq > printing.sample.sample_seq; });
    CHECK(readonly.sample.job_id == jobId(first) && s.repo->rules().empty());
    s.stop(true);
    s.close();
    fixture(s, [&](QSqlQuery &q) {
        CHECK(commandRow(q) == damaged);
        CHECK(q.exec("SELECT COUNT(*) FROM rules") && q.next() && q.value(0).toInt() == 0);
        CHECK(q.exec("SELECT COUNT(*) FROM original_rules") && q.next() && q.value(0).toInt() == 6);
    });
    log("B01 SQLite read=runtime_error degraded=1 dispatch=0 NotSent cmd=0 unchanged_columns=%1 "
        "new_rules=0 old_rules=6 same_batch=1 readonly_n=%2", damaged.size(), readonly.sample.sample_seq);
}

void partialRules()
{
    Session s;
    s.config.devices[0].low_filament_threshold_mg = 410000;
    s.repo = createDataRepository(s.database.toStdString());
    s.close();
    for (const int missing : {2, 4}) {
        fixture(s, [&](QSqlQuery &q) {
            CHECK(q.exec(QString("CREATE TRIGGER fail_rule BEFORE INSERT ON rules "
                                 "WHEN NEW.rule_id='%1' BEGIN SELECT RAISE(ABORT,'fixture'); END").arg(missing)));
        });
        s.start(true);
        const auto rows = s.repo->rules();
        CHECK(int(rows.size()) == missing - 1);
        CHECK(s.controller->dispatch(6000 + missing, insertJob()).request.cmd_id == 0);
        if (missing == 2) {
            auto edited = ruleFor(rows, 1);
            edited.rule_version = 12;
            edited.threshold_value = 31500;
            CHECK(s.repo->saveRule(edited).status == ArchiveStatus::Committed);
        } else {
            const auto preserved = ruleFor(rows, 1);
            CHECK(preserved.rule_version == 12 && preserved.threshold_value == 31500);
        }
        log("B02 failed_rule=%1 persisted=%2 degraded=1 dispatch=0", missing, rows.size());
        s.close();
        fixture(s, [](QSqlQuery &q) { CHECK(q.exec("DROP TRIGGER fail_rule")); });
    }
    for (int pass = 1; pass <= 2; ++pass) {
        s.start();
        const auto rows = s.repo->rules();
        CHECK(rows.size() == 7);
        for (unsigned id = 1; id <= 6; ++id) {
            const auto global = ruleFor(rows, id);
            CHECK(global.rule_version == (id == 1 ? 12u : 1u));
            CHECK(id != 1 || global.threshold_value == 31500);
        }
        const auto local = ruleFor(rows, 5, 37);
        CHECK(local.rule_version == 2 && local.threshold_value == 410000);
        log("B02 reopen=%1 fleet=(1..6,0) preserved=31500/v12 override=(5,37)/v2/410000 dispatch=1", pass);
        if (pass == 2) {
            s.execute(insertJob());
            s.stop();
        }
        s.close();
    }
}

void observerBarrier()
{
    Session s;
    s.start();
    auto rule = ruleFor(s.repo->rules(), 1);
    rule.threshold_value = 28000;
    std::atomic_int calls = 0;
    int atDetach = 0;
    std::atomic_bool committed = false, escaped = false;
    QSemaphore entered, attempting, detached;
    const auto detach = qScopeGuard([&] { s.controller->observe({}); });
    fixture(s, [&](QSqlQuery &q) {
        // 真 SQLite 占住写锁。由真实 Live 回调重入同步 updateRule，等待该锁。
        CHECK(q.exec("BEGIN IMMEDIATE"));
        s.controller->observe([&](const DeviceVisualState &v) {
            if (v.source == SampleSource::Live && ++calls == 1) {
                entered.release();
                committed = s.controller->updateRule(rule).status == ArchiveStatus::Committed;
            }
        });
        CHECK(entered.tryAcquire(1, 3000));
        std::jthread other([&] {
            attempting.release();
            s.controller->observe({});
            escaped = !committed;
            atDetach = calls.load();
            detached.release();
        });
        CHECK(attempting.tryAcquire(1, 1000));
        const bool early = detached.tryAcquire(1, 250);
        CHECK(q.exec("COMMIT"));
        CHECK(!early && detached.tryAcquire(1, 3000) && !escaped && committed);
        CHECK(atDetach >= 1);
    });
    const auto saved = ruleFor(s.repo->rules(), 1);
    CHECK(saved.threshold_value == 28000 && saved.rule_version == rule.rule_version + 1);
    const auto job = jobId(s.execute(insertJob()));
    CHECK(QTest::qWaitFor([&] {
        const auto rows = s.repo->history(s.filter());
        return !rows.empty() && rows.back().sample.job_id == job;
    }));
    s.stop();
    // 同一帧包含多个 Live，在外部解绑发起前可能已有嵌套投递。只以解绑返回为界。
    CHECK(calls == atDetach);
    log("B12 SQLite writer blocked=250ms reentrant updateRule=Committed detach_early=0 "
        "callbacks_at_detach=%1 callbacks_after=0 post_detach_job=%2", atDetach, job);
}

void concurrentReads()
{
    Session s;
    s.start();
    auto active = s.filter();
    auto seed = s.live([](const auto &a) { return a.sample_seq >= 1; });
    // 隔离历史批次，保留真实采样的字段状态，避免后台 Live 改变预期行数。
    seed.run_batch_id[0] ^= 1;
    seed.sample.sample_seq = 1;
    seed.sample.process_time_ms = 500;
    seed.sample.sample_real_utc_ms -= 20000000;
    seed.sample.recv_real_utc_ms = seed.sample.sample_real_utc_ms;
    auto history = active;
    history.run_batch_id = seed.run_batch_id;
    active.device_id = 0; // 当前批次既有 37 号机命令，也有面向全场的调速命令。
    CHECK(s.repo->commit(seed).status == ArchiveStatus::Committed);
    constexpr unsigned count = 20000;
    fixture(s, [&](QSqlQuery &q) {
        CHECK(q.exec("PRAGMA journal_mode") && q.next() && q.value(0).toString() == "wal");
        CHECK(q.exec("PRAGMA table_info(telemetry_samples)"));
        QStringList columns, values;
        while (q.next()) {
            const auto name = q.value(1).toString();
            columns << name;
            if (name == "sample_seq") {
                values << "CAST(n AS TEXT)";
            } else if (name == "process_time_ms") {
                values << "CAST(n * 500 AS TEXT)";
            } else if (name == "sample_real_utc_ms" || name == "recv_real_utc_ms") {
                values << QString("CAST(%1 + (n-1) * 500 AS TEXT)").arg(name);
            } else {
                values << name;
            }
        }
        CHECK(q.prepare(QString("WITH RECURSIVE seq(n) AS (VALUES(2) UNION ALL SELECT n+1 FROM seq WHERE n<%1) "
                                "INSERT INTO telemetry_samples (%2) SELECT %3 FROM telemetry_samples CROSS JOIN seq "
                                "WHERE run_batch_id=? AND device_id=37 AND sample_seq='1'")
                            .arg(count).arg(columns.join(','), values.join(','))));
        q.addBindValue(batchHex(seed.run_batch_id));
        CHECK(q.exec() && q.numRowsAffected() == int(count - 1));
    });
    const auto csv = s.directory.filePath("长读快照.csv");
    CHECK(!QFile::exists(csv));
    auto probe = createDataRepository(s.database.toStdString());
    CHECK(probe->commands(active).empty());
    CHECK(s.repo->statistics(history).observed_ms == (count - 1) * 500);
    for (unsigned pass = 0; pass < 2; ++pass) {
        const auto prior = count + pass;
        const auto command = pass ? intent(CommandType::SetSpeedMultiplier, SetSpeedCommandParams{1000})
                                  : insertJob();
        QElapsedTimer timer;
        timer.start();
        std::latch started(1);
        auto reading = std::async(std::launch::async, [&] {
            started.count_down();
            if (pass) {
                const auto stats = s.repo->statistics(history);
                CHECK(stats.observed_ms == (prior - 1) * 500);
            } else {
                CHECK(s.repo->exportHistory(history, csv.toStdString()));
            }
            return timer.nsecsElapsed();
        });
        started.wait();
        QTest::qWait(10);
        // 写入一个可追踪的后继点。只有长读结果严格停在该点之前，才能证明
        // 快照早于下方真实 dispatch，单靠异步线程已启动或目标文件不存在不足以证明。
        auto marker = seed;
        marker.sample.sample_seq = prior + 1;
        marker.sample.process_time_ms += prior * 500;
        marker.sample.sample_real_utc_ms += prior * 500;
        marker.sample.recv_real_utc_ms = marker.sample.sample_real_utc_ms;
        CHECK(s.repo->commit(marker).status == ArchiveStatus::Committed);
        const auto issued = timer.nsecsElapsed();
        const auto sent = s.send(command);
        const auto returned = timer.nsecsElapsed();
        // 同库独立公共读口立即查一次，避免把同一读队列的等待时间算到写提交里。
        const auto visible = probe->commands(active);
        const auto seen = timer.nsecsElapsed();
        CHECK(visible.size() == pass + 1 && visible.back().request.cmd_id == sent.request.cmd_id);
        CHECK(visible.back().request.device_id == sent.request.device_id);
        CHECK(visible.back().request.param_digest == sent.request.param_digest);
        CHECK(visible.back().archive_status == ArchiveStatus::Committed);
        CHECK(reading.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
        CHECK(pass || !QFile::exists(csv));
        const auto same = s.repo->commands(active);
        CHECK(same.size() == visible.size() && same.back().request.cmd_id == sent.request.cmd_id);
        const auto done = reading.get();
        CHECK(issued < returned && returned <= seen && seen < done && returned - issued < 500000000);
        if (!pass) {
            QFile file(csv);
            CHECK(file.open(QIODevice::ReadOnly));
            CHECK(file.readAll().count('\n') == int(prior + 1) && file.error() == QFile::NoError);
        }
        CHECK(s.repo->statistics(history).observed_ms == prior * 500);
        const auto receipt = s.result(sent);
        CHECK(receipt.evidence.cmd_id == sent.request.cmd_id);
        log("W2-B02 read=%1 snapshot_rows=%2 marker_n=%3 cmd=%4 Committed=1 "
            "dispatch_us=%5 returned_us=%6 visible_us=%7 read_done_us=%8 same_repo_visible=1 ack=Executed",
            pass ? "statistics" : "exportHistory", prior, marker.sample.sample_seq, sent.request.cmd_id,
            (returned - issued) / 1000, returned / 1000, seen / 1000, done / 1000);
    }
    probe->close();
    s.stop();
    s.close();
    auto db = createDataRepository(s.database.toStdString());
    CHECK(db->commands(active).size() == 2 && db->history(history).size() == count + 2);
    db->close();
}

void legacyOverride()
{
    Session s;
    s.config.devices.front().low_filament_threshold_mg = 1999900;
    s.start();
    const auto prior = s.filter();
    const auto job = jobId(s.execute(insertJob()));
    s.live([&](const auto &a) { return a.job_id == job && a.filament_remaining_mg < 1999900; });
    CHECK(QTest::qWaitFor([&] { return s.repo->alarms(prior).size() == 1; }));
    s.stop();
    s.close();

    // 仅在已关闭的本例临时库，把真实 02 产生的规则和事件还原成旧键。
    // 此后对全部规则、事件、命令和采样逐列比较，包括历史提醒锚点。
    const auto contents = [](QSqlQuery &q) {
        QList<QVariantList> rows;
        for (const auto sql : {"SELECT * FROM rules ORDER BY rule_id, device_id",
                               "SELECT * FROM alarms ORDER BY run_batch_id, event_id",
                               "SELECT * FROM commands ORDER BY run_batch_id, cmd_id",
                               "SELECT * FROM telemetry_samples ORDER BY run_batch_id, device_id, sample_seq"}) {
            CHECK(q.exec(sql));
            while (q.next()) {
                QVariantList row;
                for (int i = 0; i < q.record().count(); ++i) {
                    row.append(q.value(i));
                }
                rows.append(row);
            }
        }
        return rows;
    };
    QList<QVariantList> before;
    fixture(s, [&](QSqlQuery &q) {
        CHECK(q.exec("BEGIN IMMEDIATE"));
        for (const auto table : {"rules", "alarms"}) {
            CHECK(q.exec(QString("UPDATE %1 SET rule_id='3705', rule_version=1 "
                                 "WHERE device_id=37 AND rule_id='5' AND rule_version=2").arg(table)));
            CHECK(q.numRowsAffected() == 1);
        }
        CHECK(q.exec("COMMIT"));
        before = contents(q);
    });
    s.open();
    CHECK(s.health.storage_degraded && !s.health.can_dispatch_command);
    s.start(true);
    CHECK(s.health.active_batch_id != prior.run_batch_id);
    CHECK(s.health.status_summary.find("逐机规则冲突") != std::string::npos);
    CHECK(s.health.status_summary.find("3705") != std::string::npos);
    const auto rules = s.repo->rules();
    const auto legacy = ruleFor(rules, 3705, 37);
    CHECK(legacy.rule_version == 1 && legacy.threshold_value == 1999900);
    CHECK(std::none_of(rules.begin(), rules.end(), [](const auto &r) {
        return r.rule_id == 5 && r.device_id == 37;
    }));
    const auto denied = s.controller->dispatch(8101, insertJob());
    CHECK(denied.lifecycle == CommandLifecycle::NotSent && !denied.request.cmd_id);
    const auto edit = s.controller->updateRule(ruleFor(rules, 5));
    CHECK(edit.status == ArchiveStatus::Failed && edit.detail.find("规则未就绪") != std::string::npos);
    const auto old = s.repo->alarms(prior);
    CHECK(old.size() == 1 && old.front().rule_id == 3705 && old.front().rule_version == 1);
    s.live([](const auto &a) { return a.sample_seq >= 2 && !a.job_id; });
    CHECK(s.repo->commands(s.filter()).empty() && s.repo->alarms(s.filter()).empty());
    s.stop(true);
    s.close();
    fixture(s, [&](QSqlQuery &q) { CHECK(contents(q) == before); });
    log("W2-B03 legacy=(3705,37)/v1 conflict=1 degraded=1 rules_not_ready=1 NotSent=1 "
        "new_(5,37)=0 historical_event=%1 preserved_rows=%2 all_columns_equal=1",
        old.front().event_id, before.size());
}

} // namespace wave

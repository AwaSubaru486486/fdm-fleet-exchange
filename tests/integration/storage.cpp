#include "session.h"

#include <QScopeGuard>
#include <QSemaphore>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <atomic>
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
            auto edited = rows[0];
            edited.rule_version = 12;
            edited.threshold_value = 31500;
            CHECK(s.repo->saveRule(edited).status == ArchiveStatus::Committed);
        } else {
            CHECK(rows[0].rule_version == 12 && rows[0].threshold_value == 31500);
        }
        log("B02 failed_rule=%1 persisted=%2 degraded=1 dispatch=0", missing, rows.size());
        s.close();
        fixture(s, [](QSqlQuery &q) { CHECK(q.exec("DROP TRIGGER fail_rule")); });
    }
    for (int pass = 1; pass <= 2; ++pass) {
        s.start();
        const auto rows = s.repo->rules();
        CHECK(rows.size() == 7 && rows[0].rule_version == 12 && rows[0].threshold_value == 31500);
        for (size_t i = 0; i < 6; ++i) {
            CHECK(rows[i].rule_id == i + 1 && !rows[i].device_id);
        }
        CHECK(rows[6].rule_id == 3705 && rows[6].device_id == 37 && rows[6].threshold_value == 410000);
        log("B02 reopen=%1 rules=7 preserved=31500/v12 override=3705 dispatch=1", pass);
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
    auto rule = s.repo->rules().at(0);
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
    const auto saved = s.repo->rules().at(0);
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

} // namespace wave

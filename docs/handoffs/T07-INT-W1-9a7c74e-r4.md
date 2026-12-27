# 10 项交接小抄：`T07-INT-W1`（工程树 07 第一波后端无头真双进程集成验收 `I7`｜第 1–4 轮收口）

> - **归档路径**：`docs/handoffs/T07-INT-W1-9a7c74e-r4.md`（由 `00 总协调` 在主树 `main` 唯一归档；汇总通道 2 集成 `I4 → I5 → I6 → I7 = 9a7c74e` 实入 `main`）
> - **诚实边界**：本交接单仅证明**后端铁三角（`02` 模拟器 + `03` 管控服务 + `04` SQLite 仓储）无头真双进程全链路闭环**；**`M1` 尚未完成，须待第二波 `05` 界面实显并同键查回后方算 `M1` 通过**。

---

## 1. 任务 ID、需求叶项编号与来源层级

- **任务 ID**：`T07-INT-W1-001`（r1 冻结 `I4`）→ `T07-INT-W1-002`（r2 合入三树 r2 + 13 组回归冻结 `I5`）→ `T07-INT-W1-003`（r3 合入 `02`/`03` r3 + 6 组 A 档回归冻结 `I6`）→ 通道 2 合入 `C_03_r4`（`R3-01`）独立全跑冻结 **`I7`** → 非作者 `06` 评审 `WAVE1-I4-REV-ASTRA` r4 给出 **`【通过（无阻断）】`**。
- **关联需求叶项（后端无头协验范围，全部叶项总表 `工程结论` 维持 `未测` 待 `05` 与后续里程碑收口）**：
  - `REQ-B01b1`–`B01b4`、`REQ-B01c`、`REQ-B02`、`REQ-B04`、`REQ-B05`、`REQ-B06`、`REQ-B07`（主：`任务书` L38–59｜补：`PPT` L73–97、`口述`｜性质：强制及项目加严）。

---

## 2. 版本锚点

- **公共接口基线 `B3`（`API-v1.2`）**：`a2a8cd82082877387057b9401de72c52859d352c`
- **主线集成起点 `M`（`L6`）**：`30557af1bf823c4dd9ca5d539c56b96821ed8313`
- **合并入 `I7` 的三树最终冻结源提交**：
  - `02` (`simulator`)：`C_02_r3 = fc7e37a9fff194b5402fa711a4b5c3552a60cefe`
  - `03` (`server`)：`C_03_r4 = 859738f5cc623e605a2059cfcf7cd41171d18a3d`
  - `04` (`data`)：`C_04_r2 = 2f7917266edd9c70c3e4334e197f2cea817d66e3`
- **通道 2 迭代链**：`I4 = fd12a5e` → `I5 = ba5ad99` → `I6 = 3a1063f` → **最终冻结候选 `I7`（已快进合入本地 `main`）：`9a7c74e3830d5bd8c68bc54ca18b294433eb25c9`**（`main` 与 `I7` 树对象逐字节等价 `TREE_EQ_I7 = True`）。

---

## 3. 改动范围及接口影响

- **`07` 自有测试宿主改动统计（相对三树合入点）**：共 **25 个新增文件（+3,677 行）**，严格限定在 `src/integration/**`（4 文件）与 `tests/integration/**`（21 文件）；**总计 `30557af..9a7c74e` 落入本地 `main` 共 76 个新增文件（+14,727 行）**：
  - `src/integration/`：`CMakeLists.txt`、`session.h/.cpp`、`process.cpp`
  - `tests/integration/`：`CMakeLists.txt`、`main.cpp`、`control.h/.cpp`、`wire.cpp`、`round_trip.cpp`、`motion.cpp`、`alarms.cpp`、`links.cpp`、`commands.cpp`、`recovery.cpp`、`statistics.cpp`、`storage.cpp`、`terminals.cpp`、`coverage.cpp`、`backfill.cpp`、`binding.cpp`、`exclusive.cpp`、`wire_time.cpp`、`confirmed_exit.cpp`、`evidence.md`
- **构建产物**：测试支撑库 `fdm_integration_support` 与无头验收宿主 `fdm_integration_tests.exe`（CTest 注册名 `fdm_integration_wave1`）；仅在开启 `FDM_BUILD_INTEGRATION=ON` 时参与构建，**不抢占 `05` 正式 `fdm_console` `main()`，不写任何业务胶水代码**。
- **保护路径核验**：A 类文件相对 `M` `A_MISMATCH = 0`，B 类（`src/common/**`、`tests/common/**`、根 `CMakeLists.txt`、`config/**`、`tools/**`）相对 `B3` `B_DIFF = 0`，`02`/`03`/`04` 业务文件与三树源提交逐字节一致。

---

## 4. 设计理由及关键取舍

1. **全用例物理隔离与 Windows Job 清场**：全部 28 个真双进程集成用例各自独占 `QCoreApplication`、本机回环端口、稳定实例名、数据目录与 SQLite 库，并以 Windows Job 保证用例结束零孤儿进程（实测 `ORPHAN_SIMS = 0`）。
2. **仅经公共契约驱动真实三模块**：测试宿主只包含 `src/common/**`，通过 `createDataRepository` 与 `createConsoleController` 链接真实 `fdm_data`/`fdm_server` 并拉起真实 `fdm_simulator.exe`，绝不跨树引用业务私有头。
3. **透明 TCP 线级探针独立复算**：针对 `R2-07+08` 等时序敏感用例，在 02 ⇄ 03 间插入透明转发探针直接解码线上心跳与采样包，在打开 SQLite 前按协议原文独立算出期望 `printing_ms`/`observed_ms`，杜绝“拿库内标志反推期望”的循环论证。

---

## 5. 正常流程与异常流程（28 个真双进程用例全覆盖）

- **正常全链路**：37 号单机配置启动 → `03` 唯一赋号（占位 `job_id=1` 换真 `job_id=2` 并重算 SHA-256）→ 真 TCP 遥测 → `observe()` 与关闭重开 SQLite 逐字段全等对读 → 四类故障注入与解除归零 → 1×/10×/1× 倍速切换 → 告警触发/恢复留徽标/确认清零/改阈失效/30s 工艺抑制窗 → 固定样本统计与 31 列 CSV 逐行比对。
- **异常与高危回归**：
  - 静默 5 真实秒离线、DATA/CTRL 分别半断与补录不翻转实时态、丢 ACK 后 `v10` 插单成功与 `v11` 已取消分列对账、写库失败禁发令（TCP 0 包）、主控重开原批续接、重复启动返回 `42`、异常退出 `70` 一键换批恢复、P2-1 非法停机/ErrorNack 反例；
  - `ASTRA-B01..B13` 13 组定向真实回归（含坏库异常防覆盖、规则部分落库失败重开、首个 HELLO 前确认告警、同 PID 禁改批、断链仅补录/快照完工、跨通断补录统计、1 mg 耗尽断料、同机缺口保序、双向非法序号不吃号、停机重试）；
  - A 档 6 组定向回归（`R2-01` 双开抢锁、`R2-04` 逐机覆盖版本+1 与重新计时、`R2-05` `starting` 中断 OS 认领、`R2-07+08` 线路独立复算与重叠键、`R2-09` 非法 `Fault`/`Restart` 不吃号、`R2-10+11` 停机立即 `close()` 有界排空与退出码 0/70 分流）。

---

## 6. 演示入口到核心代码定位

- **无头集成宿主入口**：`tests/integration/main.cpp`（进程隔离、Job 清场与 28 项用例注册）
- **公共工厂装配与观察者线程桥接**：`src/integration/session.cpp`、`src/integration/process.cpp`
- **关键场景用例定位**：
  - 单机全链路与故障/倍速：`tests/integration/round_trip.cpp`、`motion.cpp`
  - 告警/抑制/规则版本与主控续接：`tests/integration/alarms.cpp`、`storage.cpp`、`exclusive.cpp`
  - 半断/离线/补录/通信覆盖与线路独立复算：`tests/integration/links.cpp`、`coverage.cpp`、`backfill.cpp`、`wire_time.cpp`
  - 对账/降级/终态/进程认领与停机分流：`tests/integration/commands.cpp`、`terminals.cpp`、`binding.cpp`、`recovery.cpp`、`confirmed_exit.cpp`
  - 统计复算、CSV 与脱敏证据哈希清单：`tests/integration/statistics.cpp`、`tests/integration/evidence.md`

---

## 7. 复现条件、预期与实测结果（`【代理自测】`，不代本人签字）

- **工具链（单进程隔离 PATH，未修改系统 PATH）**：Windows 11 x64 + MinGW-w64 GCC 13.1.0 + Qt 6.12.0（`QSQLITE` / SQLite 3.53.4）+ CMake 3.30.5 + Ninja 1.12.1。
- **构建配置**：开启 `FDM_BUILD_COMMON=ON`、`FDM_BUILD_SIMULATOR=ON`、`FDM_BUILD_SERVER=ON`、`FDM_BUILD_DATA=ON`、`FDM_BUILD_INTEGRATION=ON`、`FDM_BUILD_TESTS=ON`，关闭 `FDM_BUILD_CLIENT=OFF`、`FDM_BUILD_EXTENSIONS=OFF`、`FDM_REQUIRE_CONSOLE_APP=OFF`。
- **最终候选 `I7 = 9a7c74e` 独立干净复测实据（`build/int-w1-i7-mingw-qt612/`）**：
  - 全新配置与编译：**94/94 步完成，0 错误，0 警告**；
  - `ctest --no-tests=error --output-on-failure -V`：**`100% tests passed, 0 tests failed out of 5`（`315.11 s`）**，`I7_CTEST_EXIT = 0`，`ORPHAN_SIMS = 0`：
    1. `fdm_simulator_unit`：PASS（`22.17 s`，27 passed）
    2. `fdm_server_unit`：PASS（`56.40 s`，68 passed）
    3. `fdm_data_unit`：PASS（`17.30 s`，47 passed）
    4. `fdm_integration_wave1`：PASS（`218.84 s`，28 passed，含全部 28 项真双进程隔离用例）
    5. `fdm_common_contracts`：PASS（`0.38 s`，28 passed）
    - **合计 Qt Test 198 passed / 0 failed / 0 skipped**；完整日志 SHA-256：`7530f947b1845ae8d791946d3c3c8b8e2af0739b5e1452cf66ed4105bd8e25b6`。
- **独立非作者评审结论**：驻 `06` 树全新非作者评审员（Codex `gpt-6.3-astra max`，`WAVE1-I4-REV-ASTRA`）历经 r1（检出 `ASTRA-B01..B13`）→ r2（检出 `R2-01..R2-11` 并经 `总指挥 01` 与本人分级为 A 档 6 组 + B 档 3 项留记）→ r3（A 档 6/6 全过，单点截获 `R3-01`）→ **r4 单点终验 `I7 = 9a7c74e` 给出 `【通过（无阻断）】`**（剩余/新增阻断 0 项，`A_MISMATCH=0`、`B_DIFF=0`、双树洁净）。

---

## 8. 未验证项与已知限制

- 尚未集成 `05`（`client`），真实窗口展示与交互查回（真 `M1`）待第二波完成；
- 尚未开展 `M2` ≥100 台长时间并发/刷新/队列峰值压测、`M4` 选做回归与 `M5` 答辩机独立目录离线部署彩排；
- 测试激励口路径依赖当前 `03` 实例续接记录格式，后续若变更须同步核查测试夹具。

---

## 9. 说明书素材与 AI 贡献摘要

- **可用章节素材**：第 7 章（5 套 CTest 198 项全通过、28 项真双进程故障/半断/重启/对账/统计复算实测矩阵、透明 TCP 探针独立复算方法与防孤儿进程清场证据）。
- **AI 贡献**：`07` 树写手（Codex `gpt-6.3-astra max`）完成 3 轮集成宿主与 28 项真双进程回归建设；`00 总协调` 完成 `I7` 独立干净构建复测与通道 2 合入本地 `main`；`06` 非作者评审员与 `总指挥 01` 完成 4 轮严格静审与防死循环有界收口。

---

## 10. 答辩模拟追问（1 问 + 回答要点）

- **考官追问**：*“你们还没做前端界面之前，怎么确定后端三个模块合在一起不是‘各测各的假通’？怎么防止测试自己作弊通过？”*
- **回答要点（4 句人话）**：
  1. **真双进程真 SQLite 联调**：`07` 集成宿主不靠 Mock，而是同时链接真实的 `03` 和 `04` 静态库，并真正拉起独立的 `fdm_simulator.exe` 子进程，走真实本机 TCP 双通道和真实磁盘 SQLite 文件。
  2. **关闭重开逐字段对读**：比如 37 号机任务 2 的第 4 次采样，我们不仅比对内存回调值，还把数据库连接彻底关掉重新打开，逐字段校验所有温度、流量、余料和状态完全一致。
  3. **透明线路探针防循环论证**：在测半断补录利用率时，我们加了一层透明 TCP 转发探针，直接根据线上收到的真实心跳包和采样包手算期望时长，再和 SQLite 统计结果对比，不拿数据库自己的标志反推自己。
  4. **独立非作者四轮审查**：所有代码交给完全独立的评审窗口逐行查了四轮，抓出并彻底修掉了跨模块 13 项阻断、6 组深层时序问题和 1 处回退，最终 5 套测试 198 项零失败零孤儿进程才放进主线。

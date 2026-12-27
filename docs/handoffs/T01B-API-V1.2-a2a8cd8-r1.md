# 10 项交接小抄：`T01B-API-V1.2`（`API-v1.2` 进程内控制台契约闭环 `R-01`）

> - **归档路径**：`docs/handoffs/T01B-API-V1.2-a2a8cd8-r1.md`（由 `00 总协调` 在主树 `main` 唯一归档；对应 §4.2 变更单 `API-v1.1 → API-v1.2` 经通道 2 合入 `main` 的正式公共基线 `B3`）
> - **历史保留**：此前两份交接 [T01B-API-V1-b88ba6a-r4.md](T01B-API-V1-b88ba6a-r4.md) 与 [T01B-API-V1.1-ada8d77-r2.md](T01B-API-V1.1-ada8d77-r2.md) 完整保留不覆盖。

---

## 1. 任务 ID、需求叶项编号与来源层级

- **任务 ID**：`T01B-API-V1.2-001`（`01` 树仅改 2 文件冻结 `C7`）→ 通道 2 合入 `07` 得 `I3` → 非作者 Codex `gpt-6.3-astra max` 独立静审 `GATE2-V12-REV-ASTRA` 第 1 轮 **【通过（无阻断）】** → 实入 `main` 得 **`B3 = a2a8cd8`**。
- **关联需求叶项与来源层级**（仅涉及 `03 ↔ 04 ↔ 05` 进程内纯 C++20 公共契约，**0 线协议改动，不代表 `02`–`07` 业务或 `M1`–`M5` 已测通**）：
  - `REQ-B01b4`（主：`任务书` L41｜性质：强制）—— `AlarmRule` 显式支持逐机 `device_id`、`trigger_below = true` 与 `TelemetryFieldIndex::RemainingFilament` 原生 `mg` 阈值单位；
  - `REQ-B04` / `REQ-B05` / `REQ-B07`（主：`任务书` L53–59｜补：`PPT` L85–97、`口述`｜性质：强制）—— 补齐命令记录读写/异步对账推送、终态任务只读查询、告警固化级别与双时基抑制锚点、以及主控/模拟器全局健康态与安全恢复裁决。

---

## 2. 版本锚点

- **旧公共基线 `B2`（`API-v1.1`）**：`ada8d774ad804919353691ace91e5d4823b1b657`
- **通道 2 主线集成锚点 `M`**：`ac1e69e1791e1d60c25c114bb60f15b5c35ecc59`（公告提交 `L5`）
- **源提交 `C7`（分支 `foundation`，父提交 `C6 = f1da0925`）**：`88e60d46c1bb0944effccad9dbba9ae1c01798cb`
- **通道 2 集成候选 `I3`（分支 `integration`）与正式基线 `B3`（`API-v1.2`，实入 `main`）**：**`a2a8cd82082877387057b9401de72c52859d352c`**

---

## 3. 改动范围及接口影响

- **改动统计（`ac1e69e..a2a8cd8`）**：**仅 2 个文件**（`+556/-26` 行），0 线协议改动，A 类文件、其余公共库与 `02`–`07` 目录 **0 改动**：
  - `src/common/console_contracts.h`（`+62/-5`）
  - `tests/common/test_common.cpp`（`+494/-21`）
- **破坏性接口变更影响（§4.2）**：
  - `IDataReadRepository` 新增纯虚方法 `commands(const HistoryQueryFilter &)` 与 `tasks(const HistoryQueryFilter &)`；
  - `IConsoleController` 新增纯虚方法 `observeCommand(...)` 与 `observeHealth(...)`；
  - `AlarmRule` 将原 `limit_centi_c` / `rate_centi_c_per_s` 升级为字段原生单位的 `threshold_value` / `rate_threshold_per_s`，并增补 `device_id`、`kind`、`trigger_below`；
  - `CommandDispatchRecord` 直接复用 `CmdRequestPayload request`、`bool has_evidence` 与 `CommandStateEvidence evidence`；
  - 因 `02`–`06` 尚未同步基线、尚未开工，本次升级零下游返工成本；下游直接以 **`B3 = a2a8cd8`（`API-v1.2`）** 为唯一开工基线。

---

## 4. 设计理由及关键取舍（附 §6.3 答辩语法补讲点）

1. **读写闭环 + 写库降级不断显**：外部 OrcaBot `K7` 复审敏锐发现旧版 `CommandDispatchRecord` 只写无读、缺证据字段，会导致主控重开无法恢复未决命令且 `05` 无法展示 `v10`/`v11` 对账证据；本轮在 `IDataReadRepository` 补齐 `commands()`/`tasks()`，同时在 `IConsoleController` 增加 `observeCommand()`，使后到回执或写库失败时的真实执行结果也能直推 `05`。
2. **字段原生单位与固化快照防历史失真**：`AlarmRule::threshold_value` 明确按 `field` 原生单位解释（温度用 `centi-C`，`RemainingFilament` 用 `mg`，风扇/功率用 `centi-pct`），彻底避免把低料 `mg` 塞进 `limit_centi_c`；`AlarmRecord` 触发当刻固化 `severity` 与 `effective_threshold`，并分列工艺/真实双时基抑制锚点（已恢复事件保留锚点、跨重启绝不复用局部单调时钟）。
3. **注册即推健康态防轮询与盲拉**：新增 `ConsoleHealthState`（含 `SimulatorProcessState` 四态、`ctrl_handshake_ready`/`data_handshake_ready`、`storage_degraded`、`can_recover_simulator`、`can_dispatch_command`）并约定 `observeHealth()` 注册非空回调时同步交付当前快照、后续变化再推，且操作许可由 `03` 裁决并执行前复核，杜绝 `05` 凭断线自行拉起造成双开。
4. **答辩语法补讲点（§6.3）**：三类观察接口统一使用 `<functional>` 的 `std::function<void(const T &)>`，由 `03` 借用只读引用同步回调、`05` 在回调内拷贝值再跨线程投递 UI；传空 `{}` 解绑后保证不再触达已销毁视图（配合销毁视图前先解绑全部三回调的逆序收尾规范）。

---

## 5. 正常流程与异常流程

- **正常流程**：`03` 建控初始化时经 `IDataReadRepository::commands()` 跨批读回 `CommandLifecycle::SentPending` 未决命令（排除 `UnknownStopped`）；`05` 启动后依次注册 `observe` / `observeCommand` / `observeHealth`（`observeHealth` 注册瞬间同步收到首份健康快照），按 `ConsoleHealthState` 渲染通道/进程/存储状态，通过 `IDataReadRepository::tasks()` 与 `alarms()` 查询历史终态与固化级别事件。
- **异常流程**：
  - 写库降级或落盘失败（`ArchiveStatus::Failed`）时，旧记录维持未决但 `observeCommand` 仍直推真实执行结果给 `05`，且 `ConsoleHealthState::can_dispatch_command` 置 `false` 暂停新遥控；
  - 仅通信断联但进程未证实退出时 `simulator_state = SimulatorProcessState::LinkLostUnverified` 且 `can_recover_simulator = false`（禁盲拉）；仅核实异常退出（`CrashedExited`）才开放 `can_recover_simulator = true`；
  - 跨重启若真实时基抑制锚点无法可靠还原，置 `remind_anchor_unknown_after_restart = true` 显式标未知；
  - 退出前传 `{}` 解绑全部三类观察回调，确保后续事件不再触达已销毁界面。

---

## 6. 演示入口到核心代码定位

- **进程内公共契约**（`src/common/console_contracts.h`）：
  - 枚举（L21–29）：`AlarmClock`、`AlarmRuleKind`、`AlarmPhase`、`SampleSource`、`TaskTerminalState`、`ArchiveStatus`、`CommandLifecycle`、`SimulatorProcessState`
  - DTO（L31–151）：`AlarmRule`、`AlarmRecord`、`DeviceVisualState`、`TaskTerminalRecord`、`CommandDispatchRecord`、`ConsoleHealthState`、`HistoryQueryFilter`、`FaultTopItem`、`StatsSummary`、`PersistReceipt`
  - 纯虚接口与工厂声明（L153–215）：`IDataReadRepository`（含 `commands()`、`tasks()`）、`IDataRepository`、`IConsoleController`（含 `observe()`、`observeCommand()`、`observeHealth()`）、`IExtensionProvider`、`createDataRepository` / `createConsoleController` / `createExtensionProvider`
- **可回读 Mock 契约单测**（`tests/common/test_common.cpp`）：
  - 内存可回读假仓与控制器（L137–390）
  - 新增与升级测试槽：`consoleContracts`、`consoleCommandRecovery`（L431–511）、`consoleAlarmRecords`（L513–609）、`consoleHealthCallbacks`（L612–692）

---

## 7. 复现条件、预期与实测结果（`【代理自测】`，不代本人签字）

1. **`07` 集成候选 `I3` 与 `main` 正式基线 `B3 = a2a8cd8` 独立复测（`【代理自测】`）**：
   - 增量重建 0 编译警告/错误；`console_contracts.h` 纯 C++20 独立头检查通过；
   - `ctest --no-tests=error --output-on-failure -V`：`100% tests passed, 0 tests failed out of 2`（`I3` `1.37s`、`main` `1.47s`），其中 `fdm_common_contracts` **26 契约测试槽（连同初始化/清理共 28 passed, 0 failed, 0 skipped）**，`fdm_smoke_shell_selftest` 100% PASS。
2. **静态与独立评审核验**：
   - `C7` 仅含 2 文件、`C7_STATIC_ERRS = 0`（0 BOM / 0 CRLF / 0 NUL / 0 硬编码 / 0 Qt 头 / 0 `std::optional`）；`main` 接收 `I3` 前后 A 类 blob `A_MISMATCH = 0`；
   - 独立子树 `07` 全新非作者 Codex `gpt-6.3-astra max` 评审员（`GATE2-V12-REV-ASTRA` 第 1 轮）逐行核验全部 12 项，给出 **`【通过（无阻断）】`**（阻断 0 项，3 条非阻断建议留待 `03`–`05` 实现期补测）。

---

## 8. 未验证项与已知限制

- 当前仅通过内存可回读 Mock 验证进程内契约接口；真实 SQLite 持久化重启恢复、真实进程句柄核验与跨 UI 线程队列取消留待 `03`/`04`/`05` 及 `M1`–`M3` 实测；
- `GATE2-V12-REV-ASTRA` 记录的 3 条非阻断建议（首次意图落盘失败返回 `NotSent` 负例、`has_evidence == true` 时命令号/状态一致性防御、同批重建恢复锚点与跨线程解绑压测）纳入 `03`–`05` 派工验收单。

---

## 9. 说明书素材与 AI 贡献摘要

- 外部 OrcaBot 基于 `K7` 精准定位唯一残余项 `R-01`，经 `总指挥 01`（`gpt-6.3-astra xhigh`）补齐低料单位/双时基抑制锚点/注册即推健康态 3 处细化设计，`01` 树（`gpt-6.3-astra high`）2 文件精准冻结 `C7`，并由全新非作者 Codex `gpt-6.3-astra max` 独立静审一轮 0 阻断通过，全程零返工、零线协议扰动。

---

## 10. 答辩模拟追问（1 问 + 回答要点）

- **考官追问**：*“如果主控软件彻底退出再重新打开，或者写数据库临时失败了，你们怎么保证大屏上既不把之前发出的遥控弄丢，也不会对已经断定未知的旧指令一直瞎轮询？”*
- **回答要点（4 句人话）**：
  1. **发令状态与归档状态分两栏记录**：每条命令在 `CommandDispatchRecord` 里把生命周期（未发送 / 已发待核 / 已有结论 / 未知已终止）和数据库归档状态（待提交 / 已提交 / 失败）彻底拆开。
  2. **重开跨批精准捞回未决单**：主控重开时，`03` 调用 `IDataReadRepository::commands()` 跨批次只捞状态为 `SentPending` 的未决命令做一次对账，已经被标成 `UnknownStopped` 的旧命令永远不再自动轮询。
  3. **写库失败也不吞执行结果**：即便回执回来时磁盘写库失败，控制器仍通过 `observeCommand()` 把真实执行结果和当时证据直接推给 `05` 展示，同时通过 `observeHealth()` 把 `storage_degraded` 标真并暂停发新遥控。
  4. **单测已用可回读假仓验证**：我们在 `consoleCommandRecovery` 和 `consoleHealthCallbacks` 里模拟了跨批重启捞回、归档失败直显和半断禁发，确保 `03`/`04`/`05` 接入前接口严丝合缝。

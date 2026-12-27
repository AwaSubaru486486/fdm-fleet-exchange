# FDM-Fleet SCADA｜3D打印车间设备集群集中管控系统（脱敏协作交换仓）

本仓库为外部协作与独立审计专用的**独立私有交换仓**，与主仓库 `main` 最新版本保持 **1:1 脱敏同步**（仅将极少数本机工作树磁盘路径替换为 `<LOCAL_WORKTREE>` 占位，不包含主仓库历史提交、本地原始附件或任何个人隐私信息）。

## 当前 1:1 脱敏全仓快照（对应主仓 `L8 = 7c96361`｜第一波后端加固 `I9 = 98c684e`，闭环 `K9` 审计 `W2-B01..B03` 与 `R5-01/02`）

> **诚实阶段边界**：当前快照已完成 **第一波后端铁三角（`02`+`03`+`04`+`07`）及 `K9` 外部审计 3 项补丁（`W2-B01` 首拍心跳与零漏算、`W2-B02` 90 列整数下标取列 + 独立只读 WAL 线程、`W2-B03` 统一逐机复合键 + 在途编辑互斥 + 旧 `3705` 库保护）**，经本地非作者独立评审第 6 轮终验 **`【通过（无阻断）】`**，独立干净构建 0 警告、根 `ctest 5/5` / 232 槽 / 34 真双进程宿主全绿（`ORPHAN_SIMS = 0`）；**公共库 `B3`（`src/common/**`）、根 `CMakeLists.txt` 与线协议 0 改动；`05`（前端界面）与 `06`（选做扩展）尚未编码，真 `M1` 仍须待 `05` 实显查回后方算通过**。
> **已透明留记的 3 项非阻断 B 档尾巴**（待 `M2` 后、正式统计验收前按需补齐）：`R2-02`、`R2-03`、`R2-06`。

### 一、课程原文（脱敏快照）
- [任务书原文](原文/任务书.md)
- [注意事项原文](原文/注意事项.md)

### 二、架构决议、需求验收、交接小抄与规范
- [决策与基线台账（更新至 WAVE1-I9 / DEC-015 / ARC-014）](docs/决策与基线台账.md)
- [需求验收与说明书索引（100 分映射、29 条叶需求、M1–M5、RUN-001..005）](docs/需求验收与说明书索引.md)
- [AI 使用记录（过程底账，更新至 AI-009）](docs/AI使用记录.md)
- [协作与验收规范（v1.3）](docs/协作与验收规范.md)
- [C++ 语法范围与代码规范参考](docs/C++语法范围与代码规范参考.md)
- [Orca 工作树与多 Agent 协作规划（历史讨论稿）](docs/测控系统软件课程设计-Orca工作树与多Agent协作规划.md)
- 第一波与 `I9` 交接小抄（5 份）：
  - [T07-INT-W1-I9（`K9` 审计补丁 `W2-B01..B03` + `R5-01/02` 收口 `98c684e`）](docs/handoffs/T07-INT-W1-98c684e-r6.md)
  - [T02-SIM-001（02 设备模拟器历史首波）](docs/handoffs/T02-SIM-001-fc7e37a-r3.md)
  - [T03-SRV-001（03 集中管控服务历史首波）](docs/handoffs/T03-SRV-001-859738f-r4.md)
  - [T04-DATA-001（04 SQLite 存储与统计历史首波）](docs/handoffs/T04-DATA-001-2f79172-r2.md)
  - [T07-INT-W1（07 无头真双进程集成历史首波 `9a7c74e`）](docs/handoffs/T07-INT-W1-9a7c74e-r4.md)
- `01` 公共基线历史交接小抄：
  - [API-v1.2（B3 = a2a8cd8）](docs/handoffs/T01B-API-V1.2-a2a8cd8-r1.md)
  - [API-v1.1（B2 = ada8d77）](docs/handoffs/T01B-API-V1.1-ada8d77-r2.md)
  - [API-v1（B = b88ba6a）](docs/handoffs/T01B-API-V1-b88ba6a-r4.md)

### 三、代码与测试总览（共 128 文件；`I9` 本地独立全新构建 0 警告、根 `ctest 5/5` / 232 槽 / 34 真双进程宿主全绿）
- 根构建与配置：[CMakeLists.txt](CMakeLists.txt)、[config/default_fleet.example.json](config/default_fleet.example.json)（百台校准 `265℃/115℃`）
- `01` 公共基础库与 3D 探针：`src/common/**`、`tests/common/**`（28 passed）、`tests/fixtures/raw/golden_frame.hex`、`tools/smoke_shell/**`
- `02` 设备模拟系统（19 文件）：`src/simulator/**`、`tests/simulator/**`（`fdm_simulator_unit` 30 passed；含 CTRL 握手即发首拍心跳）
- `03` 集中管控服务（22 文件）：`src/server/**`、`tests/server/**`（`fdm_server_unit` 88 passed；含 `seenValidBeat`、固化首拍边界、统一 `(base_rule_id, device_id)`、旧 `3705` 库保护与在途规则编辑互斥）
- `04` 数据存储与分析（10 文件）：`src/data/**`、`tests/data/**`（`fdm_data_unit` 52 passed；含 5 组 90 列整数下标取列、非 `:memory:` 文件库独立只读 WAL 线程与连接）
- `07` 无头真双进程集成宿主（27 文件）：`src/integration/**`、`tests/integration/**`（`fdm_integration_wave1` 34 项真双进程隔离宿主、`ORPHAN_SIMS = 0`、证据索引 [tests/integration/evidence.md](tests/integration/evidence.md)）

## 协作分支与交付红线

1. **`main` 为只读发包基线**：仅由仓库拥有者同步发包快照（基准提交 `K`）；严禁直接推送 `main`、严禁强推、严禁推送标签或无关历史、严禁自合或自动合并 PR。
2. **只读审计与按单交付**：只读审计任务严禁建分支、改文件或提 PR；获准写文件的任务单须从指定基线 `K` 切新分支 `bot/<任务号>-<简短英文名>`，将允许路径内改动收口为唯一提交 `X`（父提交精确为 `K`），按任务单许可提 PR 或仅交分支与 `X`。
3. **禁区优先**：未在任务单明列的路径与动作一律不允许；公共契约/接口定义仅可文字提案、严禁直接修改；严禁修改构建/依赖配置、`.gitignore`、`.gitattributes`、`.github/workflows/` 及文档台账类文件；严禁提交编译产物、二进制文件、数据库/日志、压缩包、符号链接或子模块。
4. **源码规范**：源码统一 UTF-8，按 `.gitattributes` 保留原换行风格，严禁全仓格式化；所有交付按双方约定附带证据分层与 6 项简明说明。

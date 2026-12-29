# FDM-Fleet SCADA｜3D打印车间设备集群集中管控系统（脱敏协作交换仓）

本仓库为外部协作与独立审计专用的**独立脱敏交换仓**，与主仓库 `main` 最新版本保持 **1:1 脱敏同步**（仅将极少数本机工作树与工具链示例路径替换为 `<LOCAL_WORKTREE>` / `<LOCAL_REPO>` / `<QT6_DIR>` 等占位符，不包含主仓库历史提交、本地原始附件或任何个人隐私信息）。

## 当前 1:1 脱敏全仓快照（对应主仓 `L10 = b892905`｜全仓 `01–07` 首次完整合体 `I11 = a74d384`）

> **诚实阶段边界**：当前快照已完成 **`01` 公共契约（`B3 = a2a8cd8`）+ `02` 模拟器 + `03` 集中管控服务 + `04` SQLite/QThread/WAL 数据层 + `05` 原生 Qt 6.12 / OpenGL 3.3 Core 前端（`T05-CLI-004 = 16034a9`）+ `06` 纯只读数字孪生分析引擎（`192e000`）+ `07` 全仓集成套件（`I11 = a74d384`）全部 7 个模块的首次合体联编与验证**。
> - `07` 全仓 `01–07` Release 构建 0 警告、根 CTest **11/11（441 项含 34 项真双进程集成）100% PASS**、物理 RTX 5060 GPU 六专项 **18/18 零跳过**、3D 反射 **160/160 + frame40 通过**、Software/OpenGL 3.3 双正式自检 PASS（原生 `FDM_HAS_EXTENSIONS=1`）、9/9 PE 预览资源白名单与 604/604 证据哈希核验一致；
> - 经独立工作树非作者只读终审员（Codex `gpt-6.3-astra max`）出具 **`【通过（无阻断）】`**（P0=0、P1=0）；
> - **公共库 `B3`（`src/common/**`）与线协议 0 改动；以上全属【代理自测】，`M1`–`M5`、`REQ-B01`–`B07` 与 `REQ-E03` 均严格维持 `未测（待本人验证）`**。

### 一、课程原文（脱敏对照）
- [任务书原文](原文/任务书.md)
- [注意事项原文](原文/注意事项.md)

### 二、架构决议、需求验收、交接小抄与规范
- [决策与基线台账（更新至 WAVE2-I11 / DEC-017 / ARC-020）](docs/决策与基线台账.md)
- [需求验收与说明书索引（100 分映射、29 条叶需求、M1–M5、RUN-001..008）](docs/需求验收与说明书索引.md)
- [AI 使用记录（过程底账，更新至 AI-011）](docs/AI使用记录.md)
- [协作与验收规范（v1.3）](docs/协作与验收规范.md)
- [C++ 语法范围与代码规范参考](docs/C++语法范围与代码规范参考.md)
- [Orca 工作树与多 Agent 协作规划（历史讨论稿）](docs/测控系统软件课程设计-Orca工作树与多Agent协作规划.md)
- 最新核心交接小抄（11 份全集见 `docs/handoffs/`）：
  - [T07-INT-I11（全仓 `01–07` 首次合体 `a74d384`）](docs/handoffs/T07-INT-I11-a74d384-r1.md)
  - [T05-CLI-004（`05` FDM-Glass R4 前端无损转正 `16034a9`）](docs/handoffs/T05-CLI-004-16034a9-r1.md)
  - [T07-INT-I10（`04` Release QThread/WAL 修复 + `06` 数字孪生引擎 `d17e33b`）](docs/handoffs/T07-INT-I10-d17e33b-r1.md)
  - [T07-INT-W1-I9（第一波后端加固补丁 `98c684e`）](docs/handoffs/T07-INT-W1-98c684e-r6.md)
  - [API-v1.2（公共接口基线 `B3 = a2a8cd8`）](docs/handoffs/T01B-API-V1.2-a2a8cd8-r1.md)

### 三、代码与测试总览（全仓 7 模块齐备，436 个受管文件）
- 根构建与配置：[CMakeLists.txt](CMakeLists.txt)、[config/default_fleet.example.json](config/default_fleet.example.json)
- `01` 公共基础库与 3D 探针：`src/common/**`、`tests/common/**`（28 passed）、`tests/fixtures/raw/golden_frame.hex`、`tools/smoke_shell/**`
- `02` 设备模拟系统：`src/simulator/**`、`tests/simulator/**`（30 passed）
- `03` 集中管控服务：`src/server/**`、`tests/server/**`（88 passed）
- `04` 数据存储与分析：`src/data/**`、`tests/data/**`（52 passed，QThread/WAL 3.77s）
- `05` 可视化管控平台：`src/client/**`（含 `FleetStage3D/`、`FleetUi/`、`FleetUi3D/`）、`tests/client/**`（`fdm_client_unit` 131、`fdm_client_interactions` 17、`fdm_client_history_check` 6、`fdm_ui_check` 18）
- `06` 数字孪生只读扩展：`src/extensions/**`、`tests/extensions/**`（`fdm_extensions_unit` 32、`fdm_extensions_wal` 5，纯只读仅链接 `fdm_common_qt`）
- `07` 系统集成套件：`src/integration/**`、`tests/integration/**`（`fdm_integration_wave1` 34 项真双进程集成）

## 协作分支与交付红线

1. **`main` 为只读发包基线**：仅由仓库拥有者同步发包快照（基准提交 `K`）；严禁直接推送 `main`、严禁强推、严禁推送标签或无关历史、严禁自合或自动合并 PR。
2. **只读审计与按单交付**：只读审计任务严禁建分支、改文件或提 PR；获准写文件的任务单须从指定基线 `K` 切新分支 `bot/<任务号>-<简短英文名>`，将允许路径内改动收口为唯一提交 `X`（父提交精确为 `K`），按任务单许可提 PR 或仅推分支与 `X`。
3. **禁区优先**：未经任务单明列的路径与动作一律不允许；公共契约/接口定义仅可文字方案、严禁直接修改；严禁修改构建/依赖配置、`.gitignore`、`.gitattributes`、`.github/workflows/` 及文档台账类文件；严禁提交编译产物、数据库/日志、压缩包、符号链接或子模块。
4. **源码规范**：源码统一 UTF-8，按 `.gitattributes` 保留原换行风格，严禁全仓格式化。

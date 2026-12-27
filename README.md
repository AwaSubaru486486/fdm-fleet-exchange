# FDM-Fleet SCADA｜3D打印车间设备集群集中管控系统（脱敏协作交换仓）

本仓库为外部协作专用的**独立私有交换仓**，与主仓库 `main` 最新版本保持 **1:1 脱敏同步**（仅替换极少数本机磁盘路径占位，不包含主仓库历史提交、本地原始附件或任何个人隐私信息）。

## 当前 1:1 脱敏全仓快照（对应主仓 `30557af`｜`API-v1.2` 通道 2 公共基线 `B3 = a2a8cd8`）

### 一、课程原文（脱敏快照）
- [任务书原文](原文/任务书.md)
- [注意事项原文](原文/注意事项.md)

### 二、架构决议、需求验收、交接与规范
- [决策与基线台账（门禁一 v1.2.1 与门禁二 API-v1.2 通道 2 升级均已通过）](docs/决策与基线台账.md)
- [API-v1.2 10 项交接小抄（B3 = a2a8cd8，闭环 R-01 进程内控制台契约）](docs/handoffs/T01B-API-V1.2-a2a8cd8-r1.md)
- [API-v1.1 10 项交接小抄与旧单勘误表（B2 = ada8d77）](docs/handoffs/T01B-API-V1.1-ada8d77-r2.md)
- [API-v1 历史交接小抄（B = b88ba6a，保留原评审历史）](docs/handoffs/T01B-API-V1-b88ba6a-r4.md)
- [需求验收与说明书索引（100 分映射、29 条叶需求、M1–M5、RUN-001..003）](docs/需求验收与说明书索引.md)
- [协作与验收规范（v1.3）](docs/协作与验收规范.md)
- [C++ 语法范围与代码规范参考](docs/C++语法范围与代码规范参考.md)
- [AI 使用记录（过程底账，更新至 AI-007）](docs/AI使用记录.md)
- [Orca 工作树与多 Agent 协作规划（历史讨论稿）](docs/测控系统软件课程设计-Orca工作树与多Agent协作规划.md)

### 三、`API-v1.2` 公共基础工程、契约测试与 3D 冒烟真修探针（31 文件）
- 根构建骨架：[CMakeLists.txt](CMakeLists.txt)（`enable_testing()` 前置、`extensions` 早于 `client`、业务组件依赖 `COMMON` 护栏、`FDM_REQUIRE_CONSOLE_APP` 完整控制台护栏）
- 百台配置样例：[config/default_fleet.example.json](config/default_fleet.example.json)（100 台校准 `265℃/115℃`、含 `model` / 端口 / 初始规则默认项、末行 LF）
- 公共基础库：`src/common/**`（纯 C++20 `fdm_common` 含完整 `console_contracts.h` 进程内读写/命令对账/双时基告警/注册即推健康态插座、5 类遥控参数、类型化重组、仅握手换代门禁、副作用前幂等预判、精确缺口与在途防撕半帧、线上停点；`fdm_common_qt` 仅依赖 `Qt6::Core` 含 `QCryptographicHash::Sha256` 摘要与配置加载）
- 契约单测与黄金帧：`tests/common/**`（26 契约测试槽 28 passed，含内存可回读 Mock 仓）、`tests/fixtures/raw/golden_frame.hex`（1117B ASCII 十六进制文本解码 179B，CRC `0x7D3DE2EE`）
- `01-A` 最小空壳探针：`tools/smoke_shell/**`（已真修 `clipNear: 0.1`、真实 `bounds` 非空体积检查、`--screenshot`、`--test-missing-mesh` 必败负例、实时警告列表、`QMenu` 托管与 `--safe-2d`）

## 协作分支与交付红线

1. **`main` 为只读发包基线**：仅由仓库拥有者同步发包快照（基准提交 `K`）；严禁直接推送 `main`、严禁强推、严禁推送标签或无关历史、严禁自合或自动合并 PR。
2. **只读审计与按单交付**：只读审计任务严禁建分支、改文件或提 PR；获准写文件的任务单须从指定基线 `K` 切新分支 `bot/<任务号>-<简短英文名>`，将允许路径内改动收口为唯一提交 `X`（父提交精确为 `K`），按任务单许可提 PR 或仅交分支与 `X`。
3. **禁区优先**：未在任务单明列的路径与动作一律不允许；公共契约/接口定义仅可文字提案、严禁直接修改；严禁修改构建/依赖配置、`.gitignore`、`.gitattributes`、`.github/workflows/` 及文档台账类文件；严禁提交编译产物、二进制文件、数据库/日志、压缩包、符号链接或子模块。
4. **源码规范**：源码统一 UTF-8，按 `.gitattributes` 保留原换行风格，严禁全仓格式化；所有交付按双方约定附带证据分层与 6 项简明说明。

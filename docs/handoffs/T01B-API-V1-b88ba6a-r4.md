# 10 项交接小抄：`T01B-API-V1`（`API-v1` 首个公共接口基线）

> - **归档路径**：`docs/handoffs/T01B-API-V1-b88ba6a-r4.md`（由 `00 总协调` 在主树 `main` 唯一归档；对应 `01-A` 首步空壳冒烟与 `01-B` 公共接口契约 `C → C2 → C3 → C4` 全轮次收敛成品）
> - **适用范围**：`工程树 01`（`foundation`）首次按通道 1 合入 `main` 的正式基线 `API-v1`；为下游 `02`–`07` 唯一公共契约来源。

---

## 1. 任务 ID、需求叶项编号与来源层级

- **任务 ID 演进链**：`T01A-SMOKE-001`（`01-A` 最小空壳冒烟）→ `T01B-API-V1-001`（冻结 `C`）→ `T01B-API-V1-002`（按 `总指挥 01` 核实裁定精修冻结 `C2`）→ `T01B-API-V1-003`（闭环门禁二 Astra r1 阻断 `B1–B5` 冻结 `C3`）→ `T01B-API-V1-004`（收口末两项冻结 `C4` 并过门禁二终验）。
- **关联需求叶项与来源层级**（注：本基线仅冻结**公共类型、协议编解码、状态机契约、根构建开关与空壳工具链探针**，不代表 `02`–`07` 业务功能或 `M1`–`M5` 全链路已测通）：
  - `REQ-B01a` / `B01b1`–`B01b4` / `B01c`（主：`任务书` L38–47｜补：`PPT` L73、`口述` 02:55–07:10｜性质：强制）—— 提供 100 台初始配置模型、热端/热床/功率/进给/挤出流量/风扇 `0–100%`/任务号/层进度/耗材亚毫克累加与 4 类强制故障位定义；
  - `REQ-B02`（主：`任务书` L49｜补：`PPT` L77、`口述` 08:14/08:55/28:51｜性质：课程强制 + 双通道/双向遥控/代次配对为项目自定）—— 提供 44B 小端二进制帧头、CRC-32/ISO-HDLC、13 类消息编解码、坏帧恢复、双通道独立代次追踪与队列背压缺口通知契约；
  - `REQ-B04` / `REQ-B07`（主：`任务书` L53/L59｜补：`PPT` L85/L97｜性质：强制）—— 提供批次隔离、命令执行证据留存与查询对账、新鲜快照逐机初态与历史补录分离数据结构；
  - `REQ-D01`（主：本人硬约束｜补：`口述` 33:30｜性质：强制）—— 根 `CMakeLists.txt` 锁定 `C++20`、`fdm_common` 纯标准 C++ 隔离、`01-A` Qt 6.12 / Quick 3D / `--safe-2d` / 离线部署探针实证。

---

## 2. 版本锚点

- **接单树起始提交 `S`**：`74494ce5199a67947bad18e0f8a0d9728d9f3488`（`main` 门禁一归档基线）
- **开发演进链（分支 `foundation`）**：
  - `C`：`152debdd905a2e6d46817de70aa13d10d15601a5`（初版公共契约 + 冒烟空壳）
  - `C2`：`17272dfbef787dbf01c469cca54a2470cfa3152c`（按 `总指挥 01` 只读裁定精修 6 项真缺陷）
  - `C3`：`fd6c55353f7d68d83be426cb727425b4220b9173`（按 `GATE2-REV-001` Astra r1 退回闭环 `B1–B5` + `NB-2/3/6` + `N5`）
  - `C4`：`b88ba6ac96a4a9a45e49953b931bd5fe98b9ee32`（补齐 `CmdQueryResp::Found` 外内 `cmd_id` 一致性校验与 716 步跨 32 位耗材累计回归）
- **正式公共基线 `B`（按通道 1 快进实入 `main`）**：**`b88ba6ac96a4a9a45e49953b931bd5fe98b9ee32`**（简称 `API-v1`）
- **门禁二评审记录**：独立子树 `07`（`integration`）异构双审 —— 第一遍 `GATE2-REV-001-NEON`（`gemini-4-neon high`，审 `C2`）0 阻断通过；第二遍 `GATE2-REV-001`（`gpt-6.3-astra xhigh`）r1 驳回 `B1–B5` → r2 复验 `C3` → r3 终验 `C4` **【通过（无阻断）】**（5/5 闭环，0 剩余/新增阻断）。

---

## 3. 改动范围及接口影响

- **改动统计（`74494ce..b88ba6a`）**：共 **28** 个全新增（`A`）白名单文件（`+6084` 行），A 类主树受保护文件（3 份动态总账、静态规范、`.gitignore`、`.gitattributes`、`README.md`、`原文/`）及 `02`–`07` 业务目录 **0 改动**。
  - **根构建骨架（1）**：`CMakeLists.txt`
  - **初始化配置样例（1）**：`config/default_fleet.example.json`（100 台设备，`schema_version = 1`）
  - **公共基础库 `src/common/**`（14）**：
    - `CMakeLists.txt`（拆分纯 C++20 `fdm_common` 与仅依赖 `Qt6::Core` 的 `fdm_common_qt`）
    - `types.h`、`protocol.h`、`models.h`、`models.cpp`、`crc32.h`、`crc32.cpp`、`codec.h`、`codec.cpp`、`filament.h`、`contract_state.h`、`contract_state.cpp`、`config_loader.h`、`config_loader.cpp`
  - **契约测试与黄金帧夹具（3）**：`tests/common/CMakeLists.txt`、`tests/common/test_common.cpp`、`tests/fixtures/raw/golden_frame.hex`（179B 固定二进制样本，CRC-32/ISO-HDLC = `0x7D3DE2EE`）
  - **`01-A` 最小空壳探针 `tools/smoke_shell/**`（9）**：`CMakeLists.txt`、`main.cpp`、`Main3D.qml`、`MainSafe2D.qml`、`README.md`、`assets/Printer_proxy.qml`、`assets/meshes/{base_mesh,extruder_mesh,left_gantry_mesh}.mesh`
- **B 类公共定义与跨模块契约影响**：
  - 本提交正式冻结首个 **`API-v1`** B 类公共定义；后续 `02`–`07` 严禁私改根 `CMakeLists.txt` 或 `src/common/**`（如需修改必须走 `docs/协作与验收规范.md` §4.2 变更单与通道 2）。
  - **下游 `02`–`05` 接入要点**：
    - `02` 耗材扣减优先调用 `FilamentDeductionAccumulator::addSampleChecked()`（检查 `ok` 并沿用 `1/60000 mg` 整数余数），`TelemetrySample::filament_consumed_delta_mg` 必须源自该累加器，严禁自行整除；
    - `02` / `03` 统一采用 `C4` 的 `CommandStateEvidence` 布局（含结构化 `exec_status` 与 `fault_mask` 校验）与 `FreshSnapshotItem` 逐机遥测初态结构；
    - `03` 在确认同批次新 `data_gen` 生效时须显式推进代次（`FreshSnapshotReassembler` 仅在无挂起集合时接受严格递增新代，旧代迟到包交前置 `ChannelSessionTracker` 拒收）；
    - `05` 图表采用轻量 QML `Shapes` 绘制（不引入已弃用 Qt Charts），`--safe-2d` 必须在创建首个 `QQuickWindow` 前切软件渲染后端且根页不 `import QtQuick3D`。

---

## 4. 设计理由及关键取舍（附 §6.3 答辩语法补讲点）

1. **全显式 44B 小端二进制帧（放弃二进制+JSON 混合或全 JSON）**：
   - 理由：一套显式小端二进制编解码同时覆盖控制/心跳与百台 10× 高频批量遥测，避免维护两套长度、错误码与日志规则；16B `run_batch_id` 按 RFC 9562 原始字节顺序逐字节读写，禁止 `memcpy` Windows `GUID` 结构体引发的混合字节序错乱；全部数值字段采用定宽整数或定点毫克/百分之一单位，彻底规避平台对齐与 `float` `NaN/Inf` 歧义。
   - 取舍：牺牲了原始报文裸眼可读性，换取了确定性上限、低 CPU 占用与答辩可逐偏移核验（配套固定 `golden_frame.hex` 夹具）。
2. **`fdm_common`（纯 C++20）与 `fdm_common_qt`（仅 QtCore）分层**：
   - 理由：核心协议模型、CRC、编解码与状态机零 Qt 依赖，可独立单测且不受 UI/SQL/网络对象污染；仅 JSON 配置加载器依赖 `Qt6::Core`。
3. **15×2-bit `FieldStateSet` 替代 `std::optional`**：
   - 理由：遥测需严格区分「有效值为 0」「缺测 Missing」「无效 Invalid」「不适用 NotApplicable」四态，`std::optional` 仅能表达两态且增加线上编码复杂度；`FieldStateSet` 用单个 `uint32_t` 位域清晰承载 15 项字段四态（含 `job_id = 0` 且状态 `NotApplicable` 表示当前无任务）。
4. **根 `CMakeLists.txt` 显式开关替代 `if(EXISTS)` 自动发现**：
   - 理由：默认仅启用 `FDM_BUILD_COMMON=ON` 与 `FDM_BUILD_TESTS=ON`，其余 `SMOKE_SHELL/SIMULATOR/SERVER/DATA/CLIENT/EXTENSIONS/INTEGRATION` 默认 `OFF`；开关开启而目录缺失直接 `FATAL_ERROR`，防止未评审模块静默编入工程。
5. **无损整数余数累加器（`1/60000 mg` 单位）**：
   - 理由：`5000 mg/min × 500 ms = 41.666… mg`，直接整除会长期少扣料；采用 64 位整数余数累加器并限制单步输入上限，既杜绝浮点漂移又通过 716 步（`4,296,000,000 mg > UINT32_MAX`）验证跨 32 位累计安全。
6. **答辩代码语法补讲点（按《C++ 语法范围与代码规范参考》§6.3）**：
   - `std::span<const std::uint8_t>`（`codec.h`/`crc32.h`）：仅保存指针与长度的轻量只读视图，不拷贝内存、不拥有缓冲区寿命；配合“先判偏移、再算剩余字节”防止无符号整数回绕；
   - `std::variant` + `std::get_if`（`codec.h`/`codec.cpp`）：类型安全联合体，在 13 类消息结构体间单槽复用，解码时按 `MsgType` 严格绑定具体体类型；
   - `std::array` / `std::map` / `std::deque` / `std::vector<bool>` / `std::all_of`（`contract_state.h/.cpp`）：`array` 存定长 16B UUID 与 32B 参数摘要；`map` 按 `(run_batch_id, ...)` 隔离批次并有序索引淘汰号；`deque` 维护命令与遥测队列 FIFO；`vector<bool>` + `all_of` 判定分片是否全齐且去重不重复占配额；
   - 成员默认初始化 lambda（`models.h` `TelemetrySample::field_states`）：一次性把 15 个字段初始化为 `Valid`（仅 `JobId` 初始为 `NotApplicable`），避免构造遗漏；
   - 显式移位小端与 CRC-32/ISO-HDLC（`codec.cpp`/`crc32.cpp`）：按字节移位拼装 `u16/u32/u64` 不受主机字节序与结构体填充影响；CRC 初值 `0xFFFFFFFF`、反转多项式 `0xEDB88320`、终异或 `0xFFFFFFFF`，仅覆算 44B 帧头 + payload。

---

## 5. 正常流程与异常流程

### 5.1 正常流程
1. **配置初始化**：`loadFleetInitConfigFile()` 读取 `config/default_fleet.example.json` → 解析整数与单位边界、拒收未知字段与重复 `device_id` → 通过 `validateFleetInitConfig()` 输出 100 台初始配置。
2. **帧封包与解码**：上层按通道角色组装 `TypedMessage` → `encodeTypedMessage()` 编码前校验原始宽度、字符串上限（`1024B` 摘要）、枚举与故障掩码及通道载荷上限（`Ctrl <= 64 KiB`、`Data <= 256 KiB`）→ `encodeFrame()` 写 44B 小端帧头并附 4B CRC-32/ISO-HDLC → 接收端 `decodeFrame()` 验魔数 `FDM1`、先验 `channel_role` 再验 `payload_len`、验版本/标志位/保留位/消息角色匹配与 CRC → `decodeTypedMessage()` 逐字段解包并要求 `reader.atEnd()` 无尾随脏字节。
3. **契约状态机运转**：
   - `ChannelSessionTracker` 为控制与数据通道维护独立 `(run_batch_id, channel_gen, last_seq)`，校验序号连续性与 `UINT64_MAX -> 0` 回绕；
   - `ChunkReassembler` 与 `FreshSnapshotReassembler` 接收有序或乱序分片（限最多 512 片、64 个挂起集合、4 MiB 载荷与 4096 个快照设备项），集齐后一次性交付完整批量数据或逐机初态并释放额度；
   - `CommandEvidenceStore` 按本批次单调 `cmd_id` 记录请求参数摘要与当时 `CommandStateEvidence`（含 `exec_status`、`applied_version` 与状态/故障快照），支持同号同参重放与事后查询原执行结果；
   - `TelemetryQueueGuard` 保障控制/心跳优先独立通道，按可注入单调时钟管理数据队列字节与最大年龄。

### 5.2 异常、坏帧与恢复流程
1. **坏帧分层恢复**：
   - 字节不足返回 `NeedMoreData`（`consumed = 0`）等待后续数据；
   - `BadMagic` 或不可信 `BadLength`（超过通道上限或非法角色超通用上限）：不分配大缓冲，返回 `consumed = 1` 从 `start + 1` 逐字节滑动重同步至下一合法 `FDM1`（线上 TCP 收到 `BadLength` 应记本地错误后主动断链重连，不依赖坏头生成可追溯 NACK）；
   - 长度可信且整帧已到齐的语义错误（`BadVersion`、`InvalidFlagsOrReserved`、`UnsupportedMessage`、`ChannelRoleMismatch`）与 `BadCrc`：返回 `consumed = totalBytes` 跳过整帧以免把载荷当流重扫；`shouldEmitErrorNack()` 对 `ErrorNack` 本身返回 `false` 防止递归风暴。
2. **双通道半断与跨代拒收**：任一通道断链换代时仅递增本通道 `channel_gen`，另一通道保持存活；旧批次或旧代迟到包直接拒收；`FreshSnapshot` 缺片期间保持未就绪（数据过期），不伪装为完整百台快照。
3. **命令对账边界**：同号异参返回 `Conflict` 拒收；状态已演进（如 `v10` 插单后 `v11` 取消）查回仍是 `v10` 当时证据；FIFO 淘汰更新 `expiredThroughCmdId_`，查询 `0` 或未到达高号返回 `NotFoundInBatch`，仅 `1 <= cmd_id <= expiredThroughCmdId_` 返回 `EvidenceExpired` 且附真实最早保留号；`CmdQueryResp::Found` 编解码两端均强制外层 `cmd_id == evidence.cmd_id`。
4. **队列背压淘汰**：数据队列触发「最大字节数」或「最大队列年龄」任一上限（先到者生效）时逐出最旧条目，并按 `(run_batch_id, device_id)` 合并生成 `TelemetryGapNotice`（记录丢弃序号区间与饱和计数），不阻塞控制/心跳通路。
5. **`01-A` 图形与托盘降级**：`--safe-2d` 在创建首个 `QQuickWindow` 前切换软件渲染后端并加载不导入 `QtQuick3D` 的 `MainSafe2D.qml`；`--simulate-no-tray` 验证托盘不可用时保留主窗口而不静默退出。

---

## 6. 演示入口到核心代码定位

- **根构建入口**：`CMakeLists.txt` → `fdm_add_enabled_component()`（8 个显式组件开关与缺目录 `FATAL_ERROR`）
- **44B 帧头、CRC 与编解码**：
  - `src/common/protocol.h` → `FrameHeader`、`kFrameMagic`、`kFrameHeaderBytes (44)`、`kFrameCrcBytes (4)`
  - `src/common/crc32.cpp` → `crc32IsoHdlc()`
  - `src/common/codec.cpp` → `maxFrameBytes()`、`encodeFrame()`、`decodeFrame()`、`shouldEmitErrorNack()`、`encodeTypedMessage()`、`decodeTypedMessage()`
- **数据模型与配置校验**：
  - `src/common/types.h` → `FaultBit`（`kValidFaultMask = 0x3F`）、`FieldStatus`、`TelemetryFieldIndex`（15 项）、`ChannelRole`、`MsgType`、`ErrorCode`、`CmdExecStatus`、`CmdQueryStatus`
  - `src/common/models.h` / `models.cpp` → `FieldStateSet`、`TelemetrySample`、`FreshSnapshotItem`、`CommandStateEvidence`、`validateTelemetrySample()`、`validateCommandEvidence()`、`validateFreshSnapshotItem()`、`validateFleetInitConfig()`
  - `src/common/config_loader.cpp` → `loadFleetInitConfigJson()` / `loadFleetInitConfigFile()`
  - `config/default_fleet.example.json` → 100 台设备标准初始化样例
- **亚毫克耗材与状态机契约**：
  - `src/common/filament.h` → `FilamentDeductionAccumulator::addSampleChecked()` / `resetForBatch()`
  - `src/common/contract_state.cpp` → `ChunkReassembler`、`FreshSnapshotReassembler`、`CommandEvidenceStore`、`ChannelSessionTracker`、`TelemetryQueueGuard`
- **契约测试与黄金帧**：
  - `tests/fixtures/raw/golden_frame.hex` → 179B 固定二进制测试帧
  - `tests/common/test_common.cpp` → `CommonContractTests`（15 个契约测试槽：黄金帧、13 类消息往返、证据校验、`queryResponseEvidenceIds`、载荷预算、帧规则、坏帧恢复、四态与耗材、`filamentCheckedSteps` 716 步跨 32 位、重组代次与有界上限、命令证据历史、双通道与队列状态机、配置异常校验）
- **`01-A` 空壳冒烟探针**：
  - `tools/smoke_shell/main.cpp` → 命令行解析、`--safe-2d` 首窗前后端切换、SQLite 读写重开自检、系统托盘与 `--simulate-no-tray`、`--self-test` 结构化验收
  - `tools/smoke_shell/Main3D.qml` / `MainSafe2D.qml` / `assets/Printer_proxy.qml` → 3D 低模承载、安全 2D 兜底页、QML `Shapes` 折线与柱图

---

## 7. 复现条件、预期与实测结果（`【代理自测】`，不代本人签字）

1. **`01-A` 最小空壳离线部署冒烟（`【代理自测】`）**：
   - **环境与步骤**：Windows + MinGW-w64 + Qt 6.12 + Ninja；以 `-DFDM_BUILD_COMMON=OFF -DFDM_BUILD_SMOKE_SHELL=ON` 编译 `fdm_smoke_shell.exe`；`balsam.exe` 离线转换生成 3 个 `.mesh`；`windeployqt --release --compiler-runtime` 打包至含中文与空格的独立构建目录；在清空 Qt/MinGW `PATH` 的隔离进程中分别执行默认 3D、`--safe-2d` 与 `--simulate-no-tray` 自检模式。
   - **预期与实测**：全部 8 项探针通过（`EXIT=0`），`--safe-2d` 进程模块列表核验**未加载 `Qt6Quick3D.dll`**，SQLite 建表写入并重开查询计数一致，无硬编码本机路径。
2. **`01-B` `main` 基线 `B = b88ba6a` 独立复测（`【代理自测】`）**：
   - **环境与步骤**：通道 1 快进合入 `main` 后，于独立隔离目录以 `-DFDM_BUILD_COMMON=ON -DFDM_BUILD_TESTS=ON -DFDM_BUILD_SMOKE_SHELL=ON` 全量共存构建并运行 `ctest --output-on-failure -V`。
   - **预期与实测**：41/41 Ninja 目标 0 警告报错通过；`1/1 Test #1: fdm_common_contracts ... Passed (0.48 sec)`，15 个契约测试槽（连同初始化/清理共 17 项）100% PASS；`golden_frame.hex` 经独立算术核验 CRC-32/ISO-HDLC = `0x7D3DE2EE` 完全匹配。
3. **静态与保护路径核验（`【代理自测】`）**：
   - 25 个文本源码与配置文件核查 `BOM=0`、`CRLF=0`、`NUL=0`、`HARDCODE=0`、`QT_IN_PURE_COMMON=0`；
   - 通道 1 合入前后 A 类 6 个主树受保护文件 Git blob 哈希逐字节一致（`A_CLASS_MISMATCH=0`），`74494ce..b88ba6a` 完整独有历史无“改后又撤”。

---

## 8. 未验证项与已知限制

1. **跨模块运行与系统压测未测**：本基线仅为 `01` 公共基础库与空壳探针；真实双进程 TCP 通信、百台 1×/10× 吞吐、队列候选常量（`16 MiB` / `5000 ms` / `4096` 条命令证据）的实测标定、SQLite WAL 高并发落盘与答辩机真实环境彩排，均须留待 `02`–`07` 在 `M1`–`M5` 实测验证。
2. **已记录的非阻断加固项（留待对应树或 M2 前通道 2 按需完善）**：
   - 线上传入枚举原始字节的逐项合法值白名单校验（目前对关键故障掩码、角色、消息类型、状态已严查，部分辅助枚举可在 `02`/`03` 联调时收紧）；
   - `ChannelSessionTracker` / `TelemetryQueueGuard` 面对非法 `ChannelRole` 枚举值的显式拒收防御；
   - `tools/smoke_shell/main.cpp` 中短周期探针菜单对象 `QMenu` 的显式父对象托管（正式 `05` 托盘实现时须严格规范对象寿命）。
3. **兼容边界**：若后续 `02`–`06` 发现需修改线协议布局或公共语义，禁止私改 `src/common/**`，必须提交破坏性变更单经双核会商与本人裁决后走通道 2 迁移升级。

---

## 9. 说明书素材与 AI 贡献摘要

- **说明书直接复用素材**：
  - 第 3/4 章：44B 小端二进制帧头偏移图、13 类消息清单表、双通道独立代次与坏帧恢复状态转换图、`FieldStateSet` 15×2-bit 位图设计理由、亚毫克 64 位整数余数累加公式；
  - 第 7 章：`01-A` 含中文/空格独立目录清 PATH 离线部署验证与 `01-B` 黄金帧独立复算证据（含 `B1–B5` 静态审查闭环案例）。
- **AI 协作与本人把关摘要**：
  - 由 `00 总协调`（Antigravity `gemini-4-neon`）与 `总指挥 01`（Codex `gpt-6.3-astra xhigh`）完成两轮落地方案会商；`工程树 01`（Codex `gpt-6.3-astra high`）负责实现与自测；
  - 本人拍板确立“先由 `总指挥 01` 只读核实预审隐患再修再送审”与“独立子树 `07` 跨模型异构双审（Neon + Astra）”两项把关机制，先在 `C→C2` 拦截 6 项真缺陷，又在门禁二 Astra r1 成功捕获 5 项高隐蔽阻断（`B1–B5`）并在 `C3→C4` 彻底闭环，显著提升了公共接口基线质量。

---

## 10. 答辩模拟追问（1 问 + 回答要点）

- **考官追问**：*“你们自定义二进制协议为什么不直接把 C++ 结构体 `memcpy` 发出去，偏要自己逐字段按小端移位写？另外收到坏包时，为什么有时只跳过 1 个字节重找帧头，有时又直接跳过整帧？”*
- **回答要点（4 句人话）**：
  1. **防对齐、字节序和平台差异坑**：C++ 结构体有编译器内存对齐填充，且 Windows `GUID` 结构体是混合字节序，直接 `memcpy` 不仅会多发垃圾字节、容易破坏跨模块对齐，还会让 `run_batch_id` 解析错乱；逐字段小端移位 + RFC 9562 原始 16 字节拷贝，让每个字段的线上偏移完全写死，还能用固定的 `golden_frame.hex` 逐字节核对。
  2. **先验角色与长度防内存打爆**：解码器绝不先按包头声称的长度分配内存，而是先验魔数 `FDM1` 和合法通道角色，再校验 `payload_len` 不超限（控制 `64 KiB`、数据 `256 KiB`），从根源防畸形长度导致 OOM 或整数回绕。
  3. **按“长度是否可信”分层恢复**：魔数不对或长度超限时，包头不可信，不能瞎跳，所以只推进 `1` 字节（`start + 1`）滑窗找下一个合法 `FDM1`（真实 TCP 遇坏长度则直接断链重连）；
  4. **可信长度下整帧跳过防污染**：如果长度合法且整帧已经收齐，只是版本号不对、标志位非法、角色错配或 CRC-32 校验失败，说明帧边界本身是可信的，直接消费 `totalBytes` 跳过整帧再读下一帧，避免把错误帧内部数据误扫成假帧头。

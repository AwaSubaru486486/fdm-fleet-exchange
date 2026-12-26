# 10 项交接小抄：`T01B-API-V1.1`（`API-v1.1` 通道 2 升级公共基线 + 3D 冒烟真修）

> - **归档路径**：`docs/handoffs/T01B-API-V1.1-ada8d77-r2.md`（由 `00 总协调` 在主树 `main` 唯一归档；对应 §4.2 破坏性接口变更单 `API-v1 → API-v1.1` 经通道 2 合入 `main` 的正式基线 `B2`）
> - **历史留存原则**：旧基线交接 [T01B-API-V1-b88ba6a-r4.md](T01B-API-V1-b88ba6a-r4.md) 保留原评审历史不覆盖；其 5 处符号笔误与口径勘误单列于本文末尾「附录：旧交接勘误表」。

---

## 1. 任务 ID、需求叶项编号与来源层级

- **任务 ID 演进链**：`T01B-API-V1.1-001`（冻结 `C5`）→ 通道 2 合入 `07` 得 `I1` → 异构双审（`GATE2-V11-REV-NEON` r1 通过、`GATE2-V11-REV-ASTRA` r1 驳回 `ASTRA-B1`/`ASTRA-B2`）→ `T01B-API-V1.1-002`（2 文件精准闭环冻结 `C6`）→ 合入 `07` 得 `I2` → 双审 r2 均返回 `【通过（无阻断）】` → 按通道 2 实入 `main` 得 **`B2 = ada8d77`**。
- **关联需求叶项与来源层级**（仍仅覆盖 `01` 公共契约、根构建护栏与 `01-A` 工具链探针，**不代表 `02`–`07` 业务功能或 `M1`–`M5` 全链路已测通**）：
  - `REQ-B01a` / `B01b3` / `B01c` / `REQ-B02` / `REQ-B07`（主：`任务书` L38–59｜补：`PPT` L73–97、`口述`｜性质：课程强制 + 双通道显式握手换代/在途背压/3D 负例为项目加严）；
  - 为 `REQ-B03a/b`、`REQ-B04`、`REQ-B05`、`REQ-B06` 提供进程内 `03 ↔ 04 ↔ 05` 纯 C++20 公共 DTO、只读/读写分离接口及可选 `06` 扩展插口；
  - `REQ-D01`（主：本人硬约束｜性质：强制）—— `fdm_common` 纯 C++20 零 Qt 依赖，`fdm_common_qt` 仅依赖 `Qt6::Core` 并复用 `QCryptographicHash::Sha256`。

---

## 2. 版本锚点

- **旧公共基线 `B`（`API-v1`）**：`b88ba6ac96a4a9a45e49953b931bd5fe98b9ee32`（`01` 接单起始提交 `S`）
- **通道 2 主线集成锚点 `M`**：`7c954930bbd5ca90019a3bd8b3a298609225e4a4`（公告提交 `L4`）
- **源提交链（分支 `foundation`）**：
  - `C5`：`2f3ab4a503a24bee097cbaa2014beaa97a6407e4`（4 大板块 + 2 条自洽细节，19 文件）
  - `C6`：`f1da0925005d72919c960c12d7172d4f0ac96e19`（闭环 `ASTRA-B1`/`ASTRA-B2`/`NB-1`，仅 2 文件）
- **集成候选链（分支 `integration`）**：
  - `I1`：`589e00070c14fd9dce5388c4b3163633160953a8`（锚点 `7c95493` 合入 `C5`；Astra r1 退回 2 项）
  - `I2`：`ada8d774ad804919353691ace91e5d4823b1b657`（`I1` 合入 `C6`；Astra r2 与 Neon r2 双通过 0 阻断）
- **正式公共基线 `B2`（`API-v1.1`，通道 2 实入 `main`）**：**`ada8d774ad804919353691ace91e5d4823b1b657`**

---

## 3. 改动范围及接口影响

- **改动统计（`7c95493..ada8d77`）**：共 **19** 个白名单文件（新增 3 个、修改 16 个，`+2435/-880` 行）：
  - **新增（3）**：`src/common/console_contracts.h`、`src/common/command_digest.h`、`src/common/command_digest.cpp`
  - **修改（16）**：`CMakeLists.txt`、`config/default_fleet.example.json`、`src/common/CMakeLists.txt`、`src/common/types.h`、`src/common/protocol.h`、`src/common/models.h`、`src/common/models.cpp`、`src/common/codec.h`、`src/common/codec.cpp`、`src/common/config_loader.cpp`、`src/common/contract_state.h`、`src/common/contract_state.cpp`、`tests/common/test_common.cpp`、`tools/smoke_shell/CMakeLists.txt`、`tools/smoke_shell/Main3D.qml`、`tools/smoke_shell/main.cpp`
- **受保护路径核验**：
  - **A 类主树独占文件**（3 份动态总账 + `docs/handoffs/`）：`0` 改动，合入前后 Git blob 哈希逐字节一致（`A_MISMATCH = 0`）；
  - **其他非授权路径**（`docs/协作与验收规范.md`、`原文/`、`README.md`、`.gitignore`、`.gitattributes` 及 `02`–`07` 业务目录）：`0` 改动。
- **下游 `02`–`07` 必须遵守的 `API-v1.1` 契约清单**：
  - 根 CMake 已固定标准静态库目标名 `fdm_server` / `fdm_data` / `fdm_client` / `fdm_extensions`；`05`（`src/client`）唯一持有 `fdm_console` 可执行入口与薄装配（仅在 `TARGET fdm_server AND TARGET fdm_data` 时组装正式程序，单开 `FDM_BUILD_CLIENT=ON` 时仅编 `fdm_client` 与假实现测试；`05` 源码严禁 `#include` `03`/`04`/`06` 私有头，亦严禁把 `Qt6::Quick3D` 写入 `target_link_libraries`）；
  - `02` / `03` 统一采用单端口（`127.0.0.1:18420`，支持 `--config`/`--port`/`--instance` 覆盖）双 TCP 连接按 `HELLO` 角色分流，线协议版本锁定 `1.0`；
  - `02` / `03` 所有遥控均走 `encodeCommandParams` / `decodeCommandParams` + `fdm_common_qt` 的 `computeCommandParamDigest` / `verifyCommandParamDigest`（`QCryptographicHash::Sha256`），四类命令消息（`CmdRequest`/`CmdAck`/`CmdQueryReq`/`CmdQueryResp`）100% 拒绝 `cmd_id == 0`；
  - `02` 须按 `CommandEvidenceStore::evaluateRequest()` → 仅新命令执行一次 → `put()` 一次写入终态证据的串行模式执行；遥测发包前调用 `TelemetryQueueGuard::expireStale()` 并用 `beginSendFront()` / `completeInFlight()` 保护在途帧不可被队列淘汰截断；
  - `03` 仅在握手确认成功后调用 `ChannelSessionTracker::confirmHandshake()` 与重组器 `confirmDataGeneration()`，收帧调用 `FrameDecoder::pushOnline()` + `validateFrameAndBody()`，实时与补录严格经 `SampleBatchReassembler` 按 `MsgType` 分流；
  - `04` 补录去重与冲突检测统一调用 `samplesHaveSameSourceFacts()`（排除 `recv_real_utc_ms`）；`04` / `05` 对 `u64` 标识（`job_id`/`cmd_id`/`sample_seq`）跨 QML JS（`> 2^53`）按十进制字符串无损传递。

---

## 4. 设计理由及关键取舍（附 §6.3 答辩语法补讲点）

1. **纯 C++20 `console_contracts.h` 极简“插座”设计**：将 `03 ↔ 04 ↔ 05` 共享最小 DTO、`IDataReadRepository`（只读给 `05`）/ `IDataRepository`（读写给 `03`）/ `IConsoleController` / `IExtensionProvider` 与 3 个工厂声明集中于 `01`，绝不塞入 SQL/Qt/QML/线程/算法，使三树可零耦合并行编译并在 `07` 无胶水直拼。
2. **反对手写 SHA-256，分层调用 QtCore `QCryptographicHash::Sha256`**：纯库 `fdm_common` 只负责规范化小端字节序列（`encodeCanonicalCommandDigestInput`），`fdm_common_qt` 调用 Qt 官方加密散列 API，既守住纯 C++20 零 Qt 边界，又杜绝手写密码学实现风险。
3. **拒绝普通数据帧按任意更大 `channelGen` 自行踢代，统一锁死「仅握手显式换代」**：`ChannelSessionTracker`、`SampleBatchReassembler` 与 `FreshSnapshotReassembler` 共用同一换代门禁，彻底移除两个无界增长的 `generation_by_key_` 映射，防止异常/乱序大代包误清合法连接与在途快照。
4. **队列背压与重组交付单位对齐**：通过 `beginSendFront()` / `completeInFlight()` 将正在发送的队首移入不可逐出在途区，禁止部分 `release` 后把半帧尾淘汰撕裂；`appendGapNotices()` 按 `(run_batch_id, device_id, reason)` 排序仅合并相交/相邻闭区间（溢出安全），杜绝把仍在队列中的中段序号误报丢失。
5. **`01-A` 3D 冒烟彻底消除假绿**：移除 Qt 6.12 不存在的 `Model.Ready`（原等价于 `undefined === undefined` 恒真），改查官方真实 `bounds` 非空包围盒；显式设 `clipNear: 0.1` 解决默认 `clipNear: 10` 裁掉挤出头问题；实时读取活过 `engine` 析构期的警告列表，并用 PNG 实图 + `--test-missing-mesh` 必败负例双重证伪。
6. **答辩代码语法补讲点（按《C++ 语法范围与代码规范参考》§6.3）**：
   - `std::variant` + `CommandParams`（`<variant>`）：以类型标签单槽承载 5 类遥控参数结构，用 `std::get_if<T>` 安全提取，不匹配返回空指针；
   - `std::unique_ptr`（`<memory>`）：工厂接口返回唯一所有权智能指针，明确关闭逆序（先解绑观察者 → 释放扩展 → 停控制器 → 关数据仓库）；
   - `std::tie`（`<tuple>`）与无捕获 Lambda：对缺口条目按 `(batch_id, device_id, reason, missing_seq_from)` 引用元组零拷贝字典序排序，便于相邻闭区间线性合并。

---

## 5. 正常流程与异常流程

- **正常流程**：`loadFleetInitConfig()` / `validateFleetInitConfig()` 校验 100 台初始配置 → 双 TCP 连接经单端口 `127.0.0.1:18420` 完成 `HELLO` 握手并校验 `1.0` 版本与头体代次 → 调用 `confirmHandshake()` 与 `confirmDataGeneration()` → 逐片接收并由 `FreshSnapshotReassembler` 凑齐百台初态快照（支持冷启动 `sample_seq = 0, live_start_seq = 1`）→ `SampleBatchReassembler` 按 `MsgType` 分流在线 `TelemetryBatch` 与历史 `BackfillBatch`（均要求 `sample_seq >= 1`）→ 遥控命令经 `verifyCommandParamDigest()` + `CommandEvidenceStore::evaluateRequest()` 预判 → 新命令执行一次 → `put()` 一次落盘终态证据并返回双版本一致的 `CmdAck`。
- **异常流程**：
  - 未握手、跨批次、旧代次或未经握手擅自升代的普通帧一律拒收且不污染现役序号，旧连接断开回调不撤销新代；
  - 线上 `FrameDecoder::pushOnline()` 遇 `BadLength` 或“非法角色 + 超过通用上限载荷”（`ChannelRoleMismatch && consumed == 1`）立即置 `disconnect = true`、`stopped_ = true` 截停（保住前帧 A、绝不误吞后帧 B），坏 `ErrorNack` 不递归回错；离线 `push()` 保持滑窗恢复诊断；
  - 四类命令消息（`CmdRequest`/`CmdAck`/`CmdQueryReq`/`CmdQueryResp`）均拒 `cmd_id == 0`；非 `Found` 查询响应严格校验默认构造 `CommandStateEvidence{}`（`CommandExecStatus::Unknown (5)` / `DeviceState::Offline (0)`）；
  - 队列超限或 `expireStale()` 仅淘汰待发区最旧项，不动在途区，按 `(batch, device, reason)` 生成精确不跨中段的 `TelemetryGapNotice`；
  - `01-A` 传入 `--test-missing-mesh` 时 `hasVolume` 检出空包围盒并明确返回 `RESULT=FAIL`（`EXIT=1`）。

---

## 6. 演示入口到核心代码定位

| 核验 / 演示入口 | 相对文件路径 | 核心类 / 函数符号 |
| --- | --- | --- |
| 根构建与防错护栏 | `CMakeLists.txt` | `fdm_add_enabled_component()`、`enable_testing()`、`FDM_REQUIRE_CONSOLE_APP` |
| 进程内公共插座与工厂 | `src/common/console_contracts.h` | `IDataReadRepository`、`IDataRepository`、`IConsoleController`、`IExtensionProvider`、`createDataRepository`、`createConsoleController`、`createExtensionProvider` |
| 协议常量与流事件 | `src/common/types.h`、`protocol.h` | `kFrameMagic`、`kFrameHeaderBytes`、`kFrameTrailerBytes`、`CommandExecStatus`、`kCandidateMaxQueueBytes`、`kDefaultListenHost`、`kDefaultListenPort` |
| CRC 与 5 类遥控编解码 | `src/common/crc32.h/.cpp`、`codec.h/.cpp` | `crc32()`、`encodeCommandParams()`、`decodeCommandParams()`、`encodeCanonicalCommandDigestInput()`、`validateFrameAndBody()`、`FrameDecoder::pushOnline()` |
| QtCore SHA-256 摘要 | `src/common/command_digest.h/.cpp` | `computeCommandParamDigest()`、`verifyCommandParamDigest()` |
| 模型校验与配置加载 | `src/common/models.h/.cpp`、`config_loader.h/.cpp` | `validateFleetInitConfig()`、`validateFreshSnapshotItem()`、`samplesHaveSameSourceFacts()`、`parseFleetInitConfig()`、`loadFleetInitConfig()` |
| 重组、握手换代、幂等与队列 | `src/common/contract_state.h/.cpp` | `SampleBatchReassembler`、`FreshSnapshotReassembler::confirmDataGeneration()`、`ChannelSessionTracker::confirmHandshake()`、`CommandEvidenceStore::evaluateRequest()`、`TelemetryQueueGuard::expireStale()`/`beginSendFront()`/`completeInFlight()` |
| 契约测试与黄金帧 | `tests/common/test_common.cpp`、`tests/fixtures/raw/golden_frame.hex` | `CommonContractTests`（23 契约测试槽，含 init/cleanup 共 25 passed；1117B ASCII 十六进制夹具解出 179B 报文 CRC `0x7D3DE2EE`） |
| 3D 冒烟真修探针 | `tools/smoke_shell/Main3D.qml`、`main.cpp`、`CMakeLists.txt` | `clipNear: 0.1`、`hasVolume()`、`modelReady`、`--screenshot`、`--test-missing-mesh`、`QMenu m_menu` |

---

## 7. 复现条件、预期与实测结果（`【代理自测】`，不代本人签字）

1. **`main` 正式基线 `B2 = ada8d77` 独立全量重建与 `ctest`（`【代理自测】`）**：
   - 环境：Windows + MinGW-w64 (GCC 13.1.0) + Qt 6.12.0 + CMake/Ninja，独立隔离构建目录；
   - 命令：`cmake -DFDM_BUILD_COMMON=ON -DFDM_BUILD_TESTS=ON -DFDM_BUILD_SMOKE_SHELL=ON` → `cmake --build`（42/42 零报错）→ `ctest -N` 确认同时发现早挂子目录测试 `fdm_smoke_shell_selftest` 与 `fdm_common_contracts`（共 2 项）→ `ctest --no-tests=error --output-on-failure -V`：`100% tests passed, 0 tests failed out of 2 (1.46 sec)`，`fdm_common_contracts` 23 个契约测试槽（25 passed / 0 failed / 0 skipped）。
2. **`07` 集成候选 `I1`/`I2` 隔离正负实测与 3D 肉眼核验（`【代理自测】`）**：
   - 正例 3D：`fdm_smoke_shell.exe --self-test --screenshot ...` 返回 `EXIT=0`，成功生成 `108 KB` PNG，经肉眼查图确认青色底座、蓝色门架与顶部黄色挤出头完整居中、无近裁剪缺失；
   - 负例缺件：`fdm_smoke_shell.exe --self-test --test-missing-mesh` 准确报 `[FAIL] Quick3D 低模 — 存在空或缺失的 mesh 包围盒`、`RESULT=FAIL`（`EXIT=1`）；
   - `--safe-2d --simulate-no-tray` 返回 `EXIT=0`（`Software` 后端、未加载 `Qt6Quick3D.dll`、保留主窗口）；
   - CMake 护栏负例：`-DFDM_BUILD_COMMON=OFF -DFDM_BUILD_SIMULATOR=ON` 与 `-DFDM_REQUIRE_CONSOLE_APP=ON` 均以 `FATAL_ERROR` 返回 `EXIT=1`；`-DFDM_BUILD_COMMON=OFF -DFDM_BUILD_SMOKE_SHELL=ON` 独立构建 26/26 且 `ctest 1/1 PASS`。
3. **静态与通道 2 合入核验（`【代理自测】`）**：
   - 19 个变动文件核验 `PATH_VIOL=0`、`A_TOUCH=0`、`BOM=0`、`CRLF=0`、`NUL=0`、`CTRL=0`、`HARDCODE=0`、`QT_OR_BANNED_IN_PURE=0`、`CFG_ENDS_LF=True`；
   - `main` 接收 `I2` 前后 A 类受保护文件 blob 哈希 `A_MISMATCH=0`，完整独有历史无“改后又撤”。

---

## 8. 未验证项与已知限制

1. **业务实现与系统联调仍未开始**：`02`–`07` 真实业务代码、真实 `05` 单开/全量 `±06` 链接、真实双进程 TCP 百台 1×/10× 压测、SQLite WAL 落盘与答辩机干净离线部署包重跑均待后续 `M1`–`M5` 实测。
2. **双审留记非阻断项（留待 `02`–`05` / M2 处理）**：
   - `kCandidateMaxReassemblyBytes`（`4 MiB`）当前未被类型化重组器直接引用（现由集合数 64 + 样本数上限约束），M2 压测时再按实际内存占用统一校准计量口径；
   - `03` 接入 `FreshSnapshotReassembler` 集齐后须核对活动设备覆盖率，防空集合或缺机快照被当作完整百台初态；
   - `tools/smoke_shell/main.cpp` 的 `PASS` 汇总略早于 `engine` 析构，正式 `05` 若需监控析构期警告可在 `engine` 退出作用域后复查。

---

## 9. 说明书素材与 AI 贡献摘要

- **可直接入稿素材**：3D 冒烟修复前后对比（`Model.Ready` 假绿 + `clipNear=10` 顶点距离反推 + 居中渲染 PNG + 缺失 mesh 必败负例）、纯 C++20 `console_contracts.h` 分层插件图、仅握手显式换代状态机图、副作用前幂等预判时序图与精确闭区间缺口合并示意图。
- **AI 协作与本人把关摘要**：本人坚持在放行 `02`–`05` 前先经外部 OrcaBot 审计并要求“辩证性看待 + 请 `总指挥 01` 深度自审”，三方协同暴露了 `B-01`–`B-04`、两处衔接点、6 组契约盲区及 3D 冒烟假绿；随后经 `工程树 01`（`gpt-6.3-astra high`）与 `07` 树跨模型异构双审（`gemini-4-neon high` + `gpt-6.3-astra xhigh`）两轮收敛闭环 `ASTRA-B1`/`ASTRA-B2`/`NB-1` 至 0 阻断通过。

---

## 10. 答辩模拟追问（1 问 + 回答要点）

- **考官追问**：*“你们 `03`（服务）、`04`（数据库）、`05`（大屏界面）在同一个可执行程序里，怎么保证并行开发不打架，而且 `05` 不会越权写数据库、也不会被 `06` 扩展拖死？”*
- **回答要点（4 句人话）**：
  1. **公共插座解耦**：我们在纯 C++20 公共库里用 `console_contracts.h` 统一了 6 个最小数据结构和 4 个纯虚接口，`03`/`04`/`05` 各自编成独立静态库，平时只 `#include` 公共接口、绝不翻彼此目录里的私有头文件。
  2. **读写权限物理隔离**：数据库接口拆成了只读基类 `IDataReadRepository` 和读写子类 `IDataRepository`——只把只读接口交给 `05` 查历史和报表，把读写接口交给 `03` 落盘，编译器层面就堵死了界面越权写库。
  3. **单树也能独立跑测**：`05` 的 `fdm_client` 库只接收注入的接口，平时在自己树里接 Mock 假数据就能独立编译测界面；只有当 `03`/`04`/`05` 三个目标同时齐备时，`05` 的 `main.cpp` 才组装真正的 `fdm_console.exe`。
  4. **`06` 纯插口条件装配**：`05` 源码里不引任何 `06` 头文件，`06` 通过 `IExtensionProvider` 只读插口仅在开启 `FDM_BUILD_EXTENSIONS=ON` 时条件链接进最终程序，关掉 `06` 依然能完整跑基础 2D 和全部必做功能。

---

## 附录：旧交接单 `T01B-API-V1-b88ba6a-r4.md` 勘误表（保留原件不覆盖）

| 旧交接原位置与原写法 | 源码实际核准值（以 `src/common/**` 与规范为准） |
| --- | --- |
| `loadFleetInitConfigFile()` / `loadFleetInitConfigJson()` | 实际函数名为 `loadFleetInitConfig()` / `parseFleetInitConfig()`（`src/common/config_loader.h:17-20`） |
| `kFrameCrcBytes` | 实际常量名为 `kFrameTrailerBytes`（`src/common/types.h:143`，亦同步注明 `kFrameMagic`/`kFrameHeaderBytes` 位于 `types.h`） |
| `crc32IsoHdlc()` | 实际函数名为 `crc32()`（`src/common/crc32.h:8`） |
| `CmdExecStatus` | 实际枚举名为 `CommandExecStatus`（`src/common/types.h:85`） |
| 候选队列上限误写为 `16 MiB` | 源码候选常量 `kCandidateMaxQueueBytes` 实为 `4 MiB`（`src/common/types.h:158-161`） |
| `golden_frame.hex` 简写为 `179B` | 文件本身为 `1117B` ASCII 十六进制文本，解码后为 `179B` 线上二进制帧（CRC `0x7D3DE2EE`） |
| 将非授权禁改文件统称 `A 类` | 按《协作与验收规范》v1.3 §2.4（L87），A 类受保护路径严格仅指「3 份动态总账 + `docs/handoffs/`」；`协作与验收规范.md`、`原文/`、`README.md`、`.gitignore`、`.gitattributes` 属其他非授权禁改路径，单列核验 |

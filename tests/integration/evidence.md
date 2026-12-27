# T07-INT-W1-001 第 1 轮无头实测索引

2026-12-26【代理自测】。Windows 11，Qt 6.12.0，MinGW GCC 13.1.0，CMake 3.30.5，Ninja 1.12.1。
构建启用 COMMON、SIMULATOR、SERVER、DATA、INTEGRATION、TESTS，关闭 CLIENT、EXTENSIONS、SMOKE_SHELL 和 REQUIRE_CONSOLE_APP。
干净构建 83/83，警告 0。根 CTest 5/5 通过，共 133.68 s。单机 37 的后端证据仍待 05 实显查回，M1 未完成。

## 运行定位

在构建目录执行 `ctest --no-tests=error --output-on-failure -V`。单例复现可运行
`src/integration/tests/fdm_integration_tests.exe roundTrip`，将末尾参数换为下表用例名即可。
每次使用独立实例、回环端口和新数据目录，重跑时批号、采样号和耗时可能不同。
本次原件在 `build/int-w1-mingw-qt612/`，同树校验副本在该目录的 `evidence-GmEpMC/`。
留存至总协调完成归档和本人验收，未经授权不清理。下表行号指向本次 `w1-ctest-V.log`。

| 用例 | 验收项 | 行号 | 实测结果 |
| --- | --- | --- | --- |
| roundTrip | 1 | 100–121 | 批次 `a572e9aed71644a8bfa4d85e04235c7d`，命令 3，占位 1 换号为 2，采样 4 重开逐字段相等 |
| motionAndExport | 2、11 | 122–179 | 四类故障各 1 次，取消和完工各 1，1× 和 10× 实收间隔 999–1001 ms，9588 mg，打印 102500 / 观测 155500 ms，CSV 315 行 × 31 列 |
| alarmsAndRules | 3 | 180–217 | 恢复保留徽标，确认清零，改阈值使旧事件失效，低料按 mg 验证，12 s 窗内外提醒次数 1、0、1 |
| resume | 8 | 218–255 | PID 43960 同批续接，规则阈值 27000，命令、任务和事件号递增 |
| silence | 4 | 256–278 | 10× 下 5909 ms 判离线，恢复采样 140，额外启动 0 |
| halfOpen | 5 | 279–315 | 快照 83，补录 62 条含超温 19 条，实时告警 0，原 Live 20 保留，CTRL 半断拒发 |
| reconcile | 6 | 316–356 | 命令 9 丢 ACK，命令 10 取消，二代 CTRL 查得 v10 成功，v11 仍空闲，无重发 |
| failedIntent | 7 | 357–373 | 首次意图提交失败，线上命令 0，遥测继续落库 |
| recovery | 9 | 374–401 | 断链拒绝恢复，重复进程退出 42，异常退出 70，706 ms 识别，换批后旧事件冻结，新进程退出 0 |
| invalidNotices | 10 | 402–428 | 非正常停机原因与非法 ErrorNack 未诱发 NACK，后续插单成功 |

## 校验对象

Git 起点为 `326d93bcf60f4445a434745a5b54709a41e00ec0`，测试入口 `main.cpp` 的 Git blob 为
`ee05ca8846cfe0d390bcd18d6d7d3fdf4dcd9cfa`。本轮无发布包，包摘要不适用。
以下为文件原始字节的 SHA-256。路径相对于原件或副本根目录。

| 文件 | SHA-256 |
| --- | --- |
| `w1-configure.log` | `32337b9996a3adc15dd1f606593d4f951643e447db0ca702c66538e656374b34` |
| `w1-build.log` | `1635c2a1e407da522b6698dbbdde200b0300bef94495c999ada42527c2db736b` |
| `w1-ctest-N.log` | `2208571f89202a4da70cbb0011fbff8b564cdc58569e7d93ab2f31bd96450f70` |
| `w1-ctest-V.log` | `29dd3ade923fd4078b1b0324490f51a9caa6fde64b4a1101e6bb161045425348` |
| `Testing/Temporary/LastTest.log` | `c412cbf3c5307ff7d06e65df802439e4dc39cc921c17ec6867c29b546f61bc76` |
| `src/integration/tests/wave1-GmEpMC/roundTrip-设备 37/history.sqlite` | `c02420990ad44fc574a59d14db384df1a6ef4f0742801cf1fd0288043ed3db84` |
| `src/integration/tests/wave1-GmEpMC/motionAndExport-设备 37/history.sqlite` | `c4ef92b713ed3cf6d8f185bf282a79bcd25f4a8c8c7a5270b35e270ef8237dda` |
| `src/integration/tests/wave1-GmEpMC/alarmsAndRules-设备 37/history.sqlite` | `1a44d7482e21d58fb21d15cdbe674e3b651755476bd8a9d1e27ccaeee415f02e` |
| `src/integration/tests/wave1-GmEpMC/resume-设备 37/history.sqlite` | `a819fb1bd29ad4325551d547b0374ae1bacc1357a514192d014fe31fef588f53` |
| `src/integration/tests/wave1-GmEpMC/silence-设备 37/history.sqlite` | `fe887cd404af0324fca8221416e2348c0cf2bfe9096a40886ebcd0e6af080b87` |
| `src/integration/tests/wave1-GmEpMC/halfOpen-设备 37/history.sqlite` | `f4e13633b060f0df09f65c5a93c32bcab7d52931b148aaa33d3400ba38d6e577` |
| `src/integration/tests/wave1-GmEpMC/reconcile-设备 37/history.sqlite` | `3e92c83e607efeb66e87d8c483f8f06ff0270ebc2ffa57adc4447929b8410f61` |
| `src/integration/tests/wave1-GmEpMC/failedIntent-设备 37/history.sqlite` | `a8aa809199bf9456b0d79c4aacd97b674820842793c1429f3478959235ed194c` |
| `src/integration/tests/wave1-GmEpMC/recovery-设备 37/history.sqlite` | `637c5a53061f9a00e976bb49d58518a68a81ab8cf0c43ee680e7af949ede2021` |
| `src/integration/tests/wave1-GmEpMC/invalidNotices-设备 37/history.sqlite` | `001ac378f2e239d73b27a079ccbc31b5e19a0f42123e1705e55d006ab955b46e` |
| `src/integration/tests/wave1-GmEpMC/motionAndExport-设备 37/设备 37 采样明细.csv` | `03c9d9083b271630e3ab2adc92e2881c4502b4e36189efe29c26fac30cc0f412` |

## T07-INT-W1-002 第 2 轮 I5 无头回归

2026-12-26【代理自测】。起点 `b9087e65a789895b3e0f98630a500d3aa5d30718`，入口 `main.cpp` 的 Git blob 为
`0a768ac4f0b110ddd05fcaffe2f85e769dc4cafc`。本轮未发布包。M1 仍待 05 实显查回，候选另待非作者独立复验。

**I4 补录证据的边界**　上文按原样保留。I4 的 62 条补录和 19 条超温是当次库内观测值。
旧断言只要求存在超温与非超温记录，未逐帧核对线上全集。旧重放还可能占用下一帧的 DATA 序号。
I5 由回环探针独立构建期望集合，合法重放使用 02 的 `REPLAY_SAMPLE`，仅 B10 使用 `SEND_RAW`。

### 干净构建与复现

- 全新空目录 `build/int-w1-i5-mingw-qt612/`。Windows 11、Qt 6.12.0、GNU 13.1.0、Ninja，与 I4 使用相同模块开关。
  配置与构建共 33.406 s，91/91 步。17 个手写集成编译单元均启用 `-Wall -Wextra -Wpedantic`，构建日志无警告。
- 在构建目录运行 `ctest -N` 和 `ctest --no-tests=error --output-on-failure -V`。本次另设遇错停止并用 `-O` 留存日志。
  单例复现沿用上文命令。21 个独立宿主各启真实 02，由 03 和 04 的公共工厂连接及归档，逐例退出码和残留均为 0。
- 原件位于上述构建目录，校验副本在同目录的 `evidence-weVtqP/`。以下行号均指原始 `i5-ctest-V.log`，另有说明的除外。
  定向试跑使用独立目录，未复用 I4。I4 的 16 份原件和对应副本均按原索引复核通过。

| 根 CTest | 行号 | 结果 |
| --- | --- | --- |
| fdm_simulator_unit | 30–31 | 通过，21.65 s |
| fdm_server_unit | 45–46 | 通过，32.37 s |
| fdm_data_unit | 57–118 | 通过，17.11 s，QtTest 47 项通过 |
| fdm_integration_wave1 | 131–785 | 通过，171.90 s，21/21 宿主 |
| fdm_common_contracts | 799–800 | 通过，0.38 s |
| 合计 | 802–804 | 5/5，失败 0，243.42 s |

### I4 原有 11 项复跑

| 验收项 | 用例及行号 | 本次实测 |
| --- | --- | --- |
| 1 | roundTrip 132–155 | 批次 `af881cb4acd847c892d231f41daa6571`，设备 37，命令 3 换号为任务 2，采样 4 在 144、151 行逐字段一致 |
| 2、11 | motionAndExport 156–214 | 1× / 10× / 1×，四故障各 1，取消和完工各 1，9714 mg，打印 103500 / 观测 155500 ms，CSV 315 行 × 31 列 |
| 3 | alarmsAndRules 215–253 | 恢复保留徽标，确认清零，改规失效，低料按 mg 触发，12 s 窗内外提醒次数 1、0、1 |
| 4 | silence 293–328 | 10× 下 5938 ms 离线，5 次空心跳，恢复至采样 140，额外启动 0 |
| 5 | halfOpen 329–366 | DATA 二代快照 82，CTRL 断开时 NotSent，二代可发令，逐条核对见 B13 |
| 6 | reconcile 367–409 | 命令 9 丢回执，命令 10 取消，查得 v10 正在打印，当前 v11 空闲，重发 0 |
| 7 | failedIntent 410–427 | 单点注入首次登记失败，遥控帧和回执均为 0，采样 2–6 仍可查 |
| 8 | resume 254–292 | PID 36576 同批续接，阈值 27000，命令、任务、告警编号递增 |
| 9 | recovery 428–459 | 双断拒绝拉起，重复启动退出 42，异常退出 70，728 ms 识别，换批后冻结旧告警 |
| 10 | invalidNotices 460–496 | 非正常停机与非法诊断未诱发递归回错，紧邻序号实测见 B10 |

### ASTRA-B01 至 B13 定向实证

| 项 | 关键行号 | 实测及断言 |
| --- | --- | --- |
| B01 | 522–544 | readFailure 真空库初始化 6 条规则并发命令 1。关闭后只在隔离库损坏该命令的摘要长度，将原规则表改名留存。重开查询抛出 runtime_error，同批只读、降级、禁发，未分号，旧命令 23 列未变，新规则 0 条 |
| B02 | 545–584 | partialRules 用 SQLite 触发器分别阻断第 2、4 条规则。仅存 1、3 条时均降级禁发。解除后两次重开均为 7 条，保留阈值 31500、版本 12 和设备覆盖规则 3705 |
| B03 | 303–326 | silence 恢复通信后重开，在首次 HELLO 前确认事件 1 得到 Committed，握手及再次重开均保持已确认，徽标为 0 |
| B04 | 602–638、442–457 | boundIdentity 分别扰动隔离续接记录中的批次和指纹。同一 PID 的真实 HELLO 各被拒 4 次，告警仍活跃，命令仍未决。恢复绑定后同批只查一次。recovery 在核实原进程退出后换批 |
| B05 | 152、616、620、399–407、457 | 重开 04 核对正常 Concluded、丢回执的 SentPending、查回 v10 的 Concluded、旧批 UnknownStopped，归档态均为 Committed |
| B06 | 639–666 | backfillCompletion 采样 4 后断 DATA，自然完工 8 经补录抵达，快照 10。重放 8 后重开只计一次完工，无实时告警。另经 04 公共写口尝试以迟到完工覆盖已取消键，仍保留取消命令与时间 |
| B07 | 703–725、726–753、754–781 | onlineTime、offlineTime、unknownTime 的通信分类及两端有效性复算见下表 |
| B08 | 686–702 | lowFilament 余料 192 mg 等于阈值，打印且无告警。74 mg 触发告警仍打印。最后一步不足，累计扣净 300 mg，断料停在 86.26%，剩余 1 s，完工数 0 |
| B09 | 497–521 | overflowGap 真实缓存溢出，保留 103，明确缺口 104–207，随后补回 208–463，下一实时点 464，重开逐键核对 406 条 |
| B10 | 472、478、484、487 | 非法 ShutdownNotice 99、Fault 与非法 ErrorNack 分别跳到 92、93、94，合法 ACK 紧接原序号到 3、4、5，耗时 41、42、42 ms，递归 NACK 为 0 |
| B11 | 667–685 | shutdownTail 在采样 10 上报后 447 ms 请求停机，下一秒报前排空 11–14，包含唯一完工点 13，重开逐条一致，正常退出 0 |
| B12 | 585–601 | observerBarrier 用独立 SQLite 写锁阻塞回调重入的 updateRule，外部解绑等待至少 250 ms。已进入 2 次回调，提交前未返回，解绑后发令并落库，新增回调 0 |
| B13 | 347、353–366 | halfOpen 的两帧 BackfillBatch 共 63 条，逐帧核对源事实及重叠，重开全部 182 个键一致，实时告警 0。重放 DATA 序号 8 后紧邻 9，真实采样 161–180 全部被接收 |

B07 按连续采样的相邻 500 ms 区间独立求和，两端均在线才按左端状态计时。下表的计入和排除时长只统计触及补录点的相邻区间，末两列是重开后全批次总量。单位均为 ms。

| 通信场景 | 补录采样 | offline / data_stale | 计入 | 排除 | 打印 | 观测 |
| --- | --- | --- | --- | --- | --- | --- |
| CTRL 持续在线，DATA 半断 | 5–9 | 0 / 0 | 3000 | 0 | 5500 | 5500 |
| SILENCE 超时，恢复采集后 DATA 先于 CTRL 重连 | 16–19 | 1 / 1 | 0 | 2000 | 1000 | 1000 |
| 主控关闭重开、同进程续接 | 5–9 | 0 / 1 | 0 | 3000 | 1000 | 1000 |

B13 的第一帧含 21–82，末点 82 首收为 Snapshot。第二帧是合法重放的 Live 20。
扣除这两个重叠键，61 条首收为 Backfill，其中 22 条温度高于 26500，19 条同时带超温故障位，另 39 条未超阈。
回环探针按批次、设备、采样序号建立全集并核对无缺口。重放前读到的 101 条记录重开后首收时间和来源均保持不变。
以上数量均来自本次流量，代码不预设冷热条数。

**补充单测日志**　使用同一构建产物按用例名另跑 QtTest，未覆盖根 CTest。
`i5-simulator-focused.log` 第 8–18 行涵盖旧帧在队的缺口顺序、反向诊断、停机和重放，共 11 项通过。
`i5-server-focused.log` 第 14–48 行涵盖快照与补录完工、冲突、未来缺口、未确认停机重试和三类观察者，共 26 项通过。
两份计数均含初始化和清理，无跳过。

### I5 原始字节 SHA-256

以下 29 个路径均相对于本轮原件或校验副本的根目录。数据库和 CSV 仅在本机构建目录保留。
`readFailure` 中的非法长度摘要为该用例刻意保留的复现条件。

| 文件 | SHA-256 |
| --- | --- |
| `i5-configure.log` | `3270734ce9bd3a64e2c75f907037f3d0813c3437d3f9222c012c37ec5663b845` |
| `i5-build.log` | `ed02541dab91b16ab356873cb9fc3063d968db3023dfaad150aa8bd105631775` |
| `i5-ctest-N.log` | `10b37c0871a936afcfa70cbaac47a7aa7ad87b31feccc2c687f4953955fad350` |
| `i5-ctest-V.log` | `31a8f3fef0fe89616b5a0a217615362a584a4f4b214c1488e1d130a6e367cf01` |
| `Testing/Temporary/LastTest.log` | `962752f9d0cf57db45f134b43b8f678076ea18c9601f71054c2244e59a0dd31d` |
| `i5-simulator-focused.log` | `396e1dacf50e5f14f8db843fcd73aaf59b151df0ddce4da96d99f5c97ae0294c` |
| `i5-server-focused.log` | `11852c733f53bfb1d131f236b067bbbc23ddab1b56224ed974d188880b7f8798` |
| `src/integration/tests/wave1-weVtqP/alarmsAndRules-设备 37/history.sqlite` | `e67ac7cb877cb05f2762aeb7baa8f24c4067c5c3f5d985092f8d334c5528ca59` |
| `src/integration/tests/wave1-weVtqP/backfillCompletion-设备 37/history.sqlite` | `5711be0639dc6b74ae96ca8a291e45e43703d9bda352198e7102fc5324965c21` |
| `src/integration/tests/wave1-weVtqP/boundIdentity-设备 37/history.sqlite` | `b9ffbe5a30edd9a4e2ae873468756f0b3a47f0f401d51e1516bb79f0e9f18b28` |
| `src/integration/tests/wave1-weVtqP/failedIntent-设备 37/history.sqlite` | `3fb212e7a1cf808dc05c81c72e7ed1f49bcc9da087fcf55177eedd675183c361` |
| `src/integration/tests/wave1-weVtqP/halfOpen-设备 37/history.sqlite` | `cd6a408a4c5c85518a40e61b3d856f39b5ec893bb901deadcb68342b4aa0fe6c` |
| `src/integration/tests/wave1-weVtqP/invalidNotices-设备 37/history.sqlite` | `11abce913189125e20f5c376879fc10e011f3bcfca7b4e1901429bf9b762ba82` |
| `src/integration/tests/wave1-weVtqP/lowFilament-设备 37/history.sqlite` | `975aa275ace69d7ef42e22ad8e19a507808d8aaf50375ef1a1e3492b9d608514` |
| `src/integration/tests/wave1-weVtqP/motionAndExport-设备 37/history.sqlite` | `33fb6956d2df47f3b9bf35834a13067b9730cf46ea491bd6dc336e9aa7c26caf` |
| `src/integration/tests/wave1-weVtqP/motionAndExport-设备 37/设备 37 采样明细.csv` | `317c90ab15fa015cd55dcde7783a7bf5a0299322d5caf351caef5a8521895029` |
| `src/integration/tests/wave1-weVtqP/observerBarrier-设备 37/history.sqlite` | `f3a7badadc6dba057c4b750629029f14360d41170e5f99686181f20bc65be624` |
| `src/integration/tests/wave1-weVtqP/offlineTime-设备 37/history.sqlite` | `16830152419e3bbccbee7a5b9143a37815262de8505e7fecde72e1c0b3383a15` |
| `src/integration/tests/wave1-weVtqP/onlineTime-设备 37/history.sqlite` | `9cb33380b5aafa09496f1a5cc3b25a8f191fd84e1242feec35fb75148d537d06` |
| `src/integration/tests/wave1-weVtqP/overflowGap-设备 37/history.sqlite` | `ba3e053d990e5c902a2c6d48d4e0986db4144b7c2f9a1d8bea033ee10668a9a4` |
| `src/integration/tests/wave1-weVtqP/partialRules-设备 37/history.sqlite` | `b85055a18a64157d4603699b25c77f2845b91b1f785ea98cc0e671a20307127a` |
| `src/integration/tests/wave1-weVtqP/readFailure-设备 37/history.sqlite` | `cc253516a8cf8b7915d74762812483b9fafb693e150083e879d9139582eaf0aa` |
| `src/integration/tests/wave1-weVtqP/reconcile-设备 37/history.sqlite` | `2ba70260faac3f4d76a2b71a43c7f4ed2fb6ad94ecb50f316959762d2df24ac1` |
| `src/integration/tests/wave1-weVtqP/recovery-设备 37/history.sqlite` | `e6f8b0466d0ecc1c572bc53c71cfa98521dcb6d39f84db6ba7b64a5307dc0ec8` |
| `src/integration/tests/wave1-weVtqP/resume-设备 37/history.sqlite` | `f00646366b115c8a42ac423a3c5d8aebd31a4391b078133fedc221493084c7fe` |
| `src/integration/tests/wave1-weVtqP/roundTrip-设备 37/history.sqlite` | `a7c9487c644dc32a0150b70da067a2d682e2992eb9be0a26214836d6b334d8e5` |
| `src/integration/tests/wave1-weVtqP/shutdownTail-设备 37/history.sqlite` | `e7132758afa34ffcb43cbe2f2198134fe06d7b8a642b89ed0ddd04cbb092e490` |
| `src/integration/tests/wave1-weVtqP/silence-设备 37/history.sqlite` | `48c53054b05dd2787a24862002149e85c591a2080ab174db5224315ee4567c14` |
| `src/integration/tests/wave1-weVtqP/unknownTime-设备 37/history.sqlite` | `8da87a9dfe09602865455188d04857be3cb1cb1020539c49799c8bb8e4a3bb0f` |

## T07-INT-W1-003 第 3 轮 I6 无头收口回归

2026-12-26【代理自测】。起点 `e55930b134e587aca6f5402134d4f4254550c069`，沿 I5 串行合入
02 `fc7e37a9fff194b5402fa711a4b5c3552a60cefe` 与 03 `e40fe3296e1d6cac8d9af5de1533820594f9f17b`。
04 沿用 I5。入口 `tests/integration/main.cpp` 的 Git blob 为 `1dd75ccd7ee9f3086f7ffa59b4ff0423d5be1569`。
本轮只收 A 档 6 组，B 档 R2-02、R2-03、R2-06 留记。M1 仍待 05 实显查回。

### I6 构建与复现

- 全新空目录 `build/int-w1-i6-mingw-qt612/`。Qt 6.12.0、MinGW GCC 13.1.0、CMake 3.30.5、Ninja 1.12.1。
  只在执行进程设置工具路径。模块开关与上文 I4 相同。配置与并行构建共 35.263 s，94/94 步，0 警告。
  按 Ninja 实际编译命令核对，20 个手写集成编译单元均带 `-Wall -Wextra -Wpedantic`。
- 在该构建目录执行 `ctest -N`、`ctest --no-tests=error --output-on-failure -V --stop-on-failure -O i6-ctest-V.log`。
  测试进程设 `QT_FORCE_STDERR_LOGGING=1` 和 `QT_LOGGING_TO_CONSOLE=1`，下列行号指向本轮原始 `i6-ctest-V.log`。
  单例可运行 `src/integration/tests/fdm_integration_tests.exe beforeCoverage`，按表替换用例名。
- I5 的 21 个用例按原顺序全部复跑，追加 7 个隔离宿主。27 个用例使用真实 02，只有确认后异常退出使用独立 CTRL 测试子进程。
  两种流程都运行真实 03、04 公共工厂。Windows Job 逐例核对退出及残留。I4、I5 原索引的 45 份原件和 45 份副本均复核相符。

| 根 CTest | 日志行号 | 实测 |
| --- | --- | --- |
| `fdm_simulator_unit` | 21–131 | 27 项通过，21.97 s |
| `fdm_server_unit` | 136–239 | 65 项通过，55.29 s |
| `fdm_data_unit` | 244–311 | 47 项通过，16.58 s |
| `fdm_integration_wave1` | 316–1169 | 28/28 宿主通过，224.44 s |
| `fdm_common_contracts` | 1174–1216 | 28 项通过，0.42 s |
| 根汇总 | 1218–1220 | 5/5，100%，318.72 s，结束后 0 个 `fdm_simulator.exe` |

### I5 原用例在 I6 的日志定位

| 用例 1–7 | 用例 8–14 | 用例 15–21 |
| --- | --- | --- |
| `roundTrip` 325–350 | `failedIntent` 615–632 | `boundIdentity` 831–867 |
| `motionAndExport` 351–411 | `recovery` 633–666 | `backfillCompletion` 868–895 |
| `alarmsAndRules` 412–452 | `invalidNotices` 667–703 | `shutdownTail` 896–915 |
| `resume` 453–497 | `overflowGap` 704–728 | `lowFilament` 916–934 |
| `silence` 498–533 | `readFailure` 729–757 | `onlineTime` 935–957 |
| `halfOpen` 534–571 | `partialRules` 758–811 | `offlineTime` 958–985 |
| `reconcile` 572–614 | `observerBarrier` 812–830 | `unknownTime` 986–1013 |

### A 档六组实证

| 组 | 用例与关键行 | 结果 |
| --- | --- | --- |
| R2-01 | `exclusiveRestore` 1014–1050，重点 1031、1042 | A 持锁后构造 B。同库同实例的 B 在 A 关闭前后均被拒绝，两次 NotSent，公共仓库读取 0、写入 0。C 续接 PID 24248，原事件 1 保持 RecoveredPhysical 且未确认，命令 3→4，事件 1→2。 |
| R2-04 | `firstOverrides` 1051–1072，重点 1070 | 37 号机持续 285.00 ℃。全场 v1 仍为 265.00 ℃，首次逐机覆盖 v2 调到 300.00 ℃，事件 1 为 InvalidatedByRuleChange。持续规则改到 275.00 ℃，工艺时钟 2000 ms 起的旧窗口作废，新窗口从 4000 到 7000 ms。 |
| R2-05 | `interruptedStart` 1073–1091，重点 1077、1089 | 合法 starting，PID 和创建时刻均为 0。相同映像的错误实例发 4 次 HELLO，确认 0，标记原字节不变。同实例两路 HELLO 均确认，OS 句柄核实 PID 18492 及创建时刻，续接原进程并执行作业 1，额外启动 0。 |
| R2-07、R2-08 | `beforeCoverage` 1092–1115，`snapshotAfterOutage` 1116–1145 | 两次重连都收到快照和同末序号补录。前者在下一拍覆盖前到达，后者在 CTRL 复联后到达。下表逐窗对照。 |
| R2-10、R2-11 | `immediateClose` 1155–1158，`shutdownTail` 912–915，`confirmedAbnormal` 1163–1165 | 前一报告后 449 ms 发出停机，未等待 Stopped，紧接 close，505 ms 返回。重开 SQLite 查回 11–14，唯一完工点 13。Normal 确认后，真实 02 退出 0 归 Stopped，不可恢复。CTRL 测试子进程退出 70 归 CrashedExited，允许恢复。03 套件 225–228 行另证两种退出码。 |
| R2-09 | 根套件 `fdm_simulator_unit` 105、127–131 | `SimulatorTests::diagnosticSequence()` 实跑通过。Fault、Restart 各自独立走序号 10、拒收 100、合法 11 执行，另核对非法诊断与合法 UnsupportedMessage 的收序差异。 |

### 两段时长的独立复算

`wire_time.cpp` 只读取回环探针收到的本批次 37 号机有效心跳和 DATA 载荷。以空闲报告末点和恢复后的完整报告末点
划定查询窗，按采样序号重建 Live、Snapshot 和 Backfill 全集。对快照与补录的重叠键逐字段核对源事实并保留首条来源。
超过 5000 ms 的心跳间隔按上一拍发送 UTC 加超时值、复联首拍发送 UTC 划出左闭右开的离线段。
即使样本序号等于复联首拍末序号，仍按采样 UTC 判断。仅累计相邻且两端在线的工艺时差，左端 Printing 才计打印时长。
打开复查库前已算完期望值。重开后逐键对照来源、采样、离线和陈旧标志，并核对重叠键首收时间，再与同窗统计比对。

| 线路与日志 | 到达顺序与归档 | 线路期望 printing / observed | SQLite 实测 printing / observed |
| --- | --- | --- | --- |
| R2-07，1112–1113 | 10×，上一拍 n=60，快照 n=72 与补录在 3751 ms 到达，下一拍 n=80 在 4145 ms 到达。41 个唯一键中 12 个补录键全部在线，含重叠键。触及补录的 6500 ms 全部计入，其中重叠键两侧 1000 ms。 | 19000 / 20000 ms | 19000 / 20000 ms |
| R2-08，1142–1143 | 1×，上一拍 n=3。复联 CTRL 在 12130 ms 报 n=12，DATA 在 12285 ms 到达。快照 n=12 采于复联心跳发送前 600 ms。当前显示在线，8 个唯一键中 3 个补录键均归档为离线且陈旧，排除 2850 ms，其中重叠键两侧 1900 ms。 | 1900 / 2850 ms | 1900 / 2850 ms |

### I6 原始字节 SHA-256

原件位于上述 I6 构建目录，数据子目录为 `src/integration/tests/wave1-iozaXX/`，副本在 `evidence-iozaXX/` 下按相同相对路径保存。
`i6-db-check.log` 记录根测试结束后以只读连接独立核对的结果。第 4、36 行查回两组重叠键，第 9、12 行核对命令、事件与规则，
第 7、15–18、33 行核对进程标记和唯一完工点。第 38 行汇总 28 份 SQLite 的 `quick_check`，失败 0。
原件与副本共 35 对，逐对按文件原始字节校验。日志、数据库和导出文件留在本机构建目录。

| 文件 | SHA-256 |
| --- | --- |
| `i6-configure.log` | `bbada0e4fc6903450dd3961c9ad8a5968242f02637c74bad50d619592e721a17` |
| `i6-build.log` | `f2da4cbc7ce0e223e786d6ea76e736718e66c9b21e607ad8d717d3f0304b6a6d` |
| `i6-ctest-N.log` | `5d7bababde0fdc92f9293dc107ae5e1f1730f16f9b8ae65da5555bee16fd6051` |
| `i6-ctest-V.log` | `33a5607a7d322751dff924a7a2fed318665ff3d4b9d7eba6bc7ff961a08ad47a` |
| `Testing/Temporary/LastTest.log` | `4f495e86a6dd842bce535b902cd296578ccbdb1e47e5f3f763f6df5148dd6b6e` |
| `i6-db-check.log` | `eb195d2f5fd596e95bf6ea1c2205fc0c6f5b18b88b663feb381a63e2dd8e5c0a` |
| `src/integration/tests/wave1-iozaXX/alarmsAndRules-设备 37/history.sqlite` | `a9f51a170a2266e7d337eca8ad4fc1238e92d52d190afb6b7f97b57a3859a153` |
| `src/integration/tests/wave1-iozaXX/backfillCompletion-设备 37/history.sqlite` | `45cac47b246fc56677562cac8413e76c7701b1f3c7f50bf64d037018f934ff90` |
| `src/integration/tests/wave1-iozaXX/beforeCoverage-设备 37/history.sqlite` | `678570026403943aa9798e8e8b5060132718218b5127b2c1f687e5026c5e15d5` |
| `src/integration/tests/wave1-iozaXX/boundIdentity-设备 37/history.sqlite` | `038d7d641f9130d03b8661d586916d7d10ec159013da9634ac743d6c4a8dde64` |
| `src/integration/tests/wave1-iozaXX/confirmedAbnormal-设备 37/history.sqlite` | `3d97e406619ef204474534b0560f7ffa36655cf24b9f661519284b82c4161ab3` |
| `src/integration/tests/wave1-iozaXX/exclusiveRestore-设备 37/history.sqlite` | `2c6aeae3b0da96584cc2fad1b2eb886aa9fd2fbd4566a4cc446201a66a823325` |
| `src/integration/tests/wave1-iozaXX/failedIntent-设备 37/history.sqlite` | `d1b98c0577196a89cd2ab570e8df4f90f85dceddffaa4531888e7643d11b0bad` |
| `src/integration/tests/wave1-iozaXX/firstOverrides-设备 37/history.sqlite` | `5ff66e8edf3af71ae4ac93f83af2b920f90d820ab817c4421473ffdec567af66` |
| `src/integration/tests/wave1-iozaXX/halfOpen-设备 37/history.sqlite` | `d34b4fc1d98dd7e586519314430e1879de6b4d235d64fe36eafd28b1c88c2c7a` |
| `src/integration/tests/wave1-iozaXX/immediateClose-设备 37/history.sqlite` | `8c437a9e75fbaec59bf83badd188c8f9dfe50a60d05557d6ef00c66c7865c9ab` |
| `src/integration/tests/wave1-iozaXX/interruptedStart-设备 37/history.sqlite` | `d3f143dfc070c21985d61e25debb6fcb1540def99be4e15b59a609ddb342b916` |
| `src/integration/tests/wave1-iozaXX/invalidNotices-设备 37/history.sqlite` | `f7e6b05da8245f24c23f4cd5bbfa2910678d9495c2100cb63df18ead323df9c7` |
| `src/integration/tests/wave1-iozaXX/lowFilament-设备 37/history.sqlite` | `46bcc562ab234436808ee4f6b4f6a1d63cf58934d2c027a8c81512d82e73af30` |
| `src/integration/tests/wave1-iozaXX/motionAndExport-设备 37/history.sqlite` | `9b8512e0ee12f5d7730586208d9b95e148db2f4a20c6f65d1f397b1e8568e510` |
| `src/integration/tests/wave1-iozaXX/motionAndExport-设备 37/设备 37 采样明细.csv` | `77cd5a259c3b2c95a635a3a542766c15feb9cf2a3927542e11cb48480301cde7` |
| `src/integration/tests/wave1-iozaXX/observerBarrier-设备 37/history.sqlite` | `cfd3dd10f7fa61b375223e7f37001b978fdbf7ad5155282ca311da73ef262de0` |
| `src/integration/tests/wave1-iozaXX/offlineTime-设备 37/history.sqlite` | `ec9e9a2f8d3a7e78651cf0a26f87f67de191aa6cc89cfaa92a20415f9987d9cb` |
| `src/integration/tests/wave1-iozaXX/onlineTime-设备 37/history.sqlite` | `2269bfce620a6ff929ef756a2061ea2e794ec4556eac5dbb09d99925315d8840` |
| `src/integration/tests/wave1-iozaXX/overflowGap-设备 37/history.sqlite` | `5987e57175301ffe5e861d8306594dc93ede6873bee2b61f1fc11ff55db713e1` |
| `src/integration/tests/wave1-iozaXX/partialRules-设备 37/history.sqlite` | `d82015d5f9c12c33e3c07d2a3011229ef0fb23d6d0eb5cee9c4e27f17248a779` |
| `src/integration/tests/wave1-iozaXX/readFailure-设备 37/history.sqlite` | `d742fb6471b96ebd9c2dd9e4ffaa39ed780c3d8dd38696c3b0c4521cb44b711d` |
| `src/integration/tests/wave1-iozaXX/reconcile-设备 37/history.sqlite` | `ec72ab97c1b7620a98ef64d118dd7e10604ec24d2526af32994cf1f793acb6ce` |
| `src/integration/tests/wave1-iozaXX/recovery-设备 37/history.sqlite` | `5b09b4f2ef475956ebff618925d924f6f0eb6021bfc51e61ce38ed48679d9e54` |
| `src/integration/tests/wave1-iozaXX/resume-设备 37/history.sqlite` | `62642608a1f2d19059d224bf76551ee648c70acd956a87f3581e7db4ce12ca8f` |
| `src/integration/tests/wave1-iozaXX/roundTrip-设备 37/history.sqlite` | `e6a7e76be687565bf66fed3bff423b7966ad59968ab56b651a320fdc5d5f1bac` |
| `src/integration/tests/wave1-iozaXX/shutdownTail-设备 37/history.sqlite` | `0212b443fa98882789bf4214b6b57a933da69ebb88512394c3615370ac289cb3` |
| `src/integration/tests/wave1-iozaXX/silence-设备 37/history.sqlite` | `7e8d94b0399becc5527309fc4f8db3e43109b56e1038ddef4d6ab6b4077162cc` |
| `src/integration/tests/wave1-iozaXX/snapshotAfterOutage-设备 37/history.sqlite` | `56400bd97f6f37c300462d2958702d5d950328e26b760c37022e4b153984bd27` |
| `src/integration/tests/wave1-iozaXX/unknownTime-设备 37/history.sqlite` | `41f7617256a64e553f1227064ffc8b5987ed5b30cd87e9052ae555fbb83b8ecb` |

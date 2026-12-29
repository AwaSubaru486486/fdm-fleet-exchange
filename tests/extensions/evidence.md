# T06-EXT-002 只读报告验证

本轮在 `30ae776` 上整改，后端基线为 I9 `98c684e`，公共契约与 B3 相同。测试通过 `createExtensionProvider()` 创建报告对象。06 的库只链接 `fdm_common_qt`。联编测试另用 `fdm_data` 的公共工厂建立临时文件库，全程不引入私有头或直接执行 SQL。

## 复现

使用 Qt 6.12.0、MinGW 13.1 x64 和 Ninja。在仓库根目录运行以下 PowerShell 命令。独立构建用空目录，把 `FDM_BUILD_DATA` 设为 `OFF`。联编改用另一个空目录并设为 `ON`。06 的库和测试都启用 `-Wall -Wextra -Wpedantic`。

```powershell
$env:Path = '<QT6_DIR>\bin;<CMAKE_BIN>;<NINJA_BIN>;' + $env:Path
$env:Path = '<MINGW_BIN>;' + $env:Path
$env:QT_FORCE_STDERR_LOGGING = '1'
cmake -S . -B build/ext-check -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<QT6_DIR> -DCMAKE_CXX_FLAGS=-Werror -DFDM_BUILD_COMMON=ON -DFDM_BUILD_EXTENSIONS=ON -DFDM_BUILD_TESTS=ON -DFDM_BUILD_DATA=ON
cmake --build build/ext-check --parallel 6
ctest --test-dir build/ext-check --no-tests=error --output-on-failure -V
```

## 读数与预测

- `report()` 拒绝跨批、空批次和反向窗口。合法请求对历史、告警和规则各读取一次。公共仓储接口不提供三次读取之间的一致快照，规则取查询时的版本。
- `zones`、`heat_map`、`refill_forecast` 只列窗口内有样本的设备。`latest_state` 沿用 B3 的设备状态整数，缺失时为 `null`。区级计数只统计 A 至 D，告警按批次和事件号去重，未采到遥测的机位仍可贡献已登记的告警。
- 单机窗口在 `window.device_id` 标明目标，覆盖分母为 1，有样本时未知数为 0，空窗为 1。四区仍保留各自的机位范围，只有目标所在区的预期数为 1，未查询区的预期数和未知数均为 0。全场分母是 100 与最大实见 ID 中较大者，真实机位清单由 05 掌握。
- 热力按字段保留窗口内最后一个有效、在线、新鲜的值，附来源序号。利用率用连续样本的工艺时间差，区间归左端状态。区域均值按有该维度读数的设备计算。离线与过期标记可同时成立。历史分析不改变 03 的实时状态。
- 预测依据历史末点，不能据此证明窗尾仍在线。速率只取最后一段连续打印样本。缺口、时间停滞或回退、换料、缺测、非打印态、活动断料位、完工帧、任务号有效位切换或有效任务号变化均截断回扫。连续两点及以上的余料持平且当前有效流量为正时，可用瞬时流量。单点不外推。进度和剩余时间均有效且已达 100%、剩余 0 秒的打印末帧按完工处理。
- 有效余料为 0 才记 `dry`，两项 ETA 均为 0。正余料伴活动断料位时保留实测质量，停止外推且不判任务缺料，即使该位由 03 在原始掩码缺测时保留也一样。
- 对正余料，已达或低于阈值（`<=`）即记 `below_threshold` 预警且到阈时间为 0。03 严格按 `<` 触发低料告警，06 不产生告警。高于阈值但预测不能完成当前任务时记 `warning`。区级补料紧急数只计 `dry`、`below_threshold` 和 `warning`。能否预测耗尽由 `eta_calculable` 单独表示。
- 按设备与规则 ID 保留最高版本，仅采纳工艺时钟、低于触发、余料字段的 `OverLimit`。优先单机，再用全场。同作用域取最高版本，同版本选较小 ID。只有非唯一输入才可能同一键同版本给出两个不同阈值，此时取较高值以保持顺序无关。无适用规则时明确标注 `fallback_default`。

## R1 反例复测

新用例在旧实现上先测得 21 项通过、11 项失败。下表列出修正后直接通过公共接口检查的结果。

| 用例 | 输入和断言 |
| --- | --- |
| `positiveRunout`、`retainedRunout`、`clearedRunout` | 800000 mg 故障机无 ETA，499999 mg 故障机仅到阈时间为 0。复打单点不外推，再连续打印 2 秒消耗 200 mg 后得到 360 g/h。 |
| `printAfterIdle`、`newPrintSegment` | 7 个待机点后，以第 8 至 10 点的 191 mg / 2 秒计算 343.8 g/h，19997 秒任务判缺料。利用率依然按左端归属，打印 2 秒、观测 9 秒。 |
| `unrelatedRules`、`ruleOrder`、`persistedThresholdRules` | 变化率规则 7 的 900000 mg 不参与低料判断。真实 WAL 重开后采用规则 5 的 500000 mg，到阈 596 秒。测试逐条确认提交状态和空的回执详情，防止同键冲突混入。 |
| `thresholdBoundary`、`completedJob` | 499999、500000、500001 mg 在每秒消耗 500 mg 时，到阈时间依次为 0、0、0.002 秒。完工帧不继续预测。 |

任务短缺使用整数比较。设末点正余料为 M 毫克，耗量为 C 毫克，耗时为 T 毫秒，任务还需 S 秒。先算 P = C × S，两因子均为 32 位无符号整数。比较 T ÷ 1000 与 P ÷ M 的整数商，相等时再比较 M × (T % 1000) 和 1000 × (P % M)。左侧严格更小才判短缺，余数的两个乘积都小于 2⁴²。瞬时流量按一分钟的耗量和 60000 毫秒代入。浮点 ETA 只供显示。

| `largeIntegerBoundary` 的 M、C、T、S | 预期与实测 |
| --- | --- |
| 24999999、21175000、400000001、472255 | 左积比右积小 1，判 `warning` |
| 7205761、7205761、10000001000、10000001 | 两积相等，判 `ok` |
| 1000000、48000000、206158430160000、4294967295 | 两积均超过 64 位且相等，判 `ok`。时长减 1 毫秒后判 `warning` |

## WAL 报告样例

`persistedWindow` 中 37 号机在 4 工艺秒内从 800 g 降至 798 g，采用单机 600 g 阈值。每秒消耗 0.5 g，到阈值还需 396 工艺秒，耗尽需 1596 工艺秒。以下为该机的 `refill_forecast` 条目。

```json
{
  "device_id": 37,
  "remaining_mg": 798000,
  "remaining_g": 798,
  "threshold_mg": 600000,
  "threshold_g": 600,
  "threshold_rule_id": "5",
  "threshold_rule_version": 2,
  "threshold_source": "device_override",
  "consumption_rate_g_per_process_h": 1800,
  "rate_source": "measured_consumption",
  "eta_calculable": true,
  "eta_to_threshold_process_s": 396,
  "eta_to_empty_process_s": 1596,
  "short_for_current_job": false,
  "status": "ok",
  "uncalculable_reason": ""
}
```

## 计时范围

两个 `hundredThousandSamples` 用例都构造 100 台设备各 1000 点，用单调计时器测一次 `report()`，包含仓储读取和 UTF-8 JSON 序列化，排除造数、写库及调用方解析。假仓储按设备交错、序号倒序返回数据。WAL 测试通过 04 逐条提交并验证临时目录回收。上述用例未运行 05 界面，提取的 JSON 校验条件来自 `4dcecde`。

## T06-EXT-002 本机复测（2026-12-28，Windows 11）

在 `build/ext-r2-standalone` 与 `build/ext-r2-wal` 分别配置 Release 和 `-Werror`。检查生成的编译命令，06 业务源和测试都启用了 `-Wall -Wextra -Wpedantic`，库的 Qt 组件只有 Core。两种构建均无编译警告。下表计数包含 Qt Test 的初始化和清理项。默认和详细输出两次运行使用相同的测试二进制文件。

| 运行方式 | 根 CTest | 06 Qt Test | 10 万点报告单次耗时 |
| --- | --- | --- | --- |
| 独立，默认启动 | 2/2，0.55 s | 32 项通过 | 假仓储 18.96 ms |
| 独立，详细输出 | 2/2，1.07 s | 32 项通过 | 假仓储 11.22 ms |
| 联编，默认启动 | 3/4，119.56 s | 单测 32 项、WAL 5 项通过 | 假仓储 20.19 ms，WAL 483.68 ms |
| 联编，详细输出 | 3/4，115.72 s | 单测 32 项、WAL 5 项通过 | 假仓储 12.20 ms，WAL 375.35 ms |
| 联编，详细输出复跑 | 3/4，118.99 s | 单测 32 项、WAL 5 项通过 | 假仓储 19.09 ms，WAL 447.55 ms |

以上联编中公共契约均通过，唯一失败项是未链接 06 的 `fdm_data_unit`。默认输出在 `readAfterWrite(memory)` 通过后超时，首次详细输出记录到 `closeBothQueues()` 进入，分别耗时 90.06 s 和 90.07 s。两次对应的 Windows 应用日志均记录 `fdm_data_tests.exe` 在 `Qt6Core.dll` 中的 `0xc0000005`，偏移 `0x290e98`。详细输出复跑也在 90.07 s 超时。具体根因待查，04 的代码、用例、断言和超时配置均未改动。

每个构建目录的 `final-default.log` 和 `final-verbose.log` 留存本机 CTest 输出。联编详细输出复跑记录在 `verbose-repeat.log`。加入上文 CTest 命令的 `-O <日志路径>` 参数可保存日志。详细输出使用文末的测试启动器。

## 旧候选 30ae776 的本机结果（2026-12-28，Windows 11）

| Release 配置 | 根 CTest | 06 Qt Test | 10 万点报告耗时 |
| --- | --- | --- | --- |
| 独立，默认启动 | 2/2，0.87 s | 16 项通过 | 假仓储 21.83 ms |
| 联编，默认启动 | 3/4，04 超时 | 单测 16 项、WAL 4 项通过 | 假仓储 12.07 ms，WAL 377.92 ms |
| 联编，Qt Test 详细文本输出 | 4/4，83.49 s | 单测 16 项、WAL 4 项通过 | 假仓储 11.18 ms，WAL 313.23 ms |

独立和联编分别完成 26、43 步构建，编译警告均为 0。另行对全仓强加 `-Wall -Wextra -Wpedantic` 时，受保护的 `tests/common/test_common.cpp` 有 11 条既有的聚合初始化警告。上表沿用各模块自己的警告选项，另加全局 `-Werror`。

默认启动时，独立的 `fdm_data_tests.exe` 多次在 `readAfterWrite(memory)` 通过后达到 90 s 限时。Windows 应用日志同期记录该进程在 `Qt6Core.dll` 的访问冲突 `0xc0000005`，偏移 `0x290e98`。该目标未链接 06。直接运行 04 测试并指定 `-v1 -o -,txt` 时 52/52 通过。以下对照复测在构建目录中用 CMake 3.30.5 的测试启动器添加相同输出参数，原样返回测试进程退出码。用例、断言和超时均未更改。对照通过仍不能排除默认启动时的问题，具体原因待 04 排查。

```powershell
$launch = 'powershell.exe;-NoProfile;-NonInteractive;-Command;& {param($test) & $test -v1 -o ''-,txt'' \; exit $LASTEXITCODE}'
cmake -S . -B build/ext-check "-DCMAKE_TEST_LAUNCHER=$launch"
cmake --build build/ext-check --parallel 6
ctest --test-dir build/ext-check -V --no-tests=error
```

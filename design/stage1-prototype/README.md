# FDM-Fleet SCADA · 阶段一前端原型

基线：`K10 = 5bd944e64771ac83a396ce85644d13a3b4970169`。只新增本目录，没有改动目录外的任何文件。

全部用模拟数据跑，不接真实设备，也不接后台。**不能拿它给成品的刷新率或流畅度做背书。**设计思路见 [DESIGN.md](DESIGN.md)。

## 怎么打开

直接双击 `index.html`（用 file:// 打开就行），不需要构建，不需要联网，也不依赖第三方库。

- 推荐窗口：16:9 桌面，1920×1080；最小 1440×810。
- `index.html?safe-2d`：模拟 `--safe-2d` 启动，只有平面视图。
- 演示剧本：点底栏「开始」，按 → / ← 键切换章节。
- 演示场景：点顶栏右侧的滑杆图标，可以切换控制通道断开、遥测通道断开、模拟器崩溃、存储降级、下一条回执丢失、历史查询失败。
- 主题：顶栏右侧切换明暗，刷新后会保留。

## 视图清单

| 视图 | 内容 |
| --- | --- |
| 顶栏 | 控制和遥测两条通道各自的通断；模拟器四态；存储状态；运行批次；工艺时钟和真实时钟；1×/10× 倍速；三个生命周期按钮：启动/续接、崩溃恢复、结束整场演示 |
| 车间 · 3D | 正交相机下的四个分区，每区 25 台，共 100 台。光从左后方打来，机身三面分明暗，地面有柔和投影和工位格线。拖动旋转，滚轮缩放，Shift+拖动平移，单击选中时镜头会飞过去。「全景」按钮回到全景。图层可切状态、热力（喷头温度）、补料前瞻（料量环）。左上角是区域聚合 |
| 车间 · 平面 | 和 3D 是同一套布局，只是从正上方看。切换时镜头先转到正上方再淡入，选中的设备保持不变。排列可选「按位置」或「异常优先」 |
| 单机详情（右栏） | 四项独立状态；喷头和热床两条温度曲线，纵轴自动缩放，越过阈值的那段标红；六项读数；任务/层数/进度/剩余时间；剩余料量和补料预测；未确认告警；五类遥控；该设备最近的指令。3D 里有一条虚线从选中的机器连到这一栏 |
| 交互 | 鼠标停在任意一台上（3D 或平面），会浮出迷你卡片：状态、温度、进度、剩余、料量、故障和未确认告警。在告警等页面点设备号，会回到车间，镜头飞到那台。出现新的严重告警时，车间其余部分压暗 1.5 秒，只亮出事的那台 |
| 告警 | 页签分待确认、活动中、本批次、全部，可按级别筛选。阶段和确认状态分两列显示，提醒列区分「已提醒」和「窗口内抑制」。可以导出告警 CSV |
| 指令账本 | 生命周期轨道；「当时执行证据」「现在设备状态」「存档」三栏分开显示 |
| 历史检索 | 可以组合筛选内容、设备、时间段、批次、级别；「查询为空」和「查询失败」分开显示；按同一筛选口径导出 CSV |
| 统计 | 设备利用率、任务完成率（分母为 0 时显示「— 不可计算」）、耗材消耗、独立故障事件、耗材趋势、故障 TOP5、区域利用率、任务终态 |
| 规则 | 全场默认规则和单机覆盖规则；可改阈值、持续时长、变化率和抑制窗；每条标明走工艺钟还是真实钟；显示落库回执（待写 → 已提交，或失败保留旧版本） |
| 视觉① | 备选拓展，只留了入口 |

## 契约字段映射（K10 `console_contracts.h` / `models.h` / `types.h`）

模拟数据沿用 C++ 结构体的字段名和枚举值。之后接线时把 `scripts/mock.js` 里的 `window.Fleet` 换成桥接层就行，视图不用改名。

| 界面元素 | 契约来源 |
| --- | --- |
| 方块填充 / 运行态 | `DeviceVisualState.sample.device_state`、`progress_centi_pct` |
| 虚线框 + 去色 | `DeviceVisualState.offline` |
| 斜纹 / 「待确认」 | `DeviceVisualState.data_stale`；首拍未到（交接单 `seenValidBeat`）时不显示离线 |
| 红色角旗 / 3D 红色光柱 | `DeviceVisualState.active_fault_mask`（6 位） |
| 角标形状和计数 | `unacknowledged_count` + `highest_unacknowledged`（圆 = 提示，三角 = 警告，菱形 = 严重） |
| 「—」加点状下划线 | `TelemetrySample.field_states[*]` 为 `Missing` / `Invalid` / `NotApplicable` |
| 顶栏健康条 | `ConsoleHealthState` 全部字段；按钮能否点只看 `can_dispatch_command` / `can_recover_simulator` |
| 指令账本 | `CommandDispatchRecord.lifecycle` / `exec_status` / `evidence` / `archive_status` |
| 告警表 | `AlarmRecord.phase`（4 态）和 `acknowledged` 分开；冻结的 `severity` / `effective_threshold`；`reminder_count` |
| 规则编辑 | `AlarmRule`（`device_id = 0` 表示全场默认）→ `IConsoleController::updateRule` → `PersistReceipt` |
| 历史 / 统计 | `IDataReadRepository::history / alarms / commands / tasks / statistics` 加 `HistoryQueryFilter` |
| u64 ID | `job_id` / `cmd_id` / `sample_seq` 一律用十进制字符串（契约要求，避开 JS 的 2^53 精度上限） |

## 设计假设

1. 原型用静态 HTML/CSS/原生 JS 写，不写 QML（依据 DEC-014：视觉构思不受 Qt/QML 约束）。3D 画在 Canvas 2D 上，用正交投影加画家算法实现，不引 WebGL 或第三方引擎。俯仰角转到 90° 就是平面图。
2. 状态叠加：四项独立状态各走一条视觉通道。离线用虚线框加去色，过期用斜纹，故障用红角旗，未确认用角标；运行态用填充。故障角旗和告警角标不参与去色，离线或过期时也不会被盖住。离线和数据过期互相独立：遥测还在、控制断了的时候，只显示离线、不画斜纹，详情里写明「心跳已超时，遥测仍在到达」。
3. **告警 CSV 导出**：K10 的 `exportHistory()` 导出的是遥测明细，不是告警。原型里的告警导出按钮可以正常点，按当前筛选生成告警 CSV。工程接入时由 05 前端把 `alarms(filter)` 查回的结果直接写成 CSV，不用改公共契约。
4. 耗材趋势按工艺小时分桶。真实接入时对每个时间桶各调一次 `statistics()`。
5. 设备利用率 = `printing_ms / observed_ms`。任务完成率 = 完成数 /（完成 + 取消）。两项的分母为 0 都显示「— 不可计算」，和有效分母算出来的 0% 区分开。
6. 车间分为 A–D 四区，每区 5×5，坐标是模拟的；06 的空间映射还没定。补料前瞻沿用 03 的低料阈值 500 g，按当前挤出流量推算还有多少工艺分钟会降到阈值以下。
7. 倍速只影响工艺时钟。离线判定、心跳和通信类判定都按真实时钟走，满 5 个真实秒算离线。
8. 只有重启模拟器（启动、崩溃恢复）才会换运行批次。换批次时，旧批次里还在活动的告警标成「批次结束·恢复未知」，还在待核的指令归档为「结果未知，停止自动对账，不补发」。
9. 设备名沿用配置文件里的英文名（`Printer 001`…），界面文字用中文。
10. 图标取自 Kubai Icons 线性图标（MIT 许可，版权声明保留在 `scripts/icons.js` 开头）。
11. 标题字体打包了思源宋体（Noto Serif SC SemiBold）的子集，约 190 KB，SIL OFL 1.1 许可，许可证在 `fonts/OFL.txt`。这样答辩机上不会掉成系统宋体。子集只包含原型里用到的字；改文案后要重新生成子集（命令：`pyftsubset NotoSerifSC-SemiBold.otf --text-file=<原型全部源码> --flavor=woff`）。

## 进度来源

依据三本总账：`docs/需求验收与说明书索引.md`、`docs/决策与基线台账.md`、`docs/AI使用记录.md`，以及交接单 `docs/handoffs/T07-INT-W1-98c684e-r6.md`。百台 10×、60 秒无头摸底已经通过，不改变 K10 基线。

## 文件

```
design/stage1-prototype/
├── index.html
├── README.md / DESIGN.md
├── tokens/design-tokens.json   颜色、字体、间距、圆角、动效（明暗两套）+ 状态语法 + 数据诚实规则
├── tokens/tokens.css           同一份 token 的 CSS 变量
├── fonts/                      思源宋体子集（OFL）与许可证
├── styles/app.css
└── scripts/
    ├── icons.js   线性图标（MIT）
    ├── mock.js    按契约生成的模拟车间：物理、告警引擎、指令对账、规则回执、生命周期
    ├── twin.js    3D 车间渲染（Canvas 2D）
    └── app.js     界面与演示剧本
```

## 截图

`screenshots/` 下是 1920×1080 的实际渲染截图：`3d-light.png`、`plan-light.png`、`3d-dark.png`，以及演示剧本第 4 章告警处置时的 `alarms-dark.png`（1512 宽）、新严重告警时的聚焦效果 `fault-spotlight.png`、从告警页点设备号后镜头飞过去的 `camera-focus.png`。

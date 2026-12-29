// 由 tools/qml.mjs 从 js/contract.js 生成，别手改。数值与 src/common/types.h、console_contracts.h 一致
.pragma library

const DeviceState = {
    Offline: 0,
    Idle: 1,
    Printing: 2,
    Paused: 3,
    Fault: 4,
    Stopping: 5
};
const deviceStateInfo = {
    0: { label: "无读数", short: "无", icon: "state-Offline" },
    1: { label: "空闲", short: "空闲", icon: "state-Idle" },
    2: { label: "打印中", short: "打印", icon: "state-Printing" },
    3: { label: "已暂停", short: "暂停", icon: "state-Paused" },
    4: { label: "故障", short: "故障", icon: "state-Fault" },
    5: { label: "停止中", short: "停止", icon: "state-Stopping" }
};

const FaultBit = {
    HotendOverTemperature: 1,
    BedOverTemperature: 2,
    NozzleClog: 4,
    FilamentRunout: 8,
    HeaterFailure: 16,
    MotorStall: 32
};
const faultBitInfo = {
    1: { label: "热端超温", short: "热端", icon: "fault-HotendOverTemperature" },
    2: { label: "热床超温", short: "热床", icon: "fault-BedOverTemperature" },
    4: { label: "喷嘴堵塞", short: "堵塞", icon: "fault-NozzleClog" },
    8: { label: "耗材断料", short: "断料", icon: "fault-FilamentRunout" },
    16: { label: "加热失效", short: "加热", icon: "fault-HeaterFailure" },
    32: { label: "电机堵转", short: "电机", icon: "fault-MotorStall" }
};

const AlarmSeverity = {
    Info: 0,
    Warning: 1,
    Critical: 2
};
const alarmSeverityInfo = {
    0: { label: "提示", short: "提示", icon: "sev-Info" },
    1: { label: "警告", short: "警告", icon: "sev-Warning" },
    2: { label: "严重", short: "严重", icon: "sev-Critical" }
};

const FieldStatus = {
    Valid: 0,
    Missing: 1,
    Invalid: 2,
    NotApplicable: 3
};
const fieldStatusInfo = {
    0: { label: "有效", short: "有效", icon: "check" },
    1: { label: "缺测", short: "缺测", icon: "field-Missing" },
    2: { label: "读数无效", short: "无效", icon: "field-Invalid" },
    3: { label: "不适用", short: "不适用", icon: "field-NotApplicable" }
};

const SampleSource = {
    Live: 0,
    Backfill: 1,
    Snapshot: 2
};
const sampleSourceInfo = {
    0: { label: "实时", short: "实时", icon: "src-Live" },
    1: { label: "断线后补录", short: "补录", icon: "src-Backfill" },
    2: { label: "快照", short: "快照", icon: "src-Snapshot" }
};

// TelemetryFieldIndex 的序号；prop 是 TelemetrySample 里的字段名，原始值 ÷ div = 人读的数
const TelemetryFieldIndex = {
    HotendTemperature: { n: 0, prop: "hotend_temperature_centi_c", label: "热端温度", short: "热端", unit: "°C", div: 100, digits: 1 },
    BedTemperature: { n: 1, prop: "bed_temperature_centi_c", label: "热床温度", short: "热床", unit: "°C", div: 100, digits: 1 },
    HeaterPower: { n: 2, prop: "heater_power_centi_pct", label: "加热功率", short: "功率", unit: "%", div: 100, digits: 1 },
    FanSpeedCentiPct: { n: 3, prop: "fan_speed_centi_pct", label: "风扇转速", short: "风扇", unit: "%", div: 100, digits: 0 },
    FeedRate: { n: 4, prop: "feed_rate_centi_mm_s", label: "进给速度", short: "进给", unit: "mm/s", div: 100, digits: 1 },
    MaterialFlow: { n: 5, prop: "material_flow_mg_per_min", label: "挤出流量", short: "流量", unit: "g/min", div: 1000, digits: 2 },
    CurrentLayer: { n: 6, prop: "current_layer", label: "当前层", short: "层", unit: "层", div: 1, digits: 0 },
    TotalLayers: { n: 7, prop: "total_layers", label: "总层数", short: "总层", unit: "层", div: 1, digits: 0 },
    Progress: { n: 8, prop: "progress_centi_pct", label: "进度", short: "进度", unit: "%", div: 100, digits: 1 },
    RemainingTime: { n: 9, prop: "remaining_time_s", label: "剩余时间", short: "剩余", unit: "秒", div: 1, digits: 0 },
    RemainingFilament: { n: 10, prop: "filament_remaining_mg", label: "剩余耗材", short: "余料", unit: "g", div: 1000, digits: 0 },
    ConsumedDelta: { n: 11, prop: "filament_consumed_delta_mg", label: "本拍耗材", short: "耗材", unit: "mg", div: 1, digits: 0 },
    JobId: { n: 12, prop: "job_id", label: "任务号", short: "任务", unit: "", div: 1, digits: 0 },
    DeviceState: { n: 13, prop: "device_state", label: "运行态", short: "状态", unit: "", div: 1, digits: 0 },
    FaultMask: { n: 14, prop: "fault_mask", label: "故障位", short: "故障", unit: "", div: 1, digits: 0 }
};

// FieldStateSet::bits：每个字段两位。先看状态再看数值，不是 Valid 时数值是 0，直接显示就成了假 0
function fieldStatus(bits, index) {
    return (bits >>> (index * 2)) & 3;
}

// 故障掩码按位拆开，次序同头文件
function faults(mask) {
    const out = [];
    for (const name in FaultBit)
        if (mask & FaultBit[name])
            out.push(faultBitInfo[FaultBit[name]]);
    return out;
}

// 秒 → 时:分
function duration(seconds) {
    const m = Math.max(0, Math.round(seconds / 60)), mm = m % 60;
    return Math.floor(m / 60) + ":" + (mm < 10 ? "0" : "") + mm;
}

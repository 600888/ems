# 首页运行概览

`/monitor/dashboard` 面向具备整站访问范围和 `monitor.read` 权限的用户。实时监视每次请求结束 3 秒后再刷新，切换页面或演示模式时取消旧请求。监视页面只读。

## 查询整站指标

`POST /api/monitor/dashboard` 使用现有会话和 CSRF 校验。请求中的 `device_id` 是站根 ID。省略 `bindings` 可使用自动匹配。以下示例手动指定送出为正的电网功率，其他指标仍自动查找。

```json
{
  "device_id": "station-main",
  "bindings": {
    "grid": { "device": "meter-a", "point": "pcc-active-power", "reverse": true }
  }
}
```

后端根据站根 `cfg_device.config_revision` 复用或重建运行目录，从 `cfg_point_yc` 的语义编码、编码和名称查找匹配项。英文大小写不敏感。同一指标有多个不同候选点时，需在「测点设置」中选择一项。请使用全站汇总测点，避免把单台设备功率当成全站功率。服务不会累加各设备读数。

| 指标键 | 自动匹配编码 | 返回单位 | 含义 |
| --- | --- | --- | --- |
| `pv` | `pv_power` | MW | 发电为正 |
| `grid` | `grid_power` | MW | 购电为正，上网为负 |
| `storage` | `storage_power` | MW | 放电为正，充电为负 |
| `load` | `load_power` | MW | 用电为正 |
| `voltage`、`frequency` | `bus_voltage`、`grid_frequency` | kV、Hz | 母线电压和电网频率 |
| `installed`、`peak` | `pv_capacity`、`load_peak` | MW | 光伏装机容量和今日负载峰值 |
| `soc`、`soh` | `soc`、`soh` | % | 全站 SOC 和电池健康度 |
| `availableCharge`、`availableDischarge` | `charge_available`、`discharge_available` | MWh | 可充和可放电量 |
| `generation`、`consumption` | `pv_energy_today`、`load_energy_today` | MWh | 今日光伏发电量和负载用电量 |
| `charge`、`discharge` | `charge_today`、`discharge_today` | MWh | 今日充电量和放电量 |
| `purchase`、`feed` | `import_today`、`export_today` | MWh | 今日购电量和上网量 |

自动匹配“并网有功”时按送出为正换算。手动绑定按所选设备和遥测点 ID 同时校验归属，只有四条功率支路允许开启 `reverse`。设置按账号和站点保存在浏览器，每次查询携带，不修改工程配置。

## 读取结果与排查

响应 `data` 包含 `station_device_id`、`queried_at_ms` 和 `metrics`。每个指标包含 `unit`、`quality` 和 `value`，有样本时附带毫秒时间 `timestamp`。启用且单位匹配的点还会返回 `source.device`、`source.point` 和 `source.scale`。例如送出 1600 kW 的电表按系数 -0.001 换算后显示上网 1.60 MW，接口值为 -1.60。

| 质量 | 处理 |
| --- | --- |
| `good` | 使用换算后的值，零功率停止箭头 |
| `unbound`、`ambiguous` | 检查汇总测点编码或手动选择来源 |
| `unresolved`、`unit_mismatch`、`disabled` | 检查归属、单位及设备、通道、测点启用状态 |
| `missing`、`stale`、`invalid` | 检查采集进程、采样时间、样本质量和数值范围 |

非正常读数返回 `null`，对应支路停动。若返回 `realtime_scope_mismatch`，检查 Web 实时库作用域与站根编码是否一致。

[历史曲线](history.md) 按来源设备查询同一遥测点，沿用 `source.scale` 换算方向和单位。采样间隔 5 分钟，每分钟刷新。历史服务未就绪时单独提示，实时流向继续刷新。活动告警和控制模式分别使用 `/api/alarms/query` 与 `/api/strategy/query`，各自执行权限校验。

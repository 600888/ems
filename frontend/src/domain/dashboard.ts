import type { ChartSeries } from '@/types/ui'

export const branches = ['pv', 'grid', 'storage', 'load'] as const
export type Branch = (typeof branches)[number]
export const labels = { pv: '光伏', grid: '电网', storage: '储能', load: '负载' }

export const legend = {
  pv: '光伏发电',
  grid: '电网  购电 (+) / 上网 (−)',
  storage: '储能  放电 (+) / 充电 (−)',
  load: '负载用电',
}

// 首页与策略的功率约定一致。主接线图的“并网有功”以送出为正，读入时反向。
export const metrics = {
  pv: ['光伏功率', 'MW', 'pv_power'],
  grid: ['电网功率', 'MW', 'grid_power'],
  storage: ['储能功率', 'MW', 'storage_power'],
  load: ['负载功率', 'MW', 'load_power'],
  voltage: ['母线电压', 'kV', 'bus_voltage'],
  frequency: ['电网频率', 'Hz', 'grid_frequency'],
  installed: ['光伏装机容量', 'MW', 'pv_capacity'],
  peak: ['今日负载峰值', 'MW', 'load_peak'],
  soc: ['全站 SOC', '%', 'soc'],
  soh: ['电池健康度', '%', 'soh'],
  availableCharge: ['可充电量', 'MWh', 'charge_available'],
  availableDischarge: ['可放电量', 'MWh', 'discharge_available'],
  generation: ['光伏发电量', 'MWh', 'pv_energy_today'],
  consumption: ['负载用电量', 'MWh', 'load_energy_today'],
  charge: ['今日充电量', 'MWh', 'charge_today'],
  discharge: ['今日放电量', 'MWh', 'discharge_today'],
  purchase: ['今日购电量', 'MWh', 'import_today'],
  feed: ['今日上网量', 'MWh', 'export_today'],
} as const

export type Metric = keyof typeof metrics
export const metricKeys = Object.keys(metrics) as Metric[]
export type Readings = Partial<Record<Metric, number>>

export interface Source {
  device: string
  point: string
  reverse?: boolean
}

export type Sources = Partial<Record<Metric, Source>>
export type PowerSource = Source & { key: Branch; scale: number }

export function flowState(key: Branch, power?: number) {
  const valid = power != null && Number.isFinite(power)
  const idle = !valid || power === 0
  const inward = key === 'load' ? power! < 0 : power! > 0

  const states = {
    pv: ['发电', '反送'],
    grid: ['购电', '上网'],
    storage: ['放电', '充电'],
    load: ['回馈', '用电'],
  }

  return {
    direction: idle ? 'idle' : inward ? 'in' : 'out',
    state: !valid ? '未知' : idle ? '待机' : states[key][inward ? 0 : 1],
    duration: idle ? 0 : Math.max(0.48, 1.35 / (1 + Math.sqrt(Math.abs(power!)) * 0.48)),
  }
}

export function scaleFor(key: Metric, unit: string) {
  const target = metrics[key][1]
  if (unit === target) return 1
  if (target === 'kV' && unit === 'V') return 0.001

  if (target === 'MW' || target === 'MWh') {
    if (unit === 'k' + target.slice(1)) return 0.001
    if (unit === target.slice(1)) return 0.000001
  }

  return null
}

export interface DashboardMetric {
  unit: string
  quality:
    | 'unbound'
    | 'ambiguous'
    | 'unit_mismatch'
    | 'unresolved'
    | 'good'
    | 'disabled'
    | 'missing'
    | 'stale'
    | 'invalid'
  value: number | null
  timestamp?: number
  source?: Source & { scale: number }
}

export interface DashboardResult {
  station_device_id: string
  queried_at_ms: number
  metrics: Partial<Record<Metric, DashboardMetric>>
}

export function resolveReadings(station: string, data: DashboardResult) {
  if (data.station_device_id !== station || !Number.isFinite(data.queried_at_ms))
    throw new Error('电站响应不匹配')

  const readings: Readings = {}
  const powers: PowerSource[] = []

  for (const key of metricKeys) {
    const row = data.metrics[key]
    if (!row || row.unit !== metrics[key][1]) continue

    if (row.quality === 'good' && row.value != null && Number.isFinite(row.value))
      readings[key] = row.value
  }

  for (const key of branches) {
    const row = data.metrics[key]
    const source = row?.source

    if (
      row?.unit === 'MW' &&
      source?.device &&
      source.point &&
      Number.isFinite(source.scale) &&
      source.scale !== 0
    )
      powers.push({ key, ...source })
  }

  const qualities = branches.map((key) => data.metrics[key]?.quality)

  const status = qualities.includes('ambiguous')
    ? '多个候选点，请设置来源'
    : qualities.some((q) => q === 'unresolved' || q === 'unit_mismatch')
      ? '请检查测点设置'
      : qualities.every((q) => q === 'unbound')
        ? '未匹配功率测点'
        : branches.some((key) => readings[key] == null)
          ? '部分功率无数据'
          : '实时更新'

  return { readings, powers, status }
}

export const formatValue = (n?: number, digits = 2) => (n == null ? '—' : n.toFixed(digits))

export function chartSeries(
  key: Branch,
  timestamps: number[],
  values: (number | null)[],
): ChartSeries {
  return {
    name: labels[key],
    color: 'var(--' + key + ')',
    step: key === 'storage',
    timestamps,
    values,
  }
}

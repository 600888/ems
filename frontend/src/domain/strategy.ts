import type {
  Change,
  Mode,
  Period,
  Regulation,
  Schedule,
  Section,
  StrategySection,
  Settings,
  Source,
  Workspace,
} from '../types/strategy.ts'

export const tabInfo = {
  plan: ['计划曲线', 'chart-no-axes-combined'],
  manual: ['手动模式', 'sliders-horizontal'],
  grid: ['AGC / AVC', 'radio-tower'],
  vpp: ['虚拟电厂', 'cloud'],
  dispatch: ['其他调度', 'satellite-dish'],
} as const

export const sources: Record<Mode, Source[]> = {
  local: ['plan', 'manual'],
  remote: ['grid', 'vpp', 'dispatch'],
}
export const modes = [
  { value: 'local', label: '本地模式', icon: 'monitor' },
  { value: 'remote', label: '远程模式', icon: 'radio-tower' },
] as const
export const regulation = {
  agc: { title: 'AGC', kind: '有功', label: '自动发电控制', unit: 'kW', icon: 'activity' },
  avc: { title: 'AVC', kind: '无功', label: '自动电压控制', unit: 'kvar', icon: 'zap' },
} as const

export function modeOf(source: Source): Mode {
  return sources.local.includes(source) ? 'local' : 'remote'
}

export function controlName(source: Source | null) {
  return source
    ? (modeOf(source) === 'local' ? '本地' : '远程') + ' · ' + tabInfo[source][0]
    : '未接管'
}

export function navigation(mode: unknown, tab: unknown, reg: unknown) {
  const current: Mode = mode === 'remote' ? 'remote' : 'local'
  const visible = sources[current]
  const active = visible.find((k) => k === tab) ?? visible[0]
  const grid: Regulation = reg === 'avc' ? 'avc' : 'agc'
  return { mode: current, tab: active, grid, section: active === 'grid' ? grid : active }
}

export const signed = (v: number | null | undefined) =>
  v == null || !Number.isFinite(v) ? '—' : (v > 0 ? '+' : '') + Number(v.toFixed(3))

export const clock = (minutes: number) =>
  String(Math.floor(minutes / 60)).padStart(2, '0') + ':' + String(minutes % 60).padStart(2, '0')

export function minute(value: string) {
  if (value === '24:00') return 1440
  if (!/^([01]\d|2[0-3]):[0-5]\d$/.test(value)) return NaN

  return Number(value.slice(0, 2)) * 60 + Number(value.slice(3))
}

export function stationClock(time: number, zone: string) {
  return new Intl.DateTimeFormat('en-GB', {
    timeZone: zone,
    hour: '2-digit',
    minute: '2-digit',
    second: '2-digit',
    hourCycle: 'h23',
  }).format(time)
}

export function scheduleApplies(plan: Schedule, time: number, zone: string) {
  if (!plan.enabled || !plan.periods.length) return false

  const day = new Intl.DateTimeFormat('sv-SE', {
    timeZone: zone,
    year: 'numeric',
    month: '2-digit',
    day: '2-digit',
  }).format(time)

  if (day < plan.from || day > plan.to) return false

  const weekday = new Date(day + 'T00:00:00Z').getUTCDay()
  const weekend = weekday === 0 || weekday === 6
  return plan.repeat === '每天' || plan.repeat === (weekend ? '周六至周日' : '周一至周五')
}

export function periodError(p: Period, others: Period[]) {
  if (
    !Number.isInteger(p.start) ||
    !Number.isInteger(p.end) ||
    p.start < 0 ||
    p.end > 1440 ||
    p.start >= p.end
  )
    return '时间格式为 HH:mm，结束时间须晚于开始时间，跨日请拆段。'
  if (!Number.isFinite(p.power)) return '请输入有效功率'

  const i = others.findIndex((s) => p.start < s.end && s.start < p.end)
  if (i < 0) return ''

  const s = others[i]
  return (
    '与 ' +
    clock(s.start) +
    ' – ' +
    clock(s.end) +
    ' 重叠 ' +
    (Math.min(p.end, s.end) - Math.max(p.start, s.start)) +
    ' 分钟'
  )
}

export function parsePeriods(csv: string) {
  const lines = csv.trim().split(/\r?\n/)
  if (/^开始时间,结束时间,/.test(lines[0])) lines.shift()
  if (!lines.length || lines.length > 1440) throw Error('请导入 1 至 1440 个时段')

  const result: Period[] = []

  for (const [i, line] of lines.entries()) {
    const fields = line.split(',').map((s) => s.trim())
    if (fields.length !== 3 || !/^[-+]?\d+(\.\d+)?$/.test(fields[2]))
      throw Error('第 ' + (i + 1) + ' 段须填写开始时间、结束时间和功率')

    const p = { start: minute(fields[0]), end: minute(fields[1]), power: Number(fields[2]) }
    const error = periodError(p, result)
    if (error) throw Error('第 ' + (i + 1) + ' 段 ' + error)

    result.push(p)
  }

  return result.sort((a, b) => a.start - b.start)
}

export function planSegments(plan: Schedule) {
  return plan.periods.map((p, i) => {
    const next = plan.periods[i + 1]
    const endPower = plan.interpolation === 'linear' && next?.start === p.end ? next.power : p.power
    const energy = ((p.power + endPower) * (p.end - p.start)) / 120
    // 线性段过零时，分开积分两侧的充放电量。
    const crossing = p.power * endPower < 0
    const area = (p.end - p.start) / (120 * (Math.abs(p.power) + Math.abs(endPower) || 1))
    return {
      ...p,
      endPower,
      energy,
      positive: crossing ? Math.max(p.power, endPower) ** 2 * area : Math.max(0, energy),
      negative: crossing ? Math.min(p.power, endPower) ** 2 * area : Math.max(0, -energy),
    }
  })
}

export function validate(section: StrategySection, settings: Settings) {
  const config = settings[section]
  if (section === 'manual' && !settings.manual.reason.trim()) return '请填写操作原因'
  if (
    Object.values(config).some(
      (v) => v == null || v === '' || (typeof v === 'number' && !Number.isFinite(v)),
    )
  )
    return '请完整填写有效参数'
  if ('from' in config && config.from > config.to) return '结束日期不能早于开始日期'

  switch (section) {
    case 'plan': {
      const { name, periods, enabled } = settings.plan
      if (!name.trim()) return '请输入计划名称'
      if (enabled && !periods.length) return '请先添加时段'

      for (const [i, p] of periods.entries()) {
        const error = periodError(p, periods.slice(0, i))
        if (error) return error
      }

      break
    }
    case 'manual': {
      const m = settings.manual
      if (!Number.isInteger(m.minutes) || m.minutes <= 0 || m.minutes > 1440)
        return '手动时长应为 1 至 1440 分钟'
      if (m.direction !== 'idle' && !(m.power > 0)) return '功率必须大于零'

      break
    }
    case 'agc':
    case 'avc': {
      const g = settings[section]
      if (g.min >= g.max) return '功率上限须大于下限'
      if (g.validSeconds <= 0 || g.heartbeat <= 0) return '有效期和超时须为正数'

      break
    }
    case 'export': {
      const e = settings.export
      if (
        Math.min(e.allowed, e.margin, e.hysteresis, e.stable) < 0 ||
        Math.min(e.interval, e.timeout) <= 0 ||
        e.timeout < e.interval
      )
        return '限值和裕量不能为负，周期须大于零，超时不能短于周期'

      break
    }
    case 'demand': {
      const d = settings.demand
      if (
        d.limit <= 0 ||
        d.window <= 0 ||
        !Number.isInteger(d.window) ||
        1440 % d.window !== 0 ||
        d.lead < 0 ||
        d.lead >= d.window * 60 ||
        d.margin < 0 ||
        d.margin >= (d.limit * d.window) / 60 ||
        (d.instant && d.cap <= 0)
      )
        return '请检查需量上限、能量裕量及调节提前量'

      break
    }
    case 'vpp':
      if (settings.vpp.validSeconds <= 0 || settings.vpp.heartbeat <= 0)
        return '请检查指令有效期和心跳超时'
      break
    case 'dispatch':
      if (settings.dispatch.heartbeat <= 0) return '心跳超时须大于零'
  }

  return ''
}

export function canTakeOver(w: Workspace, source: Source, platform?: string) {
  if (!w.canControl || !w.ready[source]) return false
  if (source === 'vpp')
    return w.platforms.some(
      (p) => p.value === platform && p.ready && p.online && p.access === 'control',
    )
  if (source === 'grid') return w.settings.agc.enabled || w.settings.avc.enabled
  if (source === 'plan') return scheduleApplies(w.settings.plan, w.time, w.zone)

  return true
}

export function configChange(
  settings: Settings,
  section: Exclude<Section, 'manual'>,
  reason?: string,
): Change {
  const value = settings[section]
  if (!value) throw new Error('该项配置不可用')

  return { kind: 'configure', section, value, ...(reason ? { reason } : {}) }
}

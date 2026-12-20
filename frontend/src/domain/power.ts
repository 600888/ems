import type {
  PowerTab,
  PowerSettings,
  PowerReadings,
  Soc,
  Limits,
  Transformer,
  Emergency,
  Loss,
  Peer,
} from '@/types/power'

export const powerTabs = {
  limits: ['并网功率调节', 'arrow-left-right'],
  demand: ['需量控制', 'gauge'],
  export: ['防逆流', 'corner-up-left'],
  overload: ['变压器保护', 'shield-check'],
  backup: ['备用电策略', 'battery-charging'],
  soc: ['SOC 保护', 'battery-medium'],
  di: ['DI 功率调节', 'cable'],
  fault: ['异常策略', 'triangle-alert'],
} as const satisfies Record<PowerTab, readonly [string, string]>

export const powerKeys = Object.keys(powerTabs) as PowerTab[]
export const socModes = [
  { value: 'socGrid', label: '并网' },
  { value: 'socIsland', label: '离网' },
] as const

export const peers = [
  { value: 'dispatchLoss', label: '第三方调度' },
  { value: 'lcLoss', label: '本地控制器 LC' },
  { value: 'loggerLoss', label: '数据采集器' },
] as const

export const actions = { zero: '零功率输出', hold: '保持当前值', stop: '整站停机' }
export const stopModes = { stop: '逆变器停机', trip: '逆变器停机及电池脱扣' }
export const contacts = { open: '断开', closed: '闭合' }
export const restartModes = { manual: '保持停机，等待人工启动', auto: '自动启动' }

export const options = (entries: Record<string, string>) =>
  Object.entries(entries).map(([value, label]) => ({ value, label }))

export const powerHelp: Record<PowerTab, string> = {
  limits: '取电为正，馈网为负。限值输入正数，趋势图按实际方向显示。',
  demand: '按站点时区对齐固定窗口，上网电量不抵扣购电量。',
  export: '并网点购电为正，上网为负。EMS 调节不能替代现场逆功率保护。',
  overload: '保护触发阈值按变压器容量与有功折算系数计算。请核对现场铭牌参数。',
  backup: '并网期间预留备用电量，补电触发 SOC 必须低于备电保护 SOC。',
  soc: '并网与离网参数分别保存。SOC 上限须比下限至少高 7 个百分点。',
  di: '更改急停设置前，请核对现场接线、触点状态和设备支持的恢复方式。',
  fault: '各类通信对象独立配置，仅保存当前选中的通信对象。',
}

export function powerNavigation(key: unknown, part: unknown) {
  const tab = powerKeys.find((k) => k === key) ?? 'limits'
  const mode = socModes.find((m) => m.value === part)?.value ?? 'socGrid'
  const peer = peers.find((p) => p.value === part)?.value ?? 'dispatchLoss'
  const section = tab === 'soc' ? mode : tab === 'fault' ? peer : tab
  return { tab, mode, peer, section }
}

export const fmt = (v: number | null | undefined) =>
  v == null || !Number.isFinite(v) ? '—' : Number(v.toFixed(3)).toLocaleString('en-US')

export const threshold = (t: Transformer) => t.capacity * t.factor

export function feedLimit(l: Limits, rated: number | null) {
  if (l.feed === 'unlimited') return null
  if (l.feedUnit === 'kW') return l.feedMax

  return rated === null ? null : ((rated + (l.external ? l.externalKw : 0)) * l.feedMax) / 100
}

const between = (n: number, lo: number, hi: number) => Number.isFinite(n) && n >= lo && n <= hi

export function socError(s: Soc, island: boolean) {
  if (!between(s.min, 0, 100) || !between(s.max, 0, 100) || s.max < s.min + 7)
    return 'SOC 上下限须在 0% 至 100% 之间，且相差至少 7 个百分点。'
  if (!s.sync) return ''
  if (s.max > s.highStop) return 'SOC 上限不能超过上限二级保护值 ' + s.highStop + '%。'
  if (s.min < s.lowStop) return 'SOC 下限不能低于下限二级保护值 ' + s.lowStop + '%。'
  if (
    ![
      s.lowStop,
      s.lowResume,
      s.lowWarn,
      s.lowReset,
      s.highReset,
      s.highWarn,
      s.highResume,
      s.highStop,
    ].every((n) => between(n, 0, 100))
  )
    return '各级保护和恢复值须在 0% 至 100% 之间。'
  if (
    !(
      s.lowStop <= s.lowWarn &&
      s.lowStop < s.lowResume &&
      s.lowResume <= s.lowReset &&
      s.lowWarn < s.lowReset &&
      s.lowReset < s.highReset &&
      s.highReset < s.highWarn &&
      s.highReset <= s.highResume &&
      s.highResume < s.highStop &&
      s.highWarn <= s.highStop
    )
  )
    return '请检查各级保护值和恢复值的顺序。'
  if (!island && (!between(s.recharge, 0, 100) || s.recharge >= s.lowStop))
    return '主动补电 SOC 应低于下限二级保护值。'

  return ''
}

function lossError(l: Loss, peer: Peer) {
  if (peer === 'lcLoss' && l.action !== 'zero') return '本地控制器仅支持零功率输出。'
  if (
    peer !== 'lcLoss' &&
    (![l.timeout, l.window, l.count].every((v) => Number.isInteger(v) && v > 0) ||
      l.timeout > l.window * 1000)
  )
    return '超时、计数窗口和次数须为正整数，单次超时不能超过计数窗口。'
  if (l.action === 'zero' && !between(l.ramp, 0, 600)) return '降至零功率用时须在 0 至 600 秒之间。'

  return ''
}

export function powerError(
  section: keyof PowerSettings,
  s: Partial<PowerSettings>,
  readings?: PowerReadings,
) {
  const config = s[section]
  if (!config) return '当前调度域未接入该功能。'

  const caps = readings?.capabilities

  if (caps && readings) {
    if ((section === 'limits' || section === 'overload') && !caps.gridMeter)
      return '当前调度域尚未绑定并网点有功电表。'
    if (
      section === 'limits' &&
      s.limits?.feed === 'limited' &&
      s.limits.feedUnit === '%' &&
      readings.ratedKw == null
    )
      return '请先在调度域绑定额定有功功率，或改用 kW。'
    if (
      section === 'overload' &&
      s.overload?.parallel &&
      s.overload.others.length + 2 !== readings.meters.length
    )
      return '请逐台配置全部并联变压器。'
    if (
      section === 'backup' &&
      s.backup?.enabled &&
      s.backup.priority > 0 &&
      readings.ratedKw == null
    )
      return '使用优先充电 K 值前，请先绑定额定有功功率。'
    if (section === 'socGrid' && s.socGrid?.sync && !caps.socRecharge)
      return '启用参数同步前，请先绑定主动补电功率。'
    if (section === 'di' && !readings.devices.length) return '当前调度域尚未绑定急停输入。'
    if (
      (section === 'dispatchLoss' || section === 'lcLoss' || section === 'loggerLoss') &&
      s[section]?.enabled &&
      !caps[section]
    )
      return '请先绑定对应调度通道或通信状态点。'
  }

  if (
    Object.values(config).some(
      (v) => v == null || v === '' || (typeof v === 'number' && !Number.isFinite(v)),
    )
  )
    return '请完整填写有效参数。'

  switch (section) {
    case 'limits': {
      const l = s.limits!
      if (l.purchase === 'limited' && l.purchaseMax <= 0) return '取电上限须大于零。'
      if (l.feed === 'limited' && (l.feedMax < 0 || (l.feedUnit === '%' && l.feedMax > 100)))
        return '馈网上限不能为负，比例不能超过 100%。'
      if (l.external && l.externalKw <= 0) return '请填写其他发电系统额定功率。'

      break
    }
    case 'overload': {
      const o = s.overload!
      const all = o.parallel ? [o, ...o.others] : [o]
      if (o.parallel && all.length < 2) return '请添加并联变压器。'
      if (
        all.some(
          (t) =>
            !t.meter ||
            !(t.capacity > 0) ||
            !Number.isFinite(t.capacity) ||
            !between(t.factor, 0, 1) ||
            t.factor === 0,
        )
      )
        return '请检查监视电表、变压器容量和折算系数（大于 0 且不超过 1）。'
      if (new Set(all.map((t) => t.meter)).size !== all.length)
        return '各台变压器应选择不同的监视电表。'

      break
    }
    case 'backup': {
      const b = s.backup!
      if (!between(b.trigger, 0, 100) || !between(b.reserve, 0, 100) || b.trigger >= b.reserve)
        return '补电触发 SOC 必须低于备电保护 SOC，取值为 0% 至 100%。'
      if (b.power <= 0 || !between(b.priority, 0, 1))
        return '补电功率须大于零，K 值须在 0 至 1 之间。'

      break
    }
    case 'socGrid':
    case 'socIsland':
      return socError(s[section]!, section === 'socIsland')
    case 'dispatchLoss':
    case 'lcLoss':
    case 'loggerLoss':
      return lossError(s[section]!, section)
  }

  return ''
}

export function emergencySummary(d: Emergency) {
  return [
    d.enabled ? '投入' : '退出',
    d.port,
    contacts[d.contact] + '触发',
    stopModes[d.mode],
    restartModes[d.restart],
  ].join(' · ')
}

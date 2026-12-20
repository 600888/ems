import type { PowerSettings, PowerReadings, PowerEvent } from '../src/types/power'

const soc = {
  balance: true,
  sync: true,
  min: 10,
  max: 90,
  lowWarn: 12,
  lowReset: 15,
  lowStop: 8,
  lowResume: 10,
  highWarn: 88,
  highReset: 85,
  highStop: 95,
  highResume: 92,
  recharge: 5,
}

const loss = {
  enabled: true,
  timeout: 1500,
  window: 30,
  count: 3,
  action: 'zero',
  ramp: 60,
} as const

export const powerSettings: PowerSettings = {
  limits: {
    meter: 'main',
    purchase: 'limited',
    purchaseMax: 4000,
    feed: 'limited',
    feedMax: 1200,
    phase: 'total',
    feedUnit: 'kW',
    external: false,
    externalKw: 0,
  },
  overload: {
    enabled: true,
    parallel: false,
    meter: 'main',
    capacity: 5000,
    factor: 0.9,
    dynamic: true,
    others: [],
  },
  backup: { enabled: true, reserve: 30, trigger: 25, power: 500, priority: 0.1 },
  socGrid: { ...soc },
  socIsland: { ...soc, min: 15 },
  di: {
    enabled: true,
    device: 'cabinet',
    port: 'DI 01',
    contact: 'open',
    mode: 'stop',
    restart: 'manual',
  },
  dispatchLoss: { ...loss },
  lcLoss: { ...loss },
  loggerLoss: { ...loss, count: 5, action: 'hold' },
}

export function powerReadings(time: number, domain: string): PowerReadings {
  const series = (hours: number, values: number[]) =>
    values.map((actual, i) => ({
      time: time - ((values.length - 1 - i) * hours * 3600000) / (values.length - 1),
      actual,
    }))

  const grid = series(
    4,
    [
      420, 280, -160, -540, -670, -840, -490, -870, -520, -120, 520, 950, 840, 1280, 1550, 2260,
      2140, 1980, 2180, 2690, 3260, 3590, 3310, 3460, 2830, 2430, 2250, 1660, 2050, 2330, 2080,
      1760, 1800,
    ],
  )

  const events = (rows: [number, string, string, string, string][]): PowerEvent[] =>
    rows.map(([minutes, object, event, action, result]) => ({
      time: time - minutes * 60000,
      object,
      event,
      action,
      result,
    }))

  return {
    gridConnected: true,
    ratedKw: 5000,
    meters: [
      { value: 'main', label: 'PCC ' + domain + ' 主进线电表 / 1 号主变' },
      { value: 'aux', label: 'PCC ' + domain + ' 支路电表 / 2 号主变' },
    ],
    devices: [{ value: 'cabinet', label: '站控柜 01 / 数字量输入模块', ports: ['DI 01', 'DI 02'] }],
    grid,
    loads: {
      main: grid.map((s) => ({ ...s, actual: Math.abs(s.actual) })),
      aux: grid.map((s) => ({ ...s, actual: Math.abs(s.actual) / 2 })),
    },
    soc: series(
      12,
      [
        46, 46, 46, 46, 42, 38, 34, 34, 34, 38, 43, 49, 55, 61, 67, 73, 79, 83, 83, 83, 83, 83, 83,
        78, 70.8,
      ],
    ),
    units: [71.5, 69.4, 70.2, 72.2, 70.9, 70.6].map((soc, i) => ({
      label: '储能单元 0' + (i + 1),
      soc,
    })),
    rechargePower: 0,
    emergency: { contact: 'closed', triggered: false, inverter: '运行中', battery: '已连接', time },
    peers: {
      dispatchLoss: { online: true, delay: 36, count: 0 },
      lcLoss: { online: true, delay: 18, count: null },
      loggerLoss: { online: true, delay: 52, count: 0 },
    },
    events: {
      di: events([
        [210, 'DI 01', '人工启动', '逆变器恢复运行', '已完成'],
        [214, 'DI 01', '触点闭合', '急停解除，保持停机', '已解除'],
        [216, 'DI 01', '触点断开', '逆变器停机', '急停触发'],
        [27000, 'DI 01', '人工启动', '逆变器恢复运行', '已完成'],
        [27004, 'DI 01', '触点闭合', '急停解除，保持停机', '已解除'],
        [27007, 'DI 01', '触点断开', '逆变器停机', '急停触发'],
      ]),
      fault: events([
        [120, '第三方调度', '1.8 s', '单次超时', '未达触发条件'],
        [1600, '数据采集器', '42.0 s', '连续中断', '保持当前值'],
        [3021, '第三方调度', '2.1 s', '单次超时', '未达触发条件'],
        [4230, '第三方调度', '86.5 s', '连续中断', '零功率输出'],
        [5800, '数据采集器', '3.0 s', '单次超时', '未达触发条件'],
        [7250, '第三方调度', '1.7 s', '单次超时', '未达触发条件'],
      ]),
    },
  }
}

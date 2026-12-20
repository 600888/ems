import { powerReadings, powerSettings } from './power-preview'
import type {
  Settings,
  Workspace,
  StrategyService,
  RecordList,
  Sample,
} from '../src/types/strategy'
import { clock } from '../src/domain/strategy'

const time = Date.parse('2026-10-27T09:42:00+08:00')

const samples = (
  values: number[],
  seconds: number,
  requests: number[] = [],
  target?: number,
): Sample[] =>
  values.map((actual, i) => ({
    time: time - (values.length - i - 1) * seconds * 1000,
    actual,
    request: requests[i],
    target,
  }))

const commands = (type: string, unit: string, values: number[], blocked = false): RecordList => ({
  headers: ['接收时间', '指令类型', '请求值', '执行目标', '处理结果', '原因'],
  rows: values.map((v, i) => {
    const s = (v > 0 ? '+' : '') + v + ' ' + unit
    return [
      ['09:41:56', '09:41:40', '09:41:20', '09:41:00', '09:40:40'][i],
      type,
      s,
      blocked ? '—' : s,
      blocked ? '已拒绝' : '已执行',
      blocked ? '未获得控制权' : '—',
    ]
  }),
})

const grid = { enabled: true, channel: 'master', heartbeat: 15 }

const settings: Settings = {
  plan: {
    enabled: true,
    name: '工作日两充两放',
    target: 'ess',
    from: '2026-10-01',
    to: '2026-12-31',
    repeat: '周一至周五',
    interpolation: 'step',
    periods: [
      [0, 6, -200],
      [6, 8, 0],
      [8, 11, 320],
      [11, 14, -240],
      [14, 17, 0],
      [17, 21, 200],
      [21, 24, 0],
    ].map(([start, end, power]) => ({ start: start * 60, end: end * 60, power })),
  },
  manual: { scope: 'all', direction: 'discharge', power: 240, minutes: 30, reason: '' },
  agc: { ...grid, target: '储能净功率', validSeconds: 30, min: -400, max: 400 },
  avc: { ...grid, target: '无功功率', validSeconds: 60, min: -150, max: 150 },
  demand: {
    enabled: true,
    meter: 'meter',
    limit: 800,
    window: 15,
    margin: 3,
    lead: 3,
    discharge: true,
    instant: true,
    cap: 900,
  },
  export: {
    enabled: true,
    mode: 'zero',
    allowed: 0,
    margin: 20,
    hysteresis: 5,
    stable: 30,
    interval: 1,
    timeout: 5,
    charge: true,
    pv: true,
  },
  dispatch: {
    channel: 'park',
    format: 'schedule',
    target: '并网点有功功率',
    interpolation: '阶梯',
    heartbeat: 30,
  },
  vpp: {
    platform: 'v1',
    target: '储能有功功率',
    from: '2026-10-01',
    to: '2026-12-31',
    validSeconds: 60,
    heartbeat: 30,
  },
}

const master = [{ value: 'master', label: '地调主站 01 / IEC 104' }]
const domains = ['01', '02'].map((value, i) => ({
  value,
  label: i + 1 + ' 号并网点 · PCC ' + value,
}))

function example(domain: string): Workspace {
  return {
    domain,
    domains,
    station: '华东示范储能站',
    zone: 'Asia/Shanghai',
    time,
    control: 'plan',
    canConfigure: true,
    canControl: true,
    settings: structuredClone({ ...settings, ...powerSettings }),
    power: powerReadings(time, domain),
    ready: { plan: true, manual: true, grid: true, vpp: true, dispatch: true },
    channels: {
      agc: master,
      avc: master,
      demand: [{ value: 'meter', label: 'PCC ' + domain + ' 电表 / 正向有功电量' }],
      manual: [
        { value: 'all', label: '全部储能单元' },
        { value: 'pcs01', label: '储能单元 01' },
      ],
      dispatch: [{ value: 'park', label: '园区调度中心 / IEC 104' }],
    },
    platforms: [
      {
        value: 'v1',
        label: '虚拟电厂平台 01',
        protocol: 'MQTT',
        online: true,
        access: 'control',
        ready: true,
        lastHeartbeat: '09:41:58',
      },
      {
        value: 'v2',
        label: '综合能源平台',
        protocol: 'HTTPS',
        online: true,
        access: 'read',
        ready: false,
        lastHeartbeat: '09:41:50',
      },
      {
        value: 'v3',
        label: '负荷聚合平台',
        protocol: 'MQTT',
        online: false,
        access: 'expired',
        ready: false,
        lastHeartbeat: '08:22:12',
      },
    ],
    trends: {
      agc: samples(
        [
          119, 121, 118, 122, 123, 164, 180, 182, 179, 181, 183, 250, 257, 263, 261, 260, 258, 219,
          210, 211, 212, 286, 298, 299, 301, 300, 295, 266, 257, 310, 318.7,
        ],
        10,
        [
          120, 120, 120, 120, 180, 180, 180, 180, 180, 180, 260, 260, 260, 260, 260, 260, 210, 210,
          210, 210, 300, 300, 300, 300, 300, 300, 260, 260, 320, 320, 320,
        ],
      ),
      avc: samples(
        [
          38, 40, 41, 40, 39, 5, 1, -1, 0, -52, -60, -61, -59, -24, -20, -19, -20, 22, 29, 30, 31,
          73, 80, 79, 78, 45, 40, 39, 40, 57, 59.8,
        ],
        10,
        [
          40, 40, 40, 40, 0, 0, 0, 0, -60, -60, -60, -60, -20, -20, -20, -20, 30, 30, 30, 30, 80,
          80, 80, 80, 40, 40, 40, 40, 60, 60, 60,
        ],
      ),
      manual: samples(
        [240, 241, 239, 242, 238, 239, 240, 235, 220, 205, 199, 201, 198, 200, 201, 198.6],
        20,
        Array(16).fill(240),
      ).map((s, i) => ({ ...s, target: i < 8 ? 240 : 200 })),
      export: samples(
        [
          64, 62, 60, 54, 51, 47, 45, 39, 48, 46, 47, 42, 38, 32, 28, 25, 27, 26, 23, 28, 30, 33,
          35, 33, 38, 42, 41, 44, 49, 51, 48, 52, 56, 54, 49, 47, 48, 42, 38, 34, 36, 31, 28, 25,
          24, 26, 30, 28, 32, 34, 37, 40, 37, 38.6,
        ],
        15,
      ),
      demand: samples(
        [342, 386, 438, 404, 476, 510, 486, 557, 602, 578, 676, 712, 688, 768, 724, 744],
        900,
      ),
    },
    budget: { used: 148.8, lag: 0.7, remainingSeconds: 180, window: 15 },
    task: null,
    records: {
      agc: commands('AGC 有功', 'kW', [320, 320, 260, 300, 300]),
      avc: commands('AVC 无功', 'kvar', [60, 60, 40, 40, 80]),
      vpp: commands('储能有功', 'kW', [180, 200, 220, 230, 240], true),
      schedule: {
        headers: ['执行时段', '目标类型', '目标功率', '指令来源', '状态'],
        rows: [450, 500, 530, 480].map((v, i) => [
          clock(540 + 30 * i) + ' – ' + clock(570 + 30 * i),
          '并网点有功',
          '+' + v + ' kW',
          '园区调度中心',
          i === 0 ? '已结束' : i === 1 ? '执行中' : '待执行',
        ]),
      },
      dispatch: {
        headers: ['接收时间', '计划范围', '时段数', '处理结果', '说明'],
        rows: [
          ['09:30:00', '09:30 – 11:00', '3', '已接收', '已通过时段与功率校验'],
          ['09:29:45', '09:30 – 11:00', '3', '已拒绝', '第 2 段与第 3 段重叠'],
          ['08:55:00', '09:00 – 09:30', '1', '已接收', '已通过校验'],
          ['08:25:00', '08:30 – 09:00', '1', '已接收', '已通过校验'],
        ],
      },
    },
  }
}

// 仅开发预览，固定示例时钟，状态随页面销毁，不访问控制接口。
export function createPreview(): StrategyService {
  const data = domains.map((d) => example(d.value))

  const result = (workspace: Workspace) => ({
    workspace: structuredClone(workspace),
    revision: 'preview',
  })

  return {
    async load(domain) {
      return result(data.find((d) => d.domain === domain) ?? data[0])
    },

    async submit({ workspace }, change) {
      const w = data.find((d) => d.domain === workspace.domain)!

      if (change.kind === 'configure') Object.assign(w.settings, { [change.section]: change.value })
      else {
        w.control = change.source
        w.task = null

        if (change.manual) {
          w.settings.manual = change.manual
          w.task = {
            operator: '演示用户',
            started: time,
            expires: time + change.manual.minutes * 60000,
            limit: 200,
            soc: 68.2,
            constraint: 'BMS 可用放电功率上限 200 kW',
          }
        }
      }

      return result(w)
    },
  }
}

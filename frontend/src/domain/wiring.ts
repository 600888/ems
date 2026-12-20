import type { LivePoint } from '@/api/monitor'

export const library = {
  一次设备: ['电网', '母线', '变压器', '断路器', '隔离开关', '接地', '熔断器', '互感器', '避雷器'],
  能源设备: ['PCS', '电池簇', '光伏阵列', '风机', '负荷', '电表'],
  绘图与标注: ['连接线', '文本', '数值', '指示灯', '矩形', '圆形'],
} as const

export type Kind = (typeof library)[keyof typeof library][number]
export type Tone = 'warn' | 'accent' | 'ok' | 'subtle' | 'ink' | 'danger'

export const colors: Record<Tone, string> = {
  warn: '35 kV',
  accent: '10 kV',
  ok: '直流',
  subtle: '灰色',
  ink: '白色',
  danger: '红色',
}

export type Binding = { device: string; type: 'yc' | 'yx'; point: string }

export interface SymbolNode {
  id: string
  kind: Kind
  name: string
  label: string
  x: number
  y: number
  w: number
  h: number
  tone: Tone
  bindings: Record<string, Binding>
  group?: string
  horizontal?: boolean
  invert?: boolean
  closedColor?: Tone
  openColor?: Tone
  demo?: Record<string, number>
}

export interface Wire {
  id: string
  from: string
  to: string
  tone: Tone
  horizontal?: boolean
  tap?: number
  flow?: string
}

export interface Drawing {
  id: string
  name: string
  nodes: SymbolNode[]
  wires: Wire[]
  example: boolean
}

export interface DrawingDocument {
  id: string
  name: string
  nodes: Omit<SymbolNode, 'demo'>[]
  wires: Wire[]
}

// 白名单投影也用于旧图导入，避免拷贝示例值、选区和绘图库内部数据。
export function toDocument(d: DrawingDocument): DrawingDocument {
  return {
    id: d.id,
    name: d.name.trim(),
    nodes: d.nodes.map(
      ({
        id,
        kind,
        name,
        label,
        x,
        y,
        w,
        h,
        tone,
        bindings,
        group,
        horizontal,
        invert,
        closedColor,
        openColor,
      }) => ({
        id,
        kind,
        name,
        label,
        x,
        y,
        w,
        h,
        tone,
        group,
        horizontal,
        invert,
        closedColor,
        openColor,
        bindings: Object.fromEntries(
          Object.entries(bindings)
            .sort(([a], [b]) => a.localeCompare(b))
            .map(([k, { device, type, point }]) => [k, { device, type, point }]),
        ),
      }),
    ),
    wires: d.wires.map(({ id, from, to, tone, horizontal, tap, flow }) => ({
      id,
      from,
      to,
      tone,
      horizontal,
      tap,
      flow,
    })),
  }
}

export const fromDocument = (document: DrawingDocument): Drawing => ({
  ...toDocument(document),
  example: false,
})

export const sameDocument = (a: DrawingDocument, b: DrawingDocument) =>
  JSON.stringify(toDocument(a)) === JSON.stringify(toDocument(b))

export const size = { width: 1216, height: 824 }
export const summary = ['并网有功', '并网无功', '电网频率', '全站 SOC', '今日充电量', '今日放电量']

export const isSwitch = (n: Pick<SymbolNode, 'kind'>) =>
  ['断路器', '隔离开关', '指示灯'].includes(n.kind)

export function fields(n: SymbolNode): string[] {
  switch (n.kind) {
    case '电网':
      return summary
    case '变压器':
      return ['有功', '无功', '负载率']
    case '母线':
      return ['电压']
    case '电池簇':
      return ['SOC', '有功']
    case '文本':
    case '矩形':
    case '圆形':
      return []
    default:
      return [isSwitch(n) ? '状态' : '数值']
  }
}

export const uid = () => crypto.randomUUID()

export function symbol(kind: Kind, x: number, y: number, id: string = uid()): SymbolNode {
  const [w, h] =
    kind === '母线'
      ? [224, 6]
      : kind === '变压器'
        ? [48, 64]
        : isSwitch({ kind })
          ? [48, 64]
          : ['文本', '数值'].includes(kind)
            ? [120, 32]
            : kind === '电池簇'
              ? [44, 54]
              : [48, 48]
  return { kind, id, x, y, w, h, tone: 'accent', label: kind, name: kind, bindings: {} }
}

export function example(): Drawing {
  const d: Drawing = {
    name: '华东示范储能站 · 全站一次接线图',
    id: 'station',
    nodes: [],
    wires: [],
    example: true,
  }

  function add(
    kind: Kind,
    id: string,
    label: string,
    x: number,
    y: number,
    props: Partial<SymbolNode> = {},
  ) {
    d.nodes.push({ ...symbol(kind, x, y, id), name: label, label, ...props })
  }

  function line(from: string, to: string, tone: Tone, options: Partial<Wire> = {}) {
    d.wires.push({ id: from + '-' + to, from, to, tone, ...options })
  }

  function breaker(
    id: string,
    x: number,
    y: number,
    closed = true,
    props: Partial<SymbolNode> = {},
  ) {
    add('断路器', id, id, x, y, { demo: { 状态: +closed }, name: id + ' 断路器', ...props })
  }

  add('电网', 'grid', '35 kV 电网', 608, 48, {
    tone: 'warn',
    demo: Object.fromEntries(summary.map((s, i) => [s, [5.8, 0.32, 50.01, 77.8, 18.64, 12.36][i]])),
  })
  breaker('QF001', 608, 112, true, { tone: 'warn' })
  add('母线', 'hv', '35 kV 母线', 608, 168, { tone: 'warn', w: 928, demo: { 电压: 35.16 } })
  line('grid', 'QF001', 'warn')
  line('QF001', 'hv', 'warn', { flow: 'grid' })

  for (let i = 0; i < 2; i++) {
    const x = 304 + i * 608,
      t = 'T' + i,
      b = 'bus' + i,
      high = 'QF00' + (2 + i),
      low = 'QF' + (i + 1) + '00'

    breaker(high, x, 216, true, { tone: 'warn', h: 48 })
    add('变压器', t, i + 1 + ' 号主变', x, 280, {
      demo: { 有功: i ? 2.35 : 3.45, 无功: i ? 0.14 : 0.18, 负载率: i ? 37.4 : 54.8 },
    })
    breaker(low, x, 344, true, { h: 48 })
    add('母线', b, '10 kV ' + (i ? 'Ⅱ' : 'Ⅰ') + ' 段母线', x, 408, {
      w: 496,
      demo: { 电压: i ? 10.24 : 10.26 },
    })
    line('hv', high, 'warn', { tap: (x - 608) / 928 })
    line(high, t, 'warn')
    line(t, low, 'accent')
    line(low, b, 'accent', { flow: t })

    for (let j = 0; j < 3; j++) {
      const index = i * 3 + j,
        k = '0' + (index + 1),
        cx = x + (j - 1) * 192,
        q = 'QF' + (i + 1) + '0' + (j + 1),
        p = 'PCS-' + k,
        bat = 'BAT-' + k

      breaker(q, cx, 488, index !== 5, { name: '储能单元 ' + k + ' 进线断路器' })
      add('PCS', p, p, cx, 584)
      add('电池簇', bat, '储能单元 ' + k, cx, 682, {
        tone: 'ok',
        demo: { SOC: [82, 76, 84, 79, 81, 65][index], 有功: [1.2, 1.15, 1.1, 1.2, 1.15, 0][index] },
      })
      line(b, q, 'accent', { tap: (cx - x) / 496 })
      line(q, p, 'accent', { flow: bat })
      line(p, bat, 'ok', { flow: bat })
    }
  }

  breaker('QF120', 608, 408, false, { horizontal: true, w: 64, h: 40, name: '母联' })
  line('bus0', 'QF120', 'accent', { horizontal: true })
  line('QF120', 'bus1', 'accent', { horizontal: true })
  return d
}

// 图元坐标以编辑区为准，展示时横向展开支路，保持开关、文字的纵横比。
export function project(n: SymbolNode, edit: boolean) {
  if (edit) return n
  return {
    ...n,
    x: (n.x * 1872) / size.width,
    w: n.kind === '母线' ? (n.w * 1872) / size.width : n.w,
  }
}

export function routeWire(a: SymbolNode, b: SymbolNode, l: Wire) {
  const horizontal = l.horizontal
  const sign = Math.sign(horizontal ? b.x - a.x : b.y - a.y) || 1

  function terminal(n: SymbolNode, side: number) {
    if (n.kind === '母线' && !horizontal) return { x: n.x + n.w * (l.tap ?? 0), y: n.y }
    if (n.kind === '断路器' && horizontal && !n.horizontal)
      return { x: n.x + side * n.w * 0.195, y: n.y }
    if (n.kind === '断路器' && !horizontal && n.horizontal)
      return { x: n.x, y: n.y + side * n.h * 0.23 }

    return horizontal
      ? { x: n.x + (side * n.w) / 2, y: n.y }
      : { x: n.x, y: n.y + (side * n.h) / 2 }
  }

  const start = terminal(a, sign),
    end = terminal(b, -sign)
  const mx = (start.x + end.x) / 2,
    my = (start.y + end.y) / 2
  return { start, end, mx, my }
}

export function pointKey(b: Binding) {
  return JSON.stringify([b.device, b.type, b.point])
}

export function interpret(
  n: SymbolNode,
  key: string,
  example: boolean,
  points: Map<string, LivePoint>,
) {
  const b = n.bindings[key],
    row = b ? points.get(pointKey(b)) : undefined

  const raw = b
    ? row?.quality === 'good'
      ? row.sample?.value
      : null
    : example
      ? n.demo?.[key]
      : null

  let value = raw == null || String(raw).trim() === '' ? NaN : Number(raw)
  const rawValue = Number.isFinite(value) ? value : null

  if (isSwitch(n)) {
    if (value !== 0 && value !== 1) value = NaN
    if (n.invert) value = 1 - value
  }

  const unit = row?.definition.unit ?? ''

  const expected =
    (
      {
        有功: 'MW',
        并网有功: 'MW',
        无功: 'Mvar',
        并网无功: 'Mvar',
        电压: 'kV',
        电网频率: 'Hz',
        '全站 SOC': '%',
        SOC: '%',
        负载率: '%',
        今日充电量: 'MWh',
        今日放电量: 'MWh',
      } as Record<string, string>
    )[key] ?? unit

  if (b && unit && expected !== unit) {
    const scale =
      unit === 'k' + expected.slice(1) && expected.startsWith('M')
        ? 1000
        : unit === expected.slice(1) && expected.startsWith('M')
          ? 1e6
          : unit === 'V' && expected === 'kV'
            ? 1000
            : NaN
    value /= scale
  }

  return { value: Number.isFinite(value) ? value : null, rawValue, unit: expected, row }
}

export function validate(d: Drawing) {
  const ids = new Set(d.nodes.map((n) => n.id))
  if (!d.name.trim()) return '请填写图纸名称'
  if (!d.nodes.length) return '请先添加图元'

  for (const n of d.nodes) {
    if (!n.name.trim()) return '请填写图元名称'
    if (Object.values(n.bindings).some((b) => !b.device || !b.point))
      return n.name + ' 的点位绑定不完整'
  }

  if (d.wires.some((w) => !ids.has(w.from) || !ids.has(w.to) || w.from === w.to))
    return '连接线端点无效'

  return ''
}

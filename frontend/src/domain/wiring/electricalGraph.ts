import {
  Rect,
  Polyline,
  register,
  ExtensionCategory,
  type Point,
  type GraphData,
  type RectStyleProps,
} from '@antv/g6'
import type { LivePoint } from '@/api/monitor'
import {
  interpret,
  project,
  summary,
  routeWire,
  type Drawing,
  type SymbolNode,
  type Wire,
} from '@/domain/wiring'
import { paths } from './paths'

export type Layers = { values: boolean; labels: boolean; arrows: boolean }
type Shape = { type: string; style: Record<string, unknown> }
type Palette = Record<string, string>

// 所有接线图图元都参与 G6 的命中测试、选择、拖拽和视口变换。
class ElectricalNode extends Rect {
  override render(attributes: Required<RectStyleProps> = this.parsedAttributes) {
    super.render(attributes)
    const parts = this.context.graph.getNodeData(this.id).data!.parts as Shape[]
    parts.forEach(({ type, style }, i) => this.upsert('part-' + i, type, style, this))

    for (let i = parts.length; this.shapeMap['part-' + i]; i++)
      this.upsert('part-' + i, 'rect', false, this)
  }
}

class Conductor extends Polyline {
  private terminals() {
    const graph = this.context.graph
    const wire = graph.getEdgeData(this.id).data!.wire as Wire

    function position(id: string, center: Point) {
      const n = graph.getNodeData(id).data!.symbol as SymbolNode
      return { ...n, x: center[0], y: center[1] }
    }

    const a = position(wire.from, this.sourceNode.getCenter()),
      b = position(wire.to, this.targetNode.getCenter())
    return { a, b, wire, ...routeWire(a, b, wire) }
  }

  protected override getPoints(): Point[] {
    const { start, end, wire, mx, my } = this.terminals()
    const first: Point = [start.x, start.y],
      last: Point = [end.x, end.y]
    if (Math.abs(start.x - end.x) < 0.01 || Math.abs(start.y - end.y) < 0.01) return [first, last]

    return wire.horizontal
      ? [first, [mx, start.y], [mx, end.y], last]
      : [first, [start.x, my], [end.x, my], last]
  }

  override render() {
    super.render()
    const { a, b, start, end, wire, mx, my } = this.terminals()
    const fill = this.parsedAttributes.stroke

    for (const [n, p] of [
      [a, start],
      [b, end],
    ] as const) {
      this.upsert(
        'terminal-' + n.id,
        'circle',
        n.kind === '母线' && !wire.horizontal ? { cx: p.x, cy: p.y, r: 5, fill } : false,
        this,
      )
    }

    // 在最长的直线段居中绘制箭头，正功率由终点流向起点。
    const sign = Number(this.context.graph.getEdgeData(this.id).data!.direction)
    const dx = end.x - start.x,
      dy = end.y - start.y
    const horizontal = wire.horizontal
      ? Math.abs(dx) / 2 > Math.abs(dy)
      : Math.abs(dx) > Math.abs(dy) / 2
    const outer = horizontal === !!wire.horizontal && Math.abs(horizontal ? dy : dx) > 0.01
    const x = outer && horizontal ? (start.x + mx) / 2 : outer ? start.x : mx
    const y = outer && !horizontal ? (start.y + my) / 2 : outer ? start.y : my
    const length = horizontal ? dx : dy
    const u = horizontal ? sign * Math.sign(dx) : 0,
      v = horizontal ? 0 : sign * Math.sign(dy)

    const vertex = (along: number, across: number) => [
      x + u * along - v * across,
      y + v * along + u * across,
    ]

    this.upsert(
      'flow',
      'path',
      sign && Math.abs(length) > (outer ? 32 : 16)
        ? {
            fill,
            d: [
              ['M', ...vertex(-7, 0)],
              ['L', ...vertex(6, -7)],
              ['L', ...vertex(3, 0)],
              ['L', ...vertex(6, 7)],
              ['Z'],
            ],
          }
        : false,
      this,
    )
  }
}

register(ExtensionCategory.NODE, 'ems-electrical', ElectricalNode)
register(ExtensionCategory.EDGE, 'ems-conductor', Conductor)

interface Scene {
  drawing: Drawing
  edit: boolean
  points: Map<string, LivePoint>
  selected: string[]
  layers: Layers
}

function components(scene: Scene, n: SymbolNode, c: Palette, idle: boolean, station: boolean) {
  const { edit, points, drawing, layers } = scene
  const parts: Shape[] = []
  const w = n.w / 2,
    h = n.h / 2,
    color = c[idle ? 'subtle' : n.tone]
  const labels = layers.labels || edit,
    values = layers.values || edit

  const read = (k: string) => interpret(n, k, drawing.example, points)

  const num = (k: string) => read(k).value

  const show = (k: string, precision = 2) => num(k)?.toFixed(precision) ?? '—'

  function shape(type: string, style: Shape['style']) {
    parts.push({ type, style })
  }

  function text(
    text: string,
    x: number,
    y: number,
    fontSize = edit ? 14 : 15,
    fill = c.ink,
    textAlign = 'left',
    fontWeight = 500,
  ) {
    shape('text', {
      text,
      x,
      y,
      fontSize,
      fill,
      textAlign,
      fontWeight,
      textBaseline: 'middle',
      fontFamily: '"Microsoft YaHei", sans-serif',
    })
  }

  function box(
    x: number,
    y: number,
    width: number,
    height: number,
    fill: string,
    stroke = 'transparent',
    lineWidth = 0,
    radius = 0,
  ) {
    shape('rect', { x, y, width, height, fill, stroke, lineWidth, radius })
  }

  function circle(
    cx: number,
    cy: number,
    r: number,
    stroke: string,
    fill = 'transparent',
    lineWidth = 2.5,
  ) {
    shape('circle', { cx, cy, r, stroke, fill, lineWidth })
  }

  function path(d: string, stroke = color, lineWidth = 2.5) {
    shape('path', { d, stroke, lineWidth, fill: 'none', lineJoin: 'round' })
  }

  function icon() {
    shape('path', {
      d: paths[n.kind],
      stroke: color,
      lineWidth: 1.55,
      fill: 'none',
      lineJoin: 'round',
      transform: 'translate(' + -w + ',' + -h + ') scale(' + n.w / 32 + ',' + n.h / 32 + ')',
    })
  }

  switch (n.kind) {
    case '电网':
      icon()
      path('M0 ' + h * 0.4 + 'V' + h)
      if (labels) text(n.label, w + 18, 0, 18, c.ink, 'left', 600)
      if (values) {
        if (edit || !station) {
          text('并网有功', -36, 48, 14, c.muted, 'right')
          text(show('并网有功') + ' MW', -36, 75, 19, color, 'right', 600)
        } else {
          const p = num('并网有功')
          if (p) text(p > 0 ? '向电网送电' : '从电网受电', -36, 64, 15, color, 'right')

          summary.forEach((key, i) => {
            const x = [56, 284, 512, 1184, 1412, 1640][i] - n.x,
              y = 46 - n.y
            if (i % 3) box(x - 46, y - 6, 1, 54, c.line)
            text(key, x, y, 15, c.muted)
            const s = show(key, i === 3 ? 1 : 2)
            text(s, x, y + 40, 32, i === 0 ? c.warn : i === 3 ? c.ok : c.ink, 'left', 600)
            text(read(key).unit, x + Math.max(42, s.length * 19 + 6), y + 44, 15, c.muted)
          })
        }
      }
      break
    case '母线':
      box(-w, -h, n.w, n.h, color, 'transparent', 0, 2)
      if (labels) text(n.label, -w, -28, edit ? 16 : 18, color, 'left', 600)
      if (values) text(show('电压') + ' kV', w, -28, edit ? 16 : 18, color, 'right', 600)
      break
    case '变压器':
      for (const i of [-1, 1])
        shape('ellipse', {
          cx: 0,
          cy: i * h * 0.375,
          rx: w * 0.84,
          ry: h * 0.625,
          lineWidth: 2.6,
          stroke: i < 0 ? c.warn : color,
          fill: 'transparent',
        })
      if (labels) {
        text(n.label, w + 14, -10, 17, c.ink, 'left', 600)

        if (n.demo && drawing.example) {
          text('35 / 10 kV', w + 14, 16, 15, c.muted)
          text('6.3 MVA', -w - 14, 0, 16, c.muted, 'right')
        }
      }
      if (values && !edit) {
        const left = edit ? -292 : n.x > 936 ? 176 : -366
        ;['有功', '无功', '负载率'].forEach((k, i) => {
          const y = (i - 1) * 34
          text(k, left, y, 15, c.muted)
          text(show(k, i === 2 ? 1 : 2), left + 128, y, 16, c.ink, 'right', 600)
          text(read(k).unit, left + 138, y, 14, c.muted)
        })
      }
      break
    case '断路器':
    case '指示灯':
    case '隔离开关': {
      const state = num('状态'),
        fill =
          state === null ? c.subtle : c[state ? (n.closedColor ?? 'danger') : (n.openColor ?? 'ok')]
      const x = n.horizontal ? w * 0.4 : w * 0.39,
        y = n.horizontal ? h * 0.46 : h * 0.42

      if (n.kind === '指示灯') circle(0, 0, Math.min(w, h) * 0.72, fill, fill)
      else {
        path(
          n.horizontal
            ? 'M-' + w + ' 0H-' + x + ' M' + x + ' 0H' + w
            : 'M0 -' + h + 'V-' + y + ' M0 ' + y + 'V' + h,
        )

        if (n.kind === '隔离开关') path('M0 ' + y + 'L' + (state ? 0 : x * 1.6) + ' -' + y, fill, 3)
        else box(-x, -y, x * 2, y * 2, state ? fill : c.nav, fill, 2.4, 1)

        if (state === null)
          path(
            'M-' + x + ' -' + y + 'L' + x + ' ' + y + ' M' + x + ' -' + y + 'L-' + x + ' ' + y,
            fill,
            2,
          )
      }

      if (labels) {
        if (n.horizontal) {
          text(n.name, 0, -46, 14, c.muted, 'center')
          text(n.label, 0, -25, 15, c.ink, 'center')
        } else text(n.label, w + (scene.selected.includes(n.id) ? 14 : 2), 0)
      }

      break
    }
    case 'PCS':
      box(-w + 1, -h + 1, n.w - 2, n.h - 2, 'transparent', color, 2.4, 2)
      path(
        'M' +
          (-w + 1) +
          ' ' +
          (h - 1) +
          'L' +
          (w - 1) +
          ' ' +
          (-h + 1) +
          ' M-17 -8Q-14 -15 -10 -8T-3 -8 M3 7H17 M3 13H17',
        color,
        2,
      )
      if (labels) text(n.label, w + 12, 0, edit ? 14 : 16)
      break
    case '电池簇': {
      box(-w * 0.36, -h, w * 0.72, h * 0.22, color)
      box(-w + 1, -h * 0.78, n.w - 2, h * 1.74, 'transparent', color, 2.5, 4)
      const soc = num('SOC'),
        p = num('有功')

      for (let i = 0; i < 4; i++)
        box(
          -w * 0.68,
          h * (0.52 - i * 0.37),
          w * 1.36,
          h * 0.25,
          values && (soc ?? 0) > i * 25 ? color : c.line,
        )

      if (values) text('SOC  ' + show('SOC', 0) + '%', w + 12, 0, edit ? 13 : 15, color)
      if (labels) text(n.label, 0, h + (edit ? 26 : 48), edit ? 16 : 18, c.ink, 'center', 600)

      if (values) {
        if (edit)
          text(
            p === 0 ? '待机' : show('有功') + ' MW',
            0,
            h + 56,
            15,
            idle ? c.muted : c.accent,
            'center',
          )
        else {
          circle(-75, h + 96, 3, color, color)

          text(
            p === null ? '未知' : p > 0 ? '放电' : p < 0 ? '充电' : '待机',
            -63,
            h + 96,
            15,
            color,
          )

          box(-15, h + 87, 1, 18, c.line)

          text(
            p === null ? '—' : Math.abs(p).toFixed(2),
            0,
            h + 96,
            22,
            idle ? c.muted : c.ink,
            'left',
            600,
          )

          text('MW', 60, h + 98, 14, c.muted)
        }
      }

      break
    }
    case '文本':
      text(n.label, 0, 0, h, color, 'center')
      break
    case '数值':
      if (values) text(show('数值') + ' ' + read('数值').unit, 0, 0, h, color, 'center')
      break
    case '矩形':
      box(-w, -h, n.w, n.h, 'transparent', color, 2)
      break
    case '圆形':
      shape('ellipse', {
        cx: 0,
        cy: 0,
        rx: w,
        ry: h,
        stroke: color,
        lineWidth: 2,
        fill: 'transparent',
      })
      break
    default:
      icon()
      if (labels) text(n.label, w + 12, 0)
  }

  if (values && n.bindings['数值'] && n.kind !== '数值')
    text(show('数值') + ' ' + read('数值').unit, w + 12, 23, 14, color)

  if (edit && scene.selected.includes(n.id)) {
    box(-w, -h, n.w, n.h, 'rgba(74,179,255,.08)', c.accent, 1.5)
    for (const x of [-w, w]) for (const y of [-h, h]) box(x - 3, y - 3, 6, 6, c.ink, c.brand, 1)

    for (const i of [-1, 1])
      circle(n.horizontal ? w * i : 0, n.horizontal ? 0 : h * i, 4, c.accent, c.nav, 1.6)
  }

  return parts
}

export function graphData(scene: Scene, css: CSSStyleDeclaration): GraphData {
  const { drawing, edit, selected, layers, points } = scene
  const c: Palette = {}

  for (const k of [
    'ink',
    'muted',
    'subtle',
    'accent',
    'danger',
    'ok',
    'warn',
    'nav',
    'line',
    'brand',
  ])
    c[k] = css.getPropertyValue('--c-' + k).trim()

  const nodes = drawing.nodes.map((n) => project(n, edit))
  const station = nodes.find((n) => n.kind === '电网')
  const idle = new Set<string>()
  const flows = new Map<string, number | null>()

  for (const n of nodes) {
    const k = n.kind === '电网' ? '并网有功' : '有功'

    if (n.kind === '电网' || n.kind === '变压器' || n.kind === '电池簇')
      flows.set(n.id, interpret(n, k, drawing.example, points).value)

    if (n.kind === '电池簇' && !flows.get(n.id)) idle.add(n.id)
  }

  const edges = drawing.wires.map((wire) => {
    const power = wire.flow ? flows.get(wire.flow) : undefined
    const inactive = power === 0 || power === null
    if (inactive && nodes.find((n) => n.id === wire.to)?.kind === '电池簇') idle.add(wire.from)
    const active = edit && selected.includes(wire.id)
    return {
      id: wire.id,
      source: wire.from,
      target: wire.to,
      data: { wire: { ...wire }, direction: edit || !layers.arrows ? 0 : Math.sign(power ?? 0) },
      style: {
        stroke: active ? c.brand : inactive ? c.subtle : c[wire.tone],
        lineWidth: active ? 5 : 2.5,
        increasedLineWidthForHitTesting: 10,
      },
    }
  })

  return {
    edges,
    nodes: nodes.map((n) => ({
      id: n.id,
      states: edit && selected.includes(n.id) ? ['selected'] : [],
      style: {
        x: n.x,
        y: n.y,
        size: [n.w, n.h],
        fill: 'transparent',
        stroke: 'transparent',
        lineWidth: 0,
      },
      data: {
        symbol: { kind: n.kind, w: n.w, h: n.h, horizontal: n.horizontal },
        parts: components(scene, n, c, idle.has(n.id), station === n),
      },
    })),
  }
}

import assert from 'node:assert/strict'
import { before, after, test } from 'node:test'
import { createServer } from 'vite'

let server, w
before(async () => {
  server = await createServer({ server: { middlewareMode: true }, logLevel: 'silent' })
  w = await server.ssrLoadModule('/src/domain/wiring.ts')
})
after(async () => server?.close())

test('两种视图保持母线抽头对齐，示例功率与六条馈线一致', () => {
  const d = w.example()
  assert.equal(w.validate(d), '')
  assert.equal(new Set(d.nodes.map((n) => n.id)).size, d.nodes.length)
  const units = d.nodes.filter((n) => n.kind === '电池簇')
  assert.equal(units.length, 6)
  assert.equal(units.reduce((p, n) => p + n.demo.有功, 0).toFixed(2), '5.80')

  for (const edit of [true, false]) {
    const indexed = new Map(d.nodes.map((n) => [n.id, w.project(n, edit)]))

    for (const wire of d.wires) {
      const { start, end } = w.routeWire(indexed.get(wire.from), indexed.get(wire.to), wire)
      assert.ok(Math.abs(wire.horizontal ? start.y - end.y : start.x - end.x) < 0.001, wire.id)
    }
  }
})

test('校验拒绝残缺绑定、悬空接线和自连接', () => {
  const d = w.example()
  d.nodes[0].bindings.并网有功 = { device: 'station', type: 'yc', point: '' }
  assert.match(w.validate(d), /绑定不完整/)
  d.nodes[0].bindings = {}
  d.wires[0].from = d.wires[0].to
  assert.match(w.validate(d), /端点/)
  d.wires[0].from = 'gone'
  assert.match(w.validate(d), /端点/)
})

test('遥信映射保留原始点值，失效、过期和非二值信号均显示未知', () => {
  const n = w.example().nodes.find((n) => n.id === 'QF102')
  const points = new Map()

  const state = () => w.interpret(n, '状态', false, points)

  assert.equal(state().value, null)
  assert.equal(w.interpret(n, '状态', true, points).value, 1)
  n.bindings.状态 = { device: 'd', type: 'yx', point: 'p' }
  assert.equal(w.interpret(n, '状态', true, points).value, null)
  const row = { quality: 'good', definition: { unit: '' }, sample: { value: false } }
  points.set(w.pointKey(n.bindings.状态), row)
  assert.equal(state().value, 0)
  n.invert = true
  assert.equal(state().value, 1)
  assert.equal(state().rawValue, 0)

  for (const quality of ['missing', 'stale', 'invalid', 'disabled']) {
    row.quality = quality
    assert.equal(state().value, null)
  }

  row.quality = 'good'

  for (const invalid of [null, 2, '', 'unknown']) {
    row.sample.value = invalid
    assert.equal(state().value, null)
  }
})

test('遥测按设备、点位类型和点号区分，转换有功单位并拒绝错误量纲', () => {
  const n = w.symbol('电池簇', 100, 100, 'b')
  const b = { device: 'd', type: 'yc', point: 'p' }
  n.bindings.有功 = b
  const row = { quality: 'good', definition: { unit: 'kW' }, sample: { value: -1500 } }
  const points = new Map([[w.pointKey(b), row]])

  const value = () => w.interpret(n, '有功', false, points).value

  assert.equal(value(), -1.5)
  row.definition.unit = 'V'
  assert.equal(value(), null)
  assert.notEqual(w.pointKey(b), w.pointKey({ ...b, type: 'yx' }))
  assert.notEqual(w.pointKey(b), w.pointKey({ ...b, device: 'other' }))
})

test('站端正文仅保留白名单字段，模板、旧图和往返均不携带示例值', () => {
  const old = w.example()
  old.example = false
  old.nodes[0].parts = ['temporary']
  old.nodes[0].bindings.并网有功 = { device: 'meter', type: 'yc', point: 'power', sample: 100 }
  old.wires[0].path = [1, 2]
  const doc = w.toDocument(old)
  const json = JSON.stringify(doc)
  assert.doesNotMatch(json, /"example"|"demo"|"parts"|"sample"|"path"/)
  assert.ok(old.nodes[0].demo)
  const opened = w.fromDocument(JSON.parse(json))
  assert.equal(opened.example, false)
  assert.equal(w.sameDocument(doc, opened), true)
  assert.equal(w.interpret(opened.nodes[0], '并网有功', false, new Map()).value, null)
  opened.nodes[0].x++
  assert.equal(w.sameDocument(doc, opened), false)
})

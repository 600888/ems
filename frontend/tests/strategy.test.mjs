import assert from 'node:assert/strict'
import { after, before, test } from 'node:test'
import { createServer } from 'vite'

let server, domain, createPreview, api, http
const signal = new AbortController().signal

before(async () => {
  server = await createServer({ server: { middlewareMode: true }, logLevel: 'silent' })
  domain = await server.ssrLoadModule('/src/domain/strategy.ts')
  ;({ createPreview } = await server.ssrLoadModule('/dev/strategy-preview.ts'))
  ;({ strategyApi: api } = await server.ssrLoadModule('/src/api/strategy.ts'))
  http = await server.ssrLoadModule('/src/api/http.ts')
})

after(async () => server?.close())

test('模式过滤各自的调度来源，不再包含全局保护，AGC 和 AVC 可单独定位', () => {
  assert.deepEqual(domain.sources.remote, ['grid', 'vpp', 'dispatch'])
  assert.equal(domain.navigation('local', 'grid', 'avc').section, 'plan')
  assert.equal(domain.navigation('remote', 'manual').section, 'agc')
  assert.equal(domain.navigation('remote', 'grid', 'avc').section, 'avc')

  for (const mode of ['local', 'remote'])
    for (const key of ['demand', 'export'])
      assert.equal(domain.navigation(mode, key).section, mode === 'local' ? 'plan' : 'agc')

  assert.equal(domain.regulation.agc.unit, 'kW')
  assert.equal(domain.regulation.avc.unit, 'kvar')
  assert.equal(domain.signed(null), '—')
  assert.equal(domain.signed(NaN), '—')
  assert.equal(domain.signed(0), '0')
})

test('保存无功参数不改变有功、控制权及其他调度域', async () => {
  const service = createPreview()
  const current = await service.load('01', signal)
  const settings = structuredClone(current.workspace.settings)
  settings.agc.max = 999
  settings.avc.max = 125
  const change = domain.configChange(settings, 'avc')
  const { workspace } = await service.submit(current, change)
  assert.equal(workspace.settings.avc.max, 125)
  assert.deepEqual(workspace.settings.agc, current.workspace.settings.agc)
  assert.equal(workspace.control, current.workspace.control)
  assert.equal((await service.load('02', signal)).workspace.settings.avc.max, 150)
})

test('CSV 支持相邻时段和午夜边界，拒绝重叠、越界和空值', () => {
  const rows = domain.parsePeriods(
    '开始时间,结束时间,功率\r\n12:00,24:00,+200\r\n00:00,12:00,-120.5',
  )
  assert.deepEqual(rows, [
    { start: 0, end: 720, power: -120.5 },
    { start: 720, end: 1440, power: 200 },
  ])
  assert.throws(() => domain.parsePeriods('00:00,01:30,20\n01:00,02:00,0'), /重叠 30 分钟/)
  assert.throws(() => domain.parsePeriods('23:00,24:01,50'), /结束时间/)
  assert.throws(() => domain.parsePeriods('23:00,24:00,'), /功率/)
})

test('线性计划过零分别累计充放电量，缺失时段不参与插值', () => {
  const periods = domain.parsePeriods('00:00,01:00,100\n01:00,02:00,-100\n03:00,04:00,100')
  const [first, second] = domain.planSegments({ periods, interpolation: 'linear' })
  assert.equal(first.positive, 25)
  assert.equal(first.negative, 25)
  assert.equal(second.negative, 100)
  assert.equal(domain.planSegments({ periods, interpolation: 'step' })[0].positive, 100)
})

test('按站端日期及重复周期判定有效计划', async () => {
  const { workspace: w } = await createPreview().load('01', signal)
  const friday = Date.parse('2026-10-30T16:00:00Z')
  assert.equal(domain.scheduleApplies(w.settings.plan, friday, 'UTC'), true)
  assert.equal(domain.scheduleApplies(w.settings.plan, friday, w.zone), false)
  w.settings.plan.to = '2026-10-26'
  assert.equal(domain.canTakeOver(w, 'plan'), false)
})

test('无权、未就绪、只读或离线来源无法接管', async () => {
  const { workspace: w } = await createPreview().load('01', signal)
  assert.equal(domain.canTakeOver(w, 'vpp', 'v1'), true)
  for (const id of ['v2', 'v3', 'unknown']) assert.equal(domain.canTakeOver(w, 'vpp', id), false)
  w.platforms[0].online = false
  assert.equal(domain.canTakeOver(w, 'vpp', 'v1'), false)
  w.settings.agc.enabled = false
  assert.equal(domain.canTakeOver(w, 'grid'), true)
  w.settings.avc.enabled = false
  assert.equal(domain.canTakeOver(w, 'grid'), false)
  w.ready.dispatch = false
  assert.equal(domain.canTakeOver(w, 'dispatch'), false)
  w.canControl = false
  assert.equal(domain.canTakeOver(w, 'manual'), false)
})

test('当前分项校验功率边界、空值、窗口预算与操作原因', async () => {
  const {
    workspace: { settings: s },
  } = await createPreview().load('01', signal)
  s.avc.max = s.avc.min
  assert.match(domain.validate('avc', s), /上限/)
  assert.equal(domain.validate('agc', s), '')
  s.agc.min = NaN
  assert.ok(domain.validate('agc', s))
  s.demand.margin = (s.demand.limit * s.demand.window) / 60
  assert.ok(domain.validate('demand', s))
  assert.match(domain.validate('manual', s), /原因/)
})

test('策略请求仅提交当前分项及并发条件，拒收其他调度域和缺失曲线的响应', async (t) => {
  const originalWindow = globalThis.window
  globalThis.window = { setTimeout, clearTimeout }
  t.after(() => {
    globalThis.window = originalWindow
    http.setCsrfToken('')
  })
  http.setCsrfToken('test-token')
  const { workspace } = await createPreview().load('01', signal)
  const fetch = t.mock.method(globalThis, 'fetch', async () =>
    Response.json({ data: workspace, meta: { config_revision: '9' } }),
  )
  const current = await api.load('01', signal)
  await api.submit(current, domain.configChange(workspace.settings, 'avc'))
  const [path, options] = fetch.mock.calls[1].arguments
  assert.equal(path, '/api/strategy/configure')
  assert.equal(options.method, 'POST')
  assert.equal(options.headers['X-CSRF-Token'], 'test-token')
  const { request_id, ...body } = JSON.parse(options.body)
  assert.ok(request_id)

  assert.deepEqual(body, {
    domain: '01',
    expected_control: 'plan',
    config_revision: '9',
    kind: 'configure',
    section: 'avc',
    value: workspace.settings.avc,
  })

  await assert.rejects(api.load('02', signal), { reason: 'invalid_strategy' })
  delete workspace.power.events.di
  await assert.rejects(api.load('01', signal), { reason: 'invalid_strategy' })
  delete workspace.power
  const station = await api.load('01', signal)

  for (const section of ['demand', 'export']) {
    await api.submit(station, domain.configChange(station.workspace.settings, section))
    const payload = JSON.parse(fetch.mock.calls.at(-1).arguments[1].body)
    assert.equal(payload.section, section)
    assert.deepEqual(payload.value, workspace.settings[section])
    assert.equal(payload.kind, 'configure')
  }

  delete workspace.trends.avc
  await assert.rejects(api.submit(current, domain.configChange(workspace.settings, 'agc')), {
    reason: 'invalid_strategy',
    effect: 'Unknown',
  })
})

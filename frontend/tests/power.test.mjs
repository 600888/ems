import assert from 'node:assert/strict'
import { after, before, test } from 'node:test'
import { createServer } from 'vite'

let server, power, createPreview, configChange

before(async () => {
  server = await createServer({ server: { middlewareMode: true }, logLevel: 'silent' })
  power = await server.ssrLoadModule('/src/domain/power.ts')
  ;({ configChange } = await server.ssrLoadModule('/src/domain/strategy.ts'))
  ;({ createPreview } = await server.ssrLoadModule('/dev/strategy-preview.ts'))
})

after(async () => server?.close())
const signal = new AbortController().signal

const settings = async () => (await createPreview().load('01', signal)).workspace.settings

test('正式站点缺少工程绑定时说明原因，允许退出异常策略', async () => {
  const s = await settings()
  const readings = { capabilities: { gridMeter: '', loggerLoss: false }, devices: [] }
  assert.match(power.powerError('limits', s, readings), /电表/)
  assert.match(power.powerError('di', s, readings), /急停输入/)
  s.loggerLoss.enabled = true
  assert.match(power.powerError('loggerLoss', s, readings), /通信状态点/)
  s.loggerLoss.enabled = false
  assert.equal(power.powerError('loggerLoss', s, readings), '')
})

test('八个功率页签独立于能量管理，子页只选择对应配置', () => {
  assert.deepEqual(power.powerKeys, [
    'limits',
    'demand',
    'export',
    'overload',
    'backup',
    'soc',
    'di',
    'fault',
  ])

  assert.deepEqual(
    power.powerKeys.map((key) => power.powerTabs[key][0]),
    [
      '并网功率调节',
      '需量控制',
      '防逆流',
      '变压器保护',
      '备用电策略',
      'SOC 保护',
      'DI 功率调节',
      '异常策略',
    ],
  )

  for (const tab of power.powerKeys) assert.equal(power.powerNavigation(tab).tab, tab)
  assert.equal(power.powerNavigation('manual').tab, 'limits')
  assert.equal(power.powerNavigation('soc', 'socIsland').section, 'socIsland')
  assert.equal(power.powerNavigation('fault', 'lcLoss').section, 'lcLoss')
  assert.equal(power.powerNavigation('fault', 'socIsland').section, 'dispatchLoss')
})

test('未接入配置不能提交，演示数据通过各分项校验', async () => {
  const s = await settings()

  for (const key of [
    'limits',
    'overload',
    'backup',
    'socGrid',
    'socIsland',
    'di',
    'lcLoss',
    'dispatchLoss',
    'loggerLoss',
  ]) {
    assert.equal(power.powerError(key, s), '')
    assert.ok(power.powerError(key, {}))
    assert.throws(() => configChange({}, key))
  }
})

test('功率限值、主变容量与备电条件', async () => {
  const s = await settings()
  assert.equal(power.threshold(s.overload), 4500)
  assert.equal(power.feedLimit(s.limits, null), 1200)
  Object.assign(s.limits, { feedUnit: '%', feedMax: 20, external: true, externalKw: 500 })
  assert.equal(power.feedLimit(s.limits, 5000), 1100)
  assert.equal(power.feedLimit(s.limits, null), null)
  s.limits.feedMax = 101
  assert.ok(power.powerError('limits', s))
  s.overload.parallel = true
  assert.ok(power.powerError('overload', s))
  s.overload.others.push({ meter: 'main', capacity: 5000, factor: 0.9 })
  assert.match(power.powerError('overload', s), /不同/)
  s.overload.others[0].meter = 'aux'
  assert.equal(power.powerError('overload', s), '')
  s.backup.trigger = s.backup.reserve
  assert.ok(power.powerError('backup', s))
})

test('SOC 边界与恢复值、通信超时和降功率用时校验', async () => {
  const s = await settings()
  assert.match(power.socError({ ...s.socGrid, max: 98 }, false), /95/)
  assert.ok(power.socError({ ...s.socGrid, highReset: 90 }, false))
  assert.ok(power.socError({ ...s.socGrid, lowStop: NaN }, false))
  assert.ok(power.socError({ ...s.socGrid, max: 16 }, false))
  assert.ok(power.socError({ ...s.socGrid, recharge: 8 }, false))
  assert.equal(power.socError({ ...s.socGrid, recharge: 8 }, true), '')
  s.lcLoss.action = 'hold'
  assert.ok(power.powerError('lcLoss', s))
  s.dispatchLoss.ramp = 601
  assert.ok(power.powerError('dispatchLoss', s))
  s.loggerLoss.count = 1.2
  assert.ok(power.powerError('loggerLoss', s))
})

test('急停配置携带原因，保存不改变控制权、其他分项或调度域', async () => {
  const service = createPreview()
  const current = await service.load('01', signal)
  const s = structuredClone(current.workspace.settings)
  s.di.mode = 'trip'
  s.socGrid.max = 89
  const change = configChange(s, 'di', '联动测试')
  assert.equal(change.reason, '联动测试')
  const { workspace } = await service.submit(current, change)
  assert.equal(workspace.settings.di.mode, 'trip')
  assert.equal(workspace.settings.socGrid.max, 90)
  assert.equal(workspace.control, current.workspace.control)
  assert.equal((await service.load('02', signal)).workspace.settings.di.mode, 'stop')
})

import assert from 'node:assert/strict'
import { after, before, test } from 'node:test'
import { createServer } from 'vite'
import { createPinia } from 'pinia'

let server, dashboard, preview

before(async () => {
  server = await createServer({ server: { middlewareMode: true }, logLevel: 'silent' })
  dashboard = await server.ssrLoadModule('/src/domain/dashboard.ts')
  ;({ preview } = await server.ssrLoadModule('/src/mocks/dashboard.ts'))
})

after(async () => server?.close())

test('整站权限进入概览，设备子树用户进入设备监视，无资源用户进入个人资料', async () => {
  const { useAuthStore } = await server.ssrLoadModule('/src/stores/auth.ts')
  const auth = useAuthStore(createPinia())
  const base = { kind: 'full', permissions: ['monitor.read'], scope_mode: 'selected' }
  auth.apply({ ...base, scope_mode: 'all' })
  assert.equal(auth.landing, '/monitor/dashboard')

  for (const root of [null, 'station', 'device']) {
    auth.apply({ ...base, scopes: [{ station_id: 'station', device_root_id: root }] })
    assert.equal(auth.canDashboard, root !== 'device')
    assert.equal(auth.landing, root === 'device' ? '/monitor/overview' : '/monitor/dashboard')
  }

  auth.apply({ ...base, scopes: [] })
  assert.equal(auth.landing, '/profile')
  auth.apply({ ...base, scope_mode: 'all', permissions: [] })
  assert.equal(auth.canDashboard, false)
})

test('正负功率决定相对交流母线的流向，功率越大箭头移动越快', () => {
  for (const [key, positive, negative] of [
    ['grid', '购电', '上网'],
    ['storage', '放电', '充电'],
    ['pv', '发电', '反送'],
    ['load', '用电', '回馈'],
  ]) {
    const a = dashboard.flowState(key, 1),
      b = dashboard.flowState(key, -4)
    assert.equal(a.state, positive)
    assert.equal(b.state, negative)
    assert.equal(a.direction, key === 'load' ? 'out' : 'in')
    assert.notEqual(a.direction, b.direction)
    assert.ok(a.duration > b.duration && b.duration > 0)

    for (const invalid of [undefined, NaN, Infinity, 0, -0]) {
      const idle = dashboard.flowState(key, invalid)
      assert.equal(idle.direction, 'idle')
      assert.equal(idle.duration, 0)
      assert.equal(idle.state, invalid === 0 ? '待机' : '未知')
    }
  }
})

test('首页只接受当前站点返回的有效工程值，零功率保留，历史沿用后端换算符号', () => {
  const data = {
    station_device_id: 'station',
    queried_at_ms: 123,
    metrics: {
      pv: { quality: 'good', unit: 'MW', value: 8.6 },
      grid: {
        quality: 'good',
        unit: 'MW',
        value: -1.6,
        source: { device: 'meter', point: 'p', scale: -0.001 },
      },
      storage: { quality: 'good', unit: 'MW', value: 0 },
      load: {
        quality: 'stale',
        unit: 'MW',
        value: 7,
        source: { device: 'load', point: 'p2', scale: 1 },
      },
      voltage: { quality: 'good', unit: 'V', value: 10260 },
      charge: { quality: 'good', unit: 'MWh', value: 16 },
      soc: { quality: 'invalid', unit: '%', value: 101 },
    },
  }

  const { readings, powers, status } = dashboard.resolveReadings('station', data)
  assert.deepEqual(readings, { pv: 8.6, grid: -1.6, storage: 0, charge: 16 })
  assert.equal(status, '部分功率无数据')
  assert.deepEqual(powers, [
    { key: 'grid', device: 'meter', point: 'p', scale: -0.001 },
    { key: 'load', device: 'load', point: 'p2', scale: 1 },
  ])
  assert.throws(() => dashboard.resolveReadings('other', data))
})

test('多个候选、失效绑定与错误单位不能生成箭头，首页提示检查来源', () => {
  for (const quality of ['ambiguous', 'unresolved', 'unit_mismatch']) {
    const data = {
      station_device_id: 'station',
      queried_at_ms: 123,
      metrics: { grid: { unit: 'MW', value: null, quality } },
    }

    const result = dashboard.resolveReadings('station', data)
    assert.deepEqual(result.readings, {})
    assert.deepEqual(result.powers, [])
    assert.match(result.status, /设置/)
  }
})

test('首页请求只发送站点和手动来源，取消信号可中断读取', async () => {
  const { monitorApi } = await server.ssrLoadModule('/src/api/monitor.ts')
  const originalFetch = globalThis.fetch,
    originalWindow = globalThis.window
  const bindings = { grid: { device: 'meter', point: 'total', reverse: true } }

  try {
    globalThis.window = globalThis

    globalThis.fetch = async (path, options) => {
      assert.equal(path, '/api/monitor/dashboard')
      assert.equal(options.method, 'POST')
      assert.deepEqual(JSON.parse(options.body), { device_id: 'station', bindings })
      assert.ok(options.signal.aborted)
      throw new DOMException('Aborted', 'AbortError')
    }

    const controller = new AbortController()
    controller.abort()
    await assert.rejects(
      monitorApi.dashboard('station', bindings, controller.signal),
      (e) => e.reason === 'request_timeout',
    )
  } finally {
    globalThis.window = originalWindow
    globalThis.fetch = originalFetch
  }
})

test('两种演示场景实时功率、累计电量平衡，历史曲线末值与潮流一致', () => {
  for (const mode of ['noon', 'evening'])
    for (const hours of [1, 6, 12, 24]) {
      const { readings: r, series, end } = preview(mode, hours)
      assert.ok(Math.abs(r.pv + r.grid + r.storage - r.load) < 1e-8)
      assert.ok(
        Math.abs(r.generation + r.purchase + r.discharge - r.consumption - r.feed - r.charge) <
          1e-8,
      )

      series.forEach((s, i) => {
        assert.equal(s.timestamps[0], end - hours * 3600000)
        assert.equal(s.timestamps.at(-1), end)
        assert.equal(s.values.at(-1), r[dashboard.branches[i]])
        assert.ok(s.values.every(Number.isFinite))
      })
    }
})

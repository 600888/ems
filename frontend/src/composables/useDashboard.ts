import { computed, ref, shallowRef, watch, type Ref } from 'vue'
import { deviceApi } from '@/api/device'
import { ApiError } from '@/api/http'
import { monitorApi, type LivePoint } from '@/api/monitor'
import { historyApi } from '@/api/history'
import { alarmApi } from '@/api/alarm'
import { strategyApi } from '@/api/strategy'
import { controlName } from '@/domain/strategy'
import { ALARM_POLL_MS } from '@/domain/alarm'
import { historyChartSamples } from '@/domain/history'
import {
  chartSeries,
  resolveReadings,
  metricKeys,
  type DashboardResult,
  type Sources,
  type PowerSource,
  type Readings,
} from '@/domain/dashboard'
import { scopedDeviceTree } from '@/domain/resource-scope'
import { useAuthStore } from '@/stores/auth'
import type { DeviceNode } from '@/types/domain'
import type { AlarmPage } from '@/types/alarm'
import type { ChartSeries } from '@/types/ui'
import { preview, type Mode } from '@/mocks/dashboard'

export async function readDevice(id: string, signal: AbortSignal) {
  const rows: LivePoint[] = []
  let revision: string | undefined

  for (let page = 1; !signal.aborted; page++) {
    const { data, meta } = await monitorApi.pointsResponse(id, 'yc', page, signal)
    if (page > 1 && revision !== meta.config_revision) throw new Error('站端配置已变更')

    revision = meta.config_revision
    rows.push(...data.items)
    if (rows.length >= data.total) break
    if (!data.items.length) throw new Error('测点不完整')
  }

  return { rows: rows.filter((p) => p.definition.owner_device_id === id), revision }
}

// 完成本轮后再调度，切换页面、账号、来源或时间窗时取消旧请求。
function poll(
  task: (signal: AbortSignal) => Promise<void>,
  delay: number,
  cleanup: (fn: () => void) => void,
) {
  const controller = new AbortController()
  let timer: number

  async function run() {
    await task(controller.signal)
    if (!controller.signal.aborted) timer = window.setTimeout(run, delay)
  }

  cleanup(() => {
    controller.abort()
    window.clearTimeout(timer)
  })
  void run()
}

export function useDashboard(mode: Ref<Mode>, hours: Ref<number>) {
  const auth = useAuthStore()
  const demo = computed(() => (mode.value === 'live' ? null : preview(mode.value, hours.value)))
  const station = shallowRef<DeviceNode>()
  const devices = shallowRef<{ id: string; name: string }[]>([])
  const bindings = shallowRef<Sources>({})
  const treeStatus = ref('')
  const account = computed(() => auth.user?.user_id)

  const key = computed(() =>
    JSON.stringify([
      account.value,
      auth.can('monitor.read'),
      auth.session?.scope_mode,
      auth.session?.scopes,
    ]),
  )

  const storageKey = computed(
    () => 'ems.dashboard.' + JSON.stringify([account.value, station.value?.id]),
  )
  const retry = ref(0)

  watch(
    [key, retry],
    (_, __, cleanup) => {
      let cancelled = false
      cleanup(() => {
        cancelled = true
      })
      station.value = undefined
      devices.value = []
      bindings.value = {}
      treeStatus.value = '加载电站中'
      if (!auth.can('monitor.read')) return

      void deviceApi
        .tree()
        .then((nodes) => {
          if (cancelled) return

          const { tree, allowedIds } = scopedDeviceTree(
            nodes,
            auth.session?.scope_mode,
            auth.session?.scopes ?? [],
          )

          const root = tree.find((n) => allowedIds.has(n.id))

          if (!root) {
            treeStatus.value = '无可用整站数据'
            return
          }

          const options: { id: string; name: string }[] = []

          function walk(n: DeviceNode, path: string) {
            const name = path ? path + ' / ' + n.name : n.name

            if (allowedIds.has(n.id) && (n.kind === 'device' || n.kind === 'component'))
              options.push({ id: n.id, name })

            n.children?.forEach((child) => walk(child, name))
          }

          walk(root, '')
          station.value = root
          devices.value = options
          treeStatus.value = ''

          try {
            const saved = JSON.parse(localStorage.getItem(storageKey.value) ?? '{}')
            bindings.value = Object.fromEntries(
              metricKeys
                .filter(
                  (k) =>
                    typeof saved?.[k]?.device === 'string' && typeof saved[k].point === 'string',
                )
                .map((k) => [k, saved[k]]),
            )
          } catch {
            treeStatus.value = '无法读取本机测点设置'
          }
        })
        .catch(() => {
          if (!cancelled) treeStatus.value = '电站加载失败'
        })
    },
    { immediate: true },
  )

  function save(next: Sources) {
    localStorage.setItem(storageKey.value, JSON.stringify(next))
    treeStatus.value = ''
    bindings.value = next
  }

  const live = shallowRef<Readings>({})
  const liveMetrics = shallowRef<DashboardResult['metrics']>({})
  const updated = ref(0)
  const status = ref('')
  const powerKey = ref('')
  const active = computed(() =>
    mode.value === 'live' && !treeStatus.value ? station.value?.id : undefined,
  )

  watch(
    [active, bindings],
    ([id, map], _, cleanup) => {
      live.value = {}
      liveMetrics.value = {}
      updated.value = 0
      powerKey.value = ''
      status.value = '正在更新'
      if (!id) return

      poll(
        async (signal) => {
          try {
            const { data, meta } = await monitorApi.dashboard(id, map, signal)
            if (signal.aborted) return

            const result = resolveReadings(id, data)
            live.value = result.readings
            liveMetrics.value = data.metrics
            status.value = result.status
            powerKey.value = result.powers.length
              ? JSON.stringify([result.powers, meta.config_revision])
              : ''
            updated.value = data.queried_at_ms
          } catch (error) {
            if (signal.aborted) return

            live.value = {}
            liveMetrics.value = {}
            powerKey.value = ''
            updated.value = 0
            status.value =
              error instanceof ApiError && error.reason === 'realtime_scope_mismatch'
                ? '实时库站点不匹配'
                : '测点读取失败'
          }
        },
        3000,
        cleanup,
      )
    },
    { immediate: true },
  )

  const history = shallowRef<ChartSeries[]>([])
  const end = ref(0)
  const historyStatus = ref('')
  const canHistory = computed(() => auth.can('history.read'))

  watch(
    [powerKey, hours, canHistory],
    ([encoded, span, can], _, cleanup) => {
      history.value = []
      historyStatus.value = !can ? '无历史查询权限' : !encoded ? '暂无功率测点' : '正在读取功率曲线'
      if (!encoded || !can) return

      const [powers] = JSON.parse(encoded) as [PowerSource[]]

      poll(
        async (signal) => {
          const now = Date.now()
          const interval = 300000

          try {
            const series = await Promise.all(
              [...new Set(powers.map((b) => b.device))].map(async (device) => {
                const list = powers.filter((b) => b.device === device)

                const result = await historyApi.query(
                  {
                    device_id: device,
                    point_type: 'yc',
                    point_ids: [...new Set(list.map((b) => b.point))],
                    start_ms: now - span * 3600000,
                    end_ms: now,
                    interval_ms: interval,
                  },
                  signal,
                )

                return list.map((b) => {
                  const samples = historyChartSamples(
                    result.items
                      .filter((s) => s.point_id === b.point)
                      .sort((a, b) => a.timestamp - b.timestamp),
                    interval,
                  )
                  return chartSeries(
                    b.key,
                    samples.timestamps,
                    samples.values.map((v) =>
                      v === null ? null : Number((v * b.scale).toPrecision(6)),
                    ),
                  )
                })
              }),
            )

            if (signal.aborted) return

            end.value = now
            history.value = series.flat()
            historyStatus.value = history.value.some((s) => s.values.some((v) => v !== null))
              ? ''
              : '所选时段暂无功率记录'
          } catch (error) {
            if (signal.aborted) return
            historyStatus.value =
              error instanceof ApiError && error.reason === 'history_service_unavailable'
                ? error.message
                : '功率曲线读取失败'
          }
        },
        60000,
        cleanup,
      )
    },
    { immediate: true },
  )

  const alarms = shallowRef<AlarmPage>()
  const alarmStatus = ref('')
  const canAlarm = computed(() => auth.can('alarm.read'))

  watch(
    [mode, key, canAlarm],
    ([m, , can], _, cleanup) => {
      alarms.value = undefined
      alarmStatus.value = can ? '正在加载告警' : '无告警查看权限'
      if (!can || m !== 'live') return

      poll(
        async (signal) => {
          try {
            const { data } = await alarmApi.query(
              {
                view: 'active',
                device_root_id: '',
                severity: '',
                acknowledgement: '',
                recovery: '',
                keyword: '',
              },
              1,
              8,
              signal,
            )

            if (signal.aborted) return

            alarms.value = data
            alarmStatus.value = data.items.length ? '' : '暂无活动告警'
          } catch {
            if (!signal.aborted) {
              alarms.value = undefined
              alarmStatus.value = '告警读取失败'
            }
          }
        },
        ALARM_POLL_MS,
        cleanup,
      )
    },
    { immediate: true },
  )

  const control = ref('')

  watch(
    active,
    (id, _, cleanup) => {
      control.value = ''
      if (!id) return

      poll(
        async (signal) => {
          try {
            const {
              workspace: { control: source },
            } = await strategyApi.load('', signal)
            if (!signal.aborted) control.value = controlName(source)
          } catch {
            if (!signal.aborted) control.value = ''
          }
        },
        30000,
        cleanup,
      )
    },
    { immediate: true },
  )

  return {
    station,
    devices,
    bindings,
    liveMetrics,
    save,
    retry,
    canAlarm,
    readings: computed(() => demo.value?.readings ?? live.value),
    status: computed(() => (demo.value ? '演示数据' : treeStatus.value || status.value)),
    control: computed(() => (demo.value ? '本地 · 计划曲线' : control.value)),
    updated: computed(() => demo.value?.end ?? updated.value),
    alarmRows: computed(() => demo.value?.alarms ?? alarms.value?.items ?? []),
    alarmCount: computed(() => demo.value?.alarms.length ?? alarms.value?.total),
    alarmStatus: computed(() => (demo.value ? '' : alarmStatus.value)),
    historyStatus: computed(() => (demo.value ? '' : historyStatus.value)),
    series: computed(() => demo.value?.series ?? history.value),
    end: computed(() => demo.value?.end ?? end.value),
  }
}

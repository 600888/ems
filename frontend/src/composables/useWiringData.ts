import { computed, ref, shallowRef, watch, type Ref } from 'vue'
import { ApiError } from '@/api/http'
import type { WiringIssue } from '@/api/wiring'
import { deviceApi } from '@/api/device'
import { monitorApi, type LivePoint } from '@/api/monitor'
import { scopedDeviceTree } from '@/domain/resource-scope'
import { useAuthStore } from '@/stores/auth'
import type { DeviceNode } from '@/types/domain'
import { interpret, pointKey, type Drawing, type Binding } from '@/domain/wiring'

export function useWiringData(
  drawing: Ref<Drawing>,
  editing: Ref<boolean>,
  revision: Ref<string>,
  stale: Ref<boolean>,
  issues: Ref<WiringIssue[]>,
  changed: () => void,
  denied: (e: unknown) => boolean,
) {
  const auth = useAuthStore()
  const devices = ref<{ id: string; name: string }[]>([])
  const treeError = ref(false),
    loading = ref(false),
    ready = ref(false)
  const points = shallowRef(new Map<string, LivePoint>())
  const updated = ref(''),
    failed = ref(false)
  const bindings = computed(() => drawing.value.nodes.flatMap((n) => Object.values(n.bindings)))
  const hasBindings = computed(() => bindings.value.length > 0)
  let epoch = 0

  watch(revision, () => {
    epoch++
    ready.value = loading.value = false
    devices.value = []
    if (revision.value && (editing.value || hasBindings.value)) void loadDevices()
  })

  async function loadDevices() {
    if (loading.value) return

    const generation = epoch
    treeError.value = false
    loading.value = true

    try {
      const { tree, allowedIds } = scopedDeviceTree(
        await deviceApi.tree(),
        auth.session?.scope_mode,
        auth.session?.scopes ?? [],
      )

      if (generation !== epoch) return

      const items: { id: string; name: string }[] = []

      function walk(nodes: DeviceNode[], path: string[]) {
        for (const n of nodes) {
          const names = [...path, n.name]
          if (allowedIds.has(n.id)) items.push({ id: n.id, name: names.join(' / ') })
          walk(n.children ?? [], names)
        }
      }

      walk(tree, [])
      devices.value = items
      ready.value = true
    } catch (e) {
      if (generation === epoch && !denied(e)) treeError.value = true
    } finally {
      if (generation === epoch) loading.value = false
    }
  }

  watch(
    () => editing.value || hasBindings.value,
    (needed) => {
      if (needed && !ready.value) void loadDevices()
    },
    { immediate: true },
  )

  // 每个设备和点位类型只读一次，点表翻页读取，同一批次完成后更新画布。
  watch(
    [
      () => drawing.value.id,
      () => JSON.stringify(bindings.value),
      devices,
      revision,
      stale,
      issues,
      editing,
    ],
    (_, __, onCleanup) => {
      const controller = new AbortController()
      const groups = new Map<string, Binding>()

      const blocked = new Set(
        issues.value
          .filter((i) => i.severity === 'error' || i.reason === 'wiring_disabled')
          .map((i) => JSON.stringify([i.node_id, i.path.split('/bindings/')[1]?.split('/')[0]])),
      )

      const active = new Set<string>()

      for (const n of drawing.value.nodes)
        for (const [key, b] of Object.entries(n.bindings)) {
          const valid = !blocked.has(JSON.stringify([n.id, key]))
          if (valid) active.add(pointKey(b))

          if ((valid || editing.value) && b.device && devices.value.some((d) => d.id === b.device))
            groups.set(JSON.stringify([b.device, b.type]), b)
        }

      let cancelled = false,
        timer: number

      onCleanup(() => {
        controller.abort()
        cancelled = true
        clearTimeout(timer)
      })

      updated.value = ''
      failed.value = false
      points.value = new Map()
      if (!groups.size || !revision.value || stale.value) return

      async function poll() {
        const next = new Map<string, LivePoint>()
        let error = false
        const queue = [...groups.values()]

        async function worker() {
          while (!cancelled && queue.length) {
            const b = queue.shift()!

            try {
              const rows: LivePoint[] = []

              for (let page = 1; !cancelled; page++) {
                const { data: result, meta } = await monitorApi.pointsResponse(
                  b.device,
                  b.type,
                  page,
                  controller.signal,
                )

                if (cancelled) return

                if (meta.config_revision !== revision.value) {
                  cancelled = true
                  controller.abort()
                  points.value = new Map()
                  changed()
                  return
                }

                rows.push(...result.items)
                if (!result.items.length || rows.length >= result.total) break
              }

              for (const p of rows) {
                if (p.definition.owner_device_id !== b.device) continue

                const k = pointKey({ ...b, point: p.definition.point_id })

                if (active.has(k)) next.set(k, p)
                else if (editing.value) next.set(k, { ...p, sample: null })
              }
            } catch (e) {
              if (cancelled) return

              // 单台设备在轮询中消失时重新核对站端图纸，保留其余布局。
              if (e instanceof ApiError && e.status === 404) {
                cancelled = true
                controller.abort()
                points.value = new Map()
                changed()
                return
              }

              if (denied(e)) {
                cancelled = true
                controller.abort()
                return
              }

              error = true
            }
          }
        }

        await Promise.all(Array.from({ length: Math.min(4, queue.length) }, worker))
        if (cancelled) return

        points.value = next
        failed.value = error
        updated.value = new Date().toLocaleTimeString('zh-CN', { hour12: false })
        timer = window.setTimeout(poll, 3000)
      }

      void poll()
    },
    { immediate: true },
  )

  const status = computed(() => {
    if (stale.value) return '工程已变更'
    if (issues.value.some((i) => i.severity === 'error' || i.reason === 'wiring_disabled'))
      return '绑定待检查'
    if (!hasBindings.value) return '未绑定点位'
    if (treeError.value || failed.value) return '数据读取失败'
    if (!ready.value) return '正在加载'
    if (bindings.value.some((b) => !b.point || !devices.value.some((d) => d.id === b.device)))
      return '绑定待检查'
    if (!updated.value) return '正在更新'
    if (
      drawing.value.nodes.some((n) =>
        Object.keys(n.bindings).some((k) => interpret(n, k, false, points.value).value === null),
      )
    )
      return '部分点位无效'

    return '实时更新'
  })

  return { devices, points, status, updated, treeError, loadDevices, loading }
}

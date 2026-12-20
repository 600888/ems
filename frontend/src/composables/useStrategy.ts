import { computed, ref, shallowRef, watch, onScopeDispose, toRaw } from 'vue'
import { onBeforeRouteLeave, onBeforeRouteUpdate, useRoute, useRouter } from 'vue-router'
import { ElMessage, ElMessageBox } from 'element-plus'
import { strategyApi } from '@/api/strategy'
import { ApiError, errorMessage } from '@/api/http'
import { useAuthStore } from '@/stores/auth'
import { canTakeOver, configChange, navigation, validate } from '@/domain/strategy'
import type {
  Change,
  Mode,
  Regulation,
  Settings,
  StrategyResult,
  StrategyService,
  Source,
} from '@/types/strategy'
import { powerNavigation, powerError } from '@/domain/power'
import type { PowerTab, Peer, SocMode } from '@/types/power'

export function useStrategy() {
  const route = useRoute(),
    router = useRouter(),
    auth = useAuthStore()
  const nav = computed(() => navigation(route.query.mode, route.query.tab, route.query.grid))
  const state = shallowRef<StrategyResult>()
  const workspace = computed(() => state.value?.workspace)

  const power = computed(() => {
    const w = workspace.value
    // 站端尚未提供并网限值时，默认打开已接入的需量控制，不覆盖显式页签。
    const fallback = w && (!w.power || !w.settings.limits) ? 'demand' : 'limits'
    return powerNavigation(route.query.tab ?? fallback, route.query.part)
  })

  const isPower = computed(() => route.name === 'power')
  const section = computed(() => (isPower.value ? power.value.section : nav.value.section))
  const demo = computed(() => import.meta.env.DEV && route.query.demo === '1')
  const form = ref<Settings>()
  const loading = ref(false),
    saving = ref(false),
    error = ref(''),
    blocked = ref(false)
  const dirty = computed(
    () => JSON.stringify(form.value) !== JSON.stringify(workspace.value?.settings),
  )
  const permission = computed(() => !!workspace.value?.canConfigure && auth.can('device.write'))
  const control = computed(() => !!workspace.value?.canControl && auth.can('command.yt'))

  const writable = computed(
    () =>
      !blocked.value &&
      !saving.value &&
      (section.value === 'manual' ? control.value : permission.value),
  )

  const issue = computed(() => {
    if (!form.value) return ''
    if (!isPower.value) return validate(nav.value.section, form.value)

    const key = power.value.section
    if (key === 'demand' || key === 'export') return validate(key, form.value)

    return powerError(key, form.value, workspace.value?.power)
  })

  function reset() {
    form.value = workspace.value ? structuredClone(workspace.value.settings) : undefined
  }

  let service: StrategyService = strategyApi
  let controller: AbortController | undefined

  async function load() {
    controller?.abort()
    const { signal } = (controller = new AbortController())
    error.value = ''
    blocked.value = false
    loading.value = true
    state.value = undefined
    reset()

    try {
      if (import.meta.env.DEV && demo.value) {
        const { createPreview } = await import('../../dev/strategy-preview')
        if (signal.aborted) return
        if (service === strategyApi) service = createPreview()
      } else service = strategyApi

      const result = await service.load(String(route.query.domain ?? ''), signal)

      if (!signal.aborted) {
        state.value = result
        reset()
      }
    } catch (e) {
      if (!signal.aborted)
        error.value =
          e instanceof ApiError && [404, 501].includes(e.status)
            ? '策略服务尚未接通，无法读取配置或提交控制。'
            : errorMessage(e)
    } finally {
      if (!signal.aborted) loading.value = false
    }
  }

  watch([() => route.query.domain, demo, () => auth.user?.user_id], () => void load(), {
    immediate: true,
  })

  async function allowLeave() {
    if (!auth.full) return true
    if (saving.value) return false
    if (!dirty.value) return true

    try {
      await ElMessageBox.confirm('离开后将丢弃本页未保存的修改。', '确认离开', {
        confirmButtonText: '丢弃修改',
        cancelButtonText: '继续编辑',
      })
      return true
    } catch {
      return false
    }
  }

  onBeforeRouteLeave(allowLeave)
  onBeforeRouteUpdate(allowLeave)
  watch(section, reset)

  function beforeUnload(e: BeforeUnloadEvent) {
    if (dirty.value || saving.value) {
      e.preventDefault()
      e.returnValue = true
    }
  }

  window.addEventListener('beforeunload', beforeUnload)
  // 轮询仅更新无修改、无弹窗的工作区。过期响应不能覆盖保存结果和其他调度域。
  let polling = false

  const pauseRefresh = () =>
    dirty.value ||
    saving.value ||
    blocked.value ||
    document.hidden ||
    !!document.querySelector('[role="dialog"]')

  const timer = window.setInterval(async () => {
    const current = state.value
    const signal = controller?.signal
    if (!current || !signal || polling || demo.value || pauseRefresh()) return

    polling = true

    try {
      const result = await service.load(current.workspace.domain, signal)
      if (signal.aborted || state.value !== current || pauseRefresh()) return

      state.value = result

      if (JSON.stringify(current.workspace.settings) !== JSON.stringify(result.workspace.settings))
        reset()
    } catch (e) {
      if (!signal.aborted && state.value === current && !pauseRefresh()) {
        blocked.value = true
        error.value = '策略数据刷新失败，请重新读取。' + errorMessage(e)
      }
    } finally {
      polling = false
    }
  }, 3000)

  onScopeDispose(() => {
    window.clearInterval(timer)
    controller?.abort()
    window.removeEventListener('beforeunload', beforeUnload)
  })

  function navigate(query: {
    mode?: Mode
    tab?: Source | PowerTab
    part?: Peer | SocMode
    grid?: Regulation
    domain?: string
    demo?: string
  }) {
    void router.push({ query: { ...route.query, ...query } })
  }

  async function submit(change: Change) {
    const current = state.value
    if (!current || saving.value || blocked.value) return false

    if (change.kind === 'configure') {
      if (
        !permission.value ||
        issue.value ||
        section.value !== change.section ||
        (change.section === 'di' && !change.reason?.trim())
      )
        return false
    } else if (
      !control.value ||
      !canTakeOver(current.workspace, change.source, change.platform) ||
      !change.reason.trim()
    )
      return false

    saving.value = true

    try {
      const result = await service.submit(current, structuredClone(toRaw(change)))
      if (state.value !== current) return false

      state.value = result
      reset()

      ElMessage.success(
        demo.value
          ? '演示状态已更新，未下发设备'
          : change.kind === 'control'
            ? '已提交控制请求，请核对当前控制状态'
            : '配置已保存',
      )

      return true
    } catch (e) {
      if (e instanceof ApiError && (e.effect === 'Unknown' || e.status === 409)) {
        blocked.value = true
        error.value =
          e.status === 409
            ? e.reason === 'strategy_command_pending'
              ? errorMessage(e)
              : '配置或控制权已改变，请重新读取。'
            : '操作结果未知，请重新读取并核实，勿重复提交。'
      }

      ElMessage.error(error.value || errorMessage(e))
      return false
    } finally {
      saving.value = false
    }
  }

  function save(reason?: string) {
    const key = section.value
    if (key !== 'manual' && form.value && dirty.value && !issue.value)
      return submit(configChange(toRaw(form.value), key, key === 'di' ? reason : undefined))

    return false
  }

  return {
    nav,
    power,
    demo,
    workspace,
    form,
    loading,
    saving,
    error,
    blocked,
    dirty,
    control,
    writable,
    issue,
    reset,
    load,
    navigate,
    save,
    submit,
  }
}

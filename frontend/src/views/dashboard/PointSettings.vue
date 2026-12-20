<script setup lang="ts">
import { computed, ref, shallowRef, watch } from 'vue'
import { ElMessage } from 'element-plus'
import ActionBtn from '@/components/common/ActionBtn.vue'
import {
  branches,
  metricKeys,
  metrics,
  scaleFor,
  type DashboardMetric,
  type DashboardResult,
  type Sources,
  type Metric,
} from '@/domain/dashboard'
import type { LivePoint } from '@/api/monitor'
import { readDevice } from '@/composables/useDashboard'

const props = defineProps<{
  bindings: Sources
  liveMetrics: DashboardResult['metrics']
  devices: { id: string; name: string }[]
  save: (map: Sources) => void
}>()

const emit = defineEmits<{ close: [] }>()
const draft = ref<Sources>(
  Object.fromEntries(Object.entries(props.bindings).map(([key, b]) => [key, { ...b }])),
)
const selected = ref<Metric>('pv')

const qualities: Record<DashboardMetric['quality'], string> = {
  good: '正常',
  unbound: '未匹配',
  ambiguous: '多个候选点，请手动选择',
  unit_mismatch: '单位不匹配',
  unresolved: '设备或测点已变更',
  disabled: '设备、通道或测点已停用',
  missing: '暂无采样',
  stale: '采样已过期',
  invalid: '采样无效',
}

const active = computed(() => props.liveMetrics[selected.value])

const sourceLabel = computed(() => {
  const source = active.value?.source
  if (!source) return ''

  const name = props.devices.find((d) => d.id === source.device)?.name ?? source.device
  return name + ' / ' + source.point + (source.scale < 0 ? ' · 已反向' : '')
})

const device = computed(() => draft.value[selected.value]?.device ?? '')
const rows = shallowRef<LivePoint[]>([])
const error = ref('')
const loading = ref(false)
const current = computed(() => draft.value[selected.value])
const candidates = computed(() =>
  rows.value.filter(({ definition: d }) => d.enabled && scaleFor(selected.value, d.unit) !== null),
)

watch(
  device,
  (id, _, cleanup) => {
    error.value = ''
    rows.value = []
    loading.value = false
    if (!id) return

    if (!props.devices.some((d) => d.id === id)) {
      error.value = '原设备已不可用，请重新选择'
      return
    }

    const controller = new AbortController()
    cleanup(() => controller.abort())
    loading.value = true

    void readDevice(id, controller.signal)
      .then((result) => {
        if (!controller.signal.aborted) rows.value = result.rows
      })
      .catch(() => {
        if (!controller.signal.aborted) error.value = '无法读取该设备的遥测点'
      })
      .finally(() => {
        if (!controller.signal.aborted) loading.value = false
      })
  },
  { immediate: true },
)

function choose(id: string) {
  if (id) draft.value[selected.value] = { device: id, point: '' }
  else delete draft.value[selected.value]
}

function apply() {
  const missing = metricKeys.find((k) => draft.value[k] && !draft.value[k]?.point)

  if (missing) {
    selected.value = missing
    ElMessage.warning('请选择遥测点或清除设备选择')
    return
  }

  try {
    props.save({ ...draft.value })
    emit('close')
  } catch {
    ElMessage.error('浏览器无法保存测点设置')
  }
}
</script>
<template>
  <el-dialog
    :model-value="true"
    title="首页测点设置"
    width="min(510px,94vw)"
    @close="emit('close')"
  >
    <p class="mb-4 text-muted">
      默认在全站查找唯一匹配的遥测。手动指定时请选择全站汇总值，设置仅对本机当前账号和电站生效。
    </p>
    <el-form label-position="top">
      <el-form-item label="首页指标">
        <el-select v-model="selected" :teleported="false">
          <el-option
            v-for="k in metricKeys"
            :key="k"
            :value="k"
            :label="metrics[k][0] + ' (' + metrics[k][1] + ')' + (draft[k] ? ' · 手动' : '')"
          />
        </el-select>
      </el-form-item>
      <div v-if="active" class="mb-4 break-all text-muted" aria-live="polite">
        <p>当前读数 · {{ qualities[active.quality] }}</p>
        <p v-if="sourceLabel">{{ sourceLabel }}</p>
      </div>
      <el-form-item label="来源设备">
        <el-select
          :model-value="device"
          :teleported="false"
          clearable
          filterable
          placeholder="自动匹配全站遥测"
          @change="choose"
        >
          <el-option v-for="d in devices" :key="d.id" :value="d.id" :label="d.name" />
        </el-select>
      </el-form-item>
      <el-form-item v-if="current" label="遥测点" :error="error">
        <el-select
          v-model="current.point"
          :teleported="false"
          filterable
          :loading="loading"
          no-data-text="无匹配单位的启用测点"
        >
          <el-option
            v-for="{ definition: d } in candidates"
            :key="d.point_id"
            :value="d.point_id"
            :label="d.name + ' · ' + d.code + ' (' + d.unit + ')'"
          />
        </el-select>
      </el-form-item>
      <p v-else class="text-muted">
        自动匹配 {{ metrics[selected][2] }} 或 {{ metrics[selected][0]
        }}{{ selected === 'grid' ? '，并网有功按送出为正换算' : '' }}
      </p>
      <template v-if="branches.some((k) => k === selected)">
        <el-checkbox v-if="current" v-model="current.reverse">反转测点正负号</el-checkbox>
        <p class="mt-2 text-muted">首页以光伏发电、电网购电、储能放电、负载用电为正。</p>
      </template>
    </el-form>
    <template #footer>
      <ActionBtn @click="emit('close')">取消</ActionBtn>
      <ActionBtn class="ml-3" variant="primary" @click="apply">保存设置</ActionBtn>
    </template>
  </el-dialog>
</template>

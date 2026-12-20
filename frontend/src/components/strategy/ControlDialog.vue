<script setup lang="ts">
import { computed, ref } from 'vue'
import type { Workspace, Source, Mode, Change, Manual } from '@/types/strategy'
import {
  modeOf,
  tabInfo,
  controlName,
  sources,
  modes,
  canTakeOver,
  validate,
} from '@/domain/strategy'
import ActionBtn from '@/components/common/ActionBtn.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import ModePicker from './ModePicker.vue'
import StrategyField from './StrategyField.vue'
import ManualInputs from './ManualInputs.vue'

const props = defineProps<{
  data: Workspace
  initial: Source
  manual: Manual
  manualOnly: boolean
  busy: boolean
  demo: boolean
}>()

defineEmits<{ close: []; confirm: [change: Change] }>()
const source = ref(props.initial)
const mode = computed(() => modeOf(source.value))
const reason = ref('')
const form = ref({ ...props.manual })
const platform = ref(props.data.settings.vpp.platform)

const choices = computed(() =>
  sources[mode.value].map((value) => ({
    value,
    label: tabInfo[value][0],
    icon: tabInfo[value][1],
  })),
)

const issue = computed(() => {
  if (!canTakeOver(props.data, source.value, platform.value))
    return '目标不可用，请核实通道、控制授权及有效配置。'
  if (source.value === 'manual')
    return validate('manual', { ...props.data.settings, manual: form.value })
  if (
    source.value === props.data.control &&
    (source.value !== 'vpp' || platform.value === props.data.settings.vpp.platform)
  )
    return '当前已由该来源控制。'

  return reason.value.trim() ? '' : '请填写切换原因'
})

const change = computed<Change>(() => ({
  kind: 'control',
  source: source.value,
  reason: source.value === 'manual' ? form.value.reason : reason.value,
  ...(source.value === 'manual' ? { manual: { ...form.value } } : {}),
  ...(source.value === 'vpp' ? { platform: platform.value } : {}),
}))

function selectMode(m: Mode) {
  if (m !== mode.value) source.value = sources[m][0]
}
</script>
<template>
  <el-dialog
    :model-value="true"
    width="min(720px, 95vw)"
    align-center
    :title="demo ? '切换控制模式 · 开发演示' : '切换控制模式'"
    :close-on-click-modal="false"
    :close-on-press-escape="!busy"
    :show-close="!busy"
    @close="$emit('close')"
  >
    <div class="grid gap-4">
      <div class="flex flex-wrap gap-2 justify-between">
        <span>
          {{ data.station }} / {{ data.domains.find((d) => d.value === data.domain)?.label }}
        </span>
        <span class="text-ok">当前 {{ controlName(data.control) }}</span>
      </div>
      <ModePicker
        label="目标控制模式"
        :disabled="busy || manualOnly"
        :options="modes"
        :model-value="mode"
        @update:model-value="selectMode"
      />
      <ModePicker
        label="控制来源"
        v-model="source"
        :disabled="busy || manualOnly"
        :options="choices"
      />
      <ManualInputs v-if="source === 'manual'" v-model="form" :scopes="data.channels.manual" />
      <template v-else>
        <StrategyField
          v-if="source === 'vpp'"
          v-model="platform"
          label="目标平台"
          :options="data.platforms"
        />
        <StrategyField v-model="reason" label="切换原因" placeholder="请填写本次切换原因" />
      </template>
      <InfoBar
        tone="warn"
        :title="controlName(data.control) + ' → ' + controlName(source)"
        :text="
          source === 'manual'
            ? '手动到期后检查并恢复有效计划。'
            : mode === 'remote'
              ? '接管后只接受新来源的有效指令。'
              : '按当前有效计划恢复控制。'
        "
      />
    </div>
    <template #footer>
      <div class="flex flex-wrap items-center gap-3">
        <span class="text-small text-muted mr-auto">
          {{ issue || (demo ? '仅更新演示状态' : '切换操作将写入审计日志') }}
        </span>
        <ActionBtn :disabled="busy" @click="$emit('close')">取消</ActionBtn>
        <ActionBtn
          variant="primary"
          :disabled="!!issue"
          :loading="busy"
          @click="$emit('confirm', change)"
        >
          确认{{ source === data.control ? '更新' : '切换' }}
        </ActionBtn>
      </div>
    </template>
  </el-dialog>
</template>

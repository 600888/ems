<script setup lang="ts">
import { computed } from 'vue'
import type { Regulation, Workspace, GridControl } from '@/types/strategy'
import { regulation } from '@/domain/strategy'
import StatusTag from '@/components/common/StatusTag.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import StrategyPanel from './StrategyPanel.vue'
import StrategyField from './StrategyField.vue'
import ModePicker from './ModePicker.vue'
import TrendPanel from './TrendPanel.vue'
import RecordTable from './RecordTable.vue'
const props = defineProps<{ kind: Regulation; data: Workspace; editable: boolean }>()
const config = defineModel<GridControl>({ required: true })
defineEmits<{ select: [kind: Regulation] }>()
const meta = computed(() => regulation[props.kind])
const samples = computed(() => props.data.trends[props.kind])
const metrics = computed(() => {
  const last = samples.value.at(-1)
  return [
    { label: meta.value.kind + '指令', value: last?.request, color: 'warn' },
    { label: meta.value.kind + '实测', value: last?.actual, color: 'accent' },
    {
      label: '跟踪偏差',
      value: last?.request != null && last.actual != null ? last.actual - last.request : null,
      color: 'ink',
    },
  ]
})
</script>
<template>
  <div class="strategy-columns">
    <StrategyPanel title="AGC / AVC 调度设置" icon="radio-tower">
      <template #actions
        ><StatusTag
          :tone="data.control === 'grid' ? 'ok' : 'mute'"
          :label="data.control === 'grid' ? '已获控制权' : '未接管'"
      /></template>
      <ModePicker
        label="调节类型"
        :options="
          [
            { value: 'agc', label: 'AGC 有功' },
            { value: 'avc', label: 'AVC 无功' },
          ] as const
        "
        :model-value="kind"
        @update:model-value="$emit('select', $event)"
      />
      <fieldset class="strategy-fields" :disabled="!editable" :inert="!editable">
        <div class="flex items-center gap-3">
          <h3 class="strategy-section mr-auto">{{ meta.title }} · {{ meta.label }}</h3>
          <span class="text-muted">启用 {{ meta.title }}</span
          ><el-switch v-model="config.enabled" :aria-label="'启用 ' + meta.title" />
        </div>
        <StrategyField v-model="config.channel" label="调度通道" :options="data.channels[kind]" />
        <div class="field-pair">
          <StrategyField
            v-model="config.target"
            :label="kind === 'agc' ? '有功控制目标' : '调节方式'"
            :options="kind === 'agc' ? ['储能净功率', '并网点有功功率'] : ['无功功率']"
          />
          <StrategyField v-model="config.validSeconds" label="指令有效期" unit="s" />
          <StrategyField v-model="config.min" :label="meta.kind + '下限'" :unit="meta.unit" />
          <StrategyField v-model="config.max" :label="meta.kind + '上限'" :unit="meta.unit" />
        </div>
        <div class="hairline" />
        <h3 class="strategy-section">通信异常处理</h3>
        <div class="field-pair">
          <StrategyField v-model="config.heartbeat" label="心跳超时" unit="s" /><StrategyField
            model-value="暂停该通道指令并告警"
            label="超时动作"
            disabled
          />
        </div>
      </fieldset>
      <InfoBar
        class="mt-auto"
        :text="
          '偏差按实测值减指令值计算。' +
          (kind === 'avc'
            ? '无功方向采用站端测点约定。'
            : config.target === '储能净功率'
              ? '储能放电为正，充电为负。'
              : '并网点购电为正，上网为负。')
        "
      />
    </StrategyPanel>
    <div class="strategy-stack">
      <TrendPanel
        :key="kind"
        :title="meta.title + ' ' + meta.kind + '跟踪'"
        :zone="data.zone"
        :samples="samples"
        :unit="meta.unit"
        :metrics="metrics"
        :lines="[
          { key: 'request', label: meta.title + ' 指令', color: 'warn', step: true },
          { key: 'actual', label: meta.kind + '实测', color: 'accent' },
        ]"
      />
      <RecordTable
        :key="'records-' + kind"
        :title="'最近 ' + meta.title + ' 指令'"
        :data="data.records[kind]"
      />
    </div>
  </div>
</template>

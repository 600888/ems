<script setup lang="ts">
import { computed } from 'vue'
import type { Manual, Workspace } from '@/types/strategy'
import { stationClock } from '@/domain/strategy'
import StatusTag from '@/components/common/StatusTag.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import StrategyPanel from './StrategyPanel.vue'
import ManualInputs from './ManualInputs.vue'
import TrendPanel from './TrendPanel.vue'

const props = defineProps<{ data: Workspace; editable: boolean }>()
const manual = defineModel<Manual>({ required: true })
const last = computed(() => props.data.trends.manual.at(-1))
const active = computed(() => props.data.control === 'manual')
</script>
<template>
  <div class="strategy-columns">
    <StrategyPanel title="手动功率设置" icon="sliders-horizontal">
      <template #actions>
        <StatusTag :tone="active ? 'ok' : 'mute'" :label="active ? '手动控制中' : '未接管'" />
      </template>
      <fieldset class="strategy-fields" :disabled="!editable" :inert="!editable">
        <h3 class="strategy-section">控制目标</h3>
        <ManualInputs v-model="manual" :scopes="data.channels.manual" />
      </fieldset>
      <div class="hairline" />
      <h3 class="strategy-section">当前手动任务</h3>
      <template v-if="data.task">
        <p class="flex justify-between">
          操作人
          <span>{{ data.task.operator }}</span>
        </p>
        <p class="flex justify-between">
          有效时段
          <span>
            {{ stationClock(data.task.started, data.zone) }} –
            {{ stationClock(data.task.expires, data.zone) }}
          </span>
        </p>
        <p class="flex justify-between">
          到期处理
          <span class="text-accent">退出手动，检查并恢复有效计划</span>
        </p>
      </template>
      <p v-else class="text-muted">暂无手动任务</p>
      <InfoBar class="mt-auto" text="手动目标仍受设备能力、SOC 和并网点保护限制。" />
    </StrategyPanel>
    <div class="strategy-stack">
      <TrendPanel
        title="储能功率跟踪"
        unit="kW"
        :samples="data.trends.manual"
        :zone="data.zone"
        :metrics="[
          { label: '手动请求', value: last?.request, color: 'ink' },
          { label: '约束后目标', value: last?.target, color: 'warn' },
          { label: '实测功率', value: last?.actual, color: 'accent' },
        ]"
        :lines="[
          { key: 'request', label: '手动请求', color: 'muted' },
          { key: 'target', label: '约束后目标', color: 'warn' },
          { key: 'actual', label: '实测功率', color: 'accent' },
        ]"
      />
      <StrategyPanel title="当前功率限制" icon="shield-check">
        <template v-if="data.task">
          <div class="flex flex-wrap gap-4">
            可用放电功率
            <strong class="text-warn mr-auto">{{ data.task.limit }} kW</strong>
            当前 SOC
            <strong>{{ data.task.soc }}%</strong>
          </div>
          <div v-if="last?.request && last.request > 0" class="h-3 rounded overflow-hidden bg-warn">
            <div
              class="bg-ok h-full"
              :style="{ width: Math.min(100, (100 * data.task.limit) / last.request) + '%' }"
            />
          </div>
          <InfoBar :text="data.task.constraint || '暂无额外限制'" />
        </template>
        <InfoBar v-else text="当前无生效的手动目标。提交前请核实控制范围与有效时长。" />
      </StrategyPanel>
    </div>
  </div>
</template>

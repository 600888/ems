<script setup lang="ts">
import { computed } from 'vue'
import type { Soc, SocMode, PowerReadings } from '@/types/power'
import { fmt, socModes } from '@/domain/power'
import PowerForm from './PowerForm.vue'
import PowerRange from './PowerRange.vue'
import ModePicker from '@/components/strategy/ModePicker.vue'
import Field from '@/components/strategy/StrategyField.vue'
import StrategyPanel from '@/components/strategy/StrategyPanel.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import EmptyState from '@/components/common/EmptyState.vue'

const props = defineProps<{
  readings: PowerReadings
  mode: SocMode
  saved: Soc
  editable: boolean
  issue: string
}>()

defineEmits<{ select: [mode: SocMode] }>()
const s = defineModel<Soc>({ required: true })

const fields = [
  ['lowWarn', '下限一级保护'],
  ['lowReset', '下限一级恢复'],
  ['lowStop', '下限二级保护'],
  ['lowResume', '下限二级恢复'],
  ['highWarn', '上限一级保护'],
  ['highReset', '上限一级恢复'],
  ['highStop', '上限二级保护'],
  ['highResume', '上限二级恢复'],
] as const

const current = computed(() => props.readings.soc.at(-1)?.actual ?? null)
const values = computed(() => props.readings.units.flatMap((u) => (u.soc == null ? [] : [u.soc])))
const min = computed(() => (values.value.length ? Math.min(...values.value) : null))
const max = computed(() => (values.value.length ? Math.max(...values.value) : null))

const metrics = computed(() => [
  ['系统 SOC', fmt(current.value), '%', 'text-accent'],
  ['最低单元 SOC', fmt(min.value), '%', ''],
  ['最高单元 SOC', fmt(max.value), '%', ''],
  [
    '单元极差',
    fmt(max.value == null || min.value == null ? null : max.value - min.value),
    '百分点',
    'text-ok',
  ],
])
</script>
<template>
  <div class="strategy-columns">
    <PowerForm title="SOC 保护设置" :editable="editable">
      <template #default>
        <h3 class="strategy-section">
          系统充放电边界
          <span class="ml-auto text-body font-normal text-muted">SOC 均衡</span>
          <el-switch v-model="s.balance" aria-label="SOC 均衡" />
        </h3>
        <div class="field-pair">
          <Field
            v-model="s.min"
            label="SOC 下限"
            unit="%"
            :error="issue.startsWith('SOC 下') ? issue : ''"
          />
          <Field
            v-model="s.max"
            label="SOC 上限"
            unit="%"
            :error="issue.startsWith('SOC 上') ? issue : ''"
          />
        </div>
        <div class="hairline" />
        <h3 class="strategy-section">
          储能单元保护
          <span class="ml-auto text-body font-normal text-muted">参数同步</span>
          <el-switch v-model="s.sync" aria-label="参数同步" />
        </h3>
        <div class="grid grid-cols-2 gap-4 min-[1550px]:grid-cols-4">
          <Field
            v-for="[key, label] in fields"
            :key="key"
            v-model="s[key]"
            :label="label"
            unit="%"
            :disabled="!s.sync"
          />
        </div>
        <Field
          v-if="mode === 'socGrid'"
          v-model="s.recharge"
          label="主动补电 SOC"
          unit="%"
          :disabled="!s.sync"
        />
      </template>
      <template #selector>
        <ModePicker
          label="运行场景"
          :model-value="mode"
          :options="socModes"
          @update:model-value="$emit('select', $event)"
        />
      </template>
      <template #hint>
        <InfoBar
          :text="
            readings.capabilities && mode === 'socIsland'
              ? '离网参数仅保存。当前策略进程离网时暂停遥调。'
              : '一级保护触发预警，二级保护禁止对应方向的充电或放电。'
          "
        />
      </template>
    </PowerForm>
    <div class="strategy-stack">
      <PowerRange
        title="系统 SOC 与充放电边界"
        icon="battery-medium"
        :status="saved.balance ? '均衡已启用' : '均衡已关闭'"
        :tone="saved.balance ? 'ok' : 'mute'"
        :low="saved.min"
        :high="saved.max"
        :start="0"
        :end="100"
        :value="current"
        unit="%"
        label="当前 SOC"
        low-label="下限"
        high-label="上限"
      >
        <template #metrics>
          <div class="grid grid-cols-2 gap-y-3 sm:grid-cols-4 sm:divide-x divide-line">
            <div
              v-for="[label, v, unit, c] in metrics"
              :key="label"
              class="sm:pl-5 first:pl-0 text-small text-muted"
            >
              {{ label }}
              <p>
                <b class="text-metric mr-2" :class="c || 'text-ink'">{{ v }}</b>
                {{ unit }}
              </p>
            </div>
          </div>
        </template>
      </PowerRange>
      <StrategyPanel title="储能单元 SOC 分布" icon="chart-no-axes-combined" class="flex-1">
        <template #actions>
          <span class="text-muted">{{ values.length }} / {{ readings.units.length }} 台有数据</span>
        </template>
        <div v-if="readings.units.length" class="power-units flex-1">
          <template v-for="u in readings.units" :key="u.label">
            <span>{{ u.label }}</span>
            <div class="h-3 rounded bg-raised overflow-hidden">
              <div
                class="h-full rounded"
                :class="u.soc === max ? 'bg-ok' : 'bg-accent'"
                :style="{ width: (u.soc ?? 0) + '%' }"
              />
            </div>
            <span>{{ fmt(u.soc) }}%</span>
            <span :class="u.soc === min ? 'text-warn' : 'text-muted'">
              {{
                u.soc == null || min === max
                  ? '—'
                  : u.soc === max
                    ? '最高'
                    : u.soc === min
                      ? '最低'
                      : ''
              }}
            </span>
          </template>
        </div>
        <EmptyState v-else title="暂无单元 SOC 数据" />
        <InfoBar
          :text="
            (mode === 'socGrid' ? '并网' : '离网') +
            '已保存的系统 SOC 范围为 ' +
            saved.min +
            '% 至 ' +
            saved.max +
            '%。'
          "
        />
      </StrategyPanel>
    </div>
  </div>
</template>

<script setup lang="ts">
import { computed, ref } from 'vue'
import type { Sample } from '@/types/strategy'
import type { ChartSeries } from '@/types/ui'
import { fmt } from '@/domain/power'
import { stationClock, signed } from '@/domain/strategy'
import LineChart from '@/components/charts/LineChart.vue'
import EmptyState from '@/components/common/EmptyState.vue'
import StrategyPanel from './StrategyPanel.vue'

const props = defineProps<{
  title: string
  unit: string
  zone: string
  samples: Sample[]
  metrics: { label: string; value?: number | null; color: string; unit?: string }[]
  lines: {
    key: 'request' | 'target' | 'actual'
    label: string
    color: string
    constant?: number
    step?: boolean
  }[]
  hours?: number
  bars?: boolean
}>()

const range = ref(1)

const visible = computed(() => {
  const hours = props.hours
  if (!hours) return props.samples.slice(-Math.ceil(props.samples.length * range.value))

  const end = props.samples.at(-1)?.time ?? 0
  return props.samples.filter((s) => s.time >= end - hours * range.value * 3600000)
})

const time = (ts: number) => stationClock(ts, props.zone)

const series = computed<ChartSeries[]>(() =>
  props.lines.map((l) => {
    const values = visible.value.map((s) => {
      const value = l.constant ?? s[l.key]
      return value != null && Number.isFinite(value) ? value : null
    })
    return {
      name: l.label,
      color: 'var(--c-' + l.color + ')',
      values,
      timestamps: visible.value.map((s) => s.time),
      step: l.step,
      dashed: l.key !== 'actual',
    }
  }),
)

const ticks = computed(() => {
  let min = 0,
    max = 0

  for (const line of series.value) {
    for (const v of line.values) {
      if (v == null) continue

      min = Math.min(min, v)
      max = Math.max(max, v)
    }
  }

  if (min === max) return [1, 0.75, 0.5, 0.25, 0]

  const raw = (max - min) / 4
  const multiple = 10 ** Math.floor(Math.log10(raw))
  const step = ([1, 2, 2.5, 5].find((n) => n * multiple >= raw) ?? 10) * multiple
  const high = (props.bars ? Math.floor(max / step) + 1 : Math.ceil(max / step)) * step
  return Array.from(
    { length: Math.max(2, Math.round(high / step) - Math.floor(min / step) + 1) },
    (_, i) => Number((high - i * step).toPrecision(6)),
  )
})

const limits = computed<[number, number]>(() => [
  visible.value[0]?.time ?? 0,
  visible.value.at(-1)?.time ?? 0,
])

const height = (v: number) =>
  Number.isFinite(v) ? Math.max(0, (100 * v) / (ticks.value[0] || 1)) : 0
</script>
<template>
  <StrategyPanel :title="title" :icon="bars ? 'chart-no-axes-combined' : 'activity'" class="flex-1">
    <template #actions>
      <slot name="status" />
      <span v-if="samples.length" class="text-small text-muted">
        更新于 {{ time(samples.at(-1)!.time) }}
      </span>
      <select
        v-model="range"
        class="rounded border border-line bg-sidebox px-2 py-1.5 text-small"
        aria-label="图表范围"
      >
        <option :value="1">{{ hours ? '近 ' + hours + ' 小时' : '全部样本' }}</option>
        <option :value="0.5">{{ hours ? '近 ' + hours / 2 + ' 小时' : '最近一半' }}</option>
      </select>
    </template>
    <div
      class="grid divide-x divide-line"
      :class="metrics.length === 4 ? 'grid-cols-2 sm:grid-cols-4 gap-y-3' : 'grid-cols-3'"
    >
      <div v-for="m in metrics" :key="m.label" class="min-w-0 px-2 first:pl-0 md:px-6">
        <div class="text-small text-muted">{{ m.label }}</div>
        <div class="mt-1 flex flex-wrap items-baseline gap-x-2">
          <strong
            class="text-lead sm:text-metric tabular-nums wrap-anywhere"
            :style="{ color: 'var(--c-' + m.color + ')' }"
          >
            {{
              hours
                ? fmt(m.value)
                : bars && m.value != null && Number.isFinite(m.value)
                  ? m.value
                  : signed(m.value)
            }}
          </strong>
          <span class="text-small text-muted">{{ m.unit ?? unit }}</span>
        </div>
      </div>
    </div>
    <div class="flex flex-wrap items-center gap-x-4 gap-y-1 text-small text-muted">
      <span class="mr-auto">{{ unit === '%' ? 'SOC' : '功率' }} ({{ unit }})</span>
      <span v-for="line in series" :key="line.name" class="flex items-center gap-2">
        <i
          class="w-5 border-t-2"
          :class="line.dashed && 'border-dashed'"
          :style="{ borderColor: line.color }"
        />
        {{ line.name }}
      </span>
    </div>
    <EmptyState v-if="!visible.length" title="暂无有效样本" icon="activity" />
    <div
      v-else-if="bars"
      class="relative ml-12 mb-6 flex h-52 flex-1 min-h-48 items-end justify-around border-b border-line"
    >
      <div
        v-for="tick in ticks"
        :key="tick"
        class="absolute inset-x-0 border-t border-line"
        :style="{ bottom: height(tick) + '%' }"
      >
        <span class="absolute right-full mr-2 -translate-y-1/2 text-muted text-caption">
          {{ tick }}
        </span>
      </div>
      <div
        v-for="(s, i) in visible"
        :key="s.time"
        class="relative h-full flex-1 flex items-end justify-center"
      >
        <div
          :title="time(s.time) + ' · ' + (s.actual ?? '—') + ' kW'"
          class="w-1/2 max-w-9 rounded-t bg-gradient-to-b to-transparent"
          :class="i === visible.length - 1 ? 'from-accent to-accent/30' : 'from-brand to-brand/30'"
          :style="{ height: height(s.actual ?? 0) + '%' }"
        />
        <span
          v-if="i % Math.ceil(visible.length / 6) === 0"
          class="absolute top-full mt-2 text-caption text-muted"
        >
          {{ time(s.time).slice(0, 5) }}
        </span>
      </div>
      <div
        v-if="Number.isFinite(lines[0].constant)"
        class="absolute inset-x-0 border-t-2 border-dashed border-warn pointer-events-none"
        :style="{ bottom: height(lines[0].constant!) + '%' }"
      />
    </div>
    <LineChart
      v-else
      class="min-h-[210px]"
      :series="series"
      :y-ticks="ticks"
      :time-range="limits"
      :format-hover-time="time"
      :format-axis-time="(t) => time(t).slice(0, 5)"
    />
  </StrategyPanel>
</template>

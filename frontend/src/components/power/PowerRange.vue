<script setup lang="ts">
import { computed } from 'vue'
import { fmt } from '@/domain/power'
import StrategyPanel from '@/components/strategy/StrategyPanel.vue'
import EmptyState from '@/components/common/EmptyState.vue'
import StatusTag from '@/components/common/StatusTag.vue'
import type { TagTone } from '@/components/common/StatusTag.vue'

const props = defineProps<{
  title: string
  icon: string
  status?: string
  tone?: TagTone
  value: number | null
  unit: string
  low: number
  high: number
  start?: number
  end?: number
  label: string
  lowLabel: string
  highLabel: string
  split?: number
}>()

const start = computed(() => props.start ?? props.low)
const end = computed(() => props.end ?? props.high)

function pos(n: number) {
  return Math.max(0, Math.min(100, (100 * (n - start.value)) / (end.value - start.value)))
}

const fill = computed(() => {
  const origin = pos(props.split === 0 && props.low < 0 ? 0 : props.low)
  const current = pos(props.value ?? 0)
  return { left: Math.min(origin, current) + '%', width: Math.abs(origin - current) + '%' }
})
</script>
<template>
  <StrategyPanel :title="title" :icon="icon">
    <template #actions><StatusTag v-if="status" :label="status" :tone="tone" /></template>
    <slot name="metrics" />
    <div v-if="value != null && end > start" class="power-range">
      <div class="power-track">
        <div class="power-band" :style="{ left: pos(low) + '%', right: 100 - pos(high) + '%' }" />
        <div
          v-if="split != null"
          class="power-band power-feed"
          :style="{ width: pos(split) + '%' }"
        />
        <div
          v-if="split != null && split < low"
          class="power-band bg-warn!"
          :style="{ left: pos(split) + '%', width: pos(low) - pos(split) + '%' }"
        />
        <span
          v-if="split === 0 && pos(split) > 14 && pos(split) < 86"
          class="power-marker hidden sm:block"
          :style="{ left: pos(split) + '%' }"
        >
          0 {{ unit }}
        </span>
        <div class="power-band bg-accent!" :style="fill" />
        <div v-if="split != null" class="power-zero" :style="{ left: pos(split) + '%' }" />
        <div class="power-pointer" :style="{ left: pos(value) + '%' }" />
        <strong
          :style="{ left: 'clamp(min(50%, 6rem), ' + pos(value) + '%, max(50%, 100% - 6rem))' }"
        >
          {{ label }} {{ fmt(value) }} {{ unit }}
        </strong>
      </div>
      <div class="flex justify-between gap-2 mt-4 text-small">
        <span :class="split != null ? 'power-purple' : 'text-muted'">
          {{ lowLabel }} {{ fmt(low) }} {{ unit }}
        </span>
        <span v-if="split != null && low > 0" class="text-muted">
          补电 {{ fmt(split) }}{{ unit }}
        </span>
        <span class="text-warn">{{ highLabel }} {{ fmt(high) }} {{ unit }}</span>
      </div>
    </div>
    <EmptyState v-else title="暂无可展示的运行区间" :min-height="112" />
    <slot />
  </StrategyPanel>
</template>

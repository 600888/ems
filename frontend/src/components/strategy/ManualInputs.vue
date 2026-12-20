<script setup lang="ts">
import type { Manual, Option } from '@/types/strategy'
import ModePicker from './ModePicker.vue'
import StrategyField from './StrategyField.vue'

const m = defineModel<Manual>({ required: true })
defineProps<{ scopes: Option[] }>()
</script>
<template>
  <StrategyField v-model="m.scope" label="控制范围" :options="scopes" />
  <ModePicker
    label="运行方式"
    v-model="m.direction"
    :options="
      [
        { value: 'charge', label: '充电' },
        { value: 'idle', label: '待机' },
        { value: 'discharge', label: '放电' },
      ] as const
    "
    @update:model-value="
      (v) => {
        if (v === 'idle') m.power = 0
      }
    "
  />
  <div class="field-pair">
    <StrategyField
      v-model="m.power"
      :label="m.direction === 'charge' ? '充电功率' : '放电功率'"
      unit="kW"
      :disabled="m.direction === 'idle'"
    />
    <StrategyField v-model="m.minutes" label="有效时长" unit="min" />
  </div>
  <StrategyField v-model="m.reason" label="操作原因" placeholder="填写本次调节原因" />
</template>

<script setup lang="ts">
import { computed, ref } from 'vue'
import type { PowerEvent } from '@/types/power'
import RecordTable from '@/components/strategy/RecordTable.vue'

const props = defineProps<{
  events: PowerEvent[]
  kind: 'di' | 'fault'
  time: number
  zone: string
}>()

const emergency = props.kind === 'di'
const days = ref(emergency ? 30 : 7)

const table = computed(() => {
  const date = new Intl.DateTimeFormat('sv-SE', {
    timeZone: props.zone,
    dateStyle: 'short',
    timeStyle: 'medium',
  })
  return {
    headers: emergency
      ? ['发生时间', '输入端口', '事件类型', '联动结果', '状态']
      : ['发生时间', '通信对象', '持续时间', '触发条件', '处置结果'],
    rows: props.events
      .filter((e) => e.time <= props.time && e.time >= props.time - days.value * 86400000)
      .map((e) => [date.format(e.time), e.object, e.event, e.action, e.result]),
  }
})
</script>
<template>
  <RecordTable
    :title="emergency ? '急停事件记录' : '通信异常记录'"
    :data="table"
    :limit="6"
    class="flex-1"
  >
    <select v-model="days" class="power-select" aria-label="事件时间范围">
      <option v-for="d in [1, 7, 30]" :key="d" :value="d">近 {{ d }} 天</option>
    </select>
  </RecordTable>
</template>

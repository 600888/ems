<script setup lang="ts">
import { ref } from 'vue'
import type { RecordList } from '@/types/strategy'
import StrategyPanel from './StrategyPanel.vue'
import EmptyState from '@/components/common/EmptyState.vue'

defineProps<{ title: string; data: RecordList; icon?: string; limit?: number }>()
const expanded = ref(false)

const tones: Record<string, string> = {
  已完成: 'text-ok',
  已解除: 'text-accent',
  急停触发: 'text-warn',
  零功率输出: 'text-warn',
  保持当前值: 'text-warn',
  未达触发条件: 'text-muted',
  已执行: 'text-ok',
  已接收: 'text-ok',
  在线: 'text-ok',
  有效: 'text-ok',
  执行中: 'text-ok',
  已拒绝: 'text-danger',
  离线: 'text-danger',
  已过期: 'text-warn',
  已限幅: 'text-warn',
  待执行: 'text-accent',
}
</script>
<template>
  <StrategyPanel :title="title" :icon="icon ?? 'file-clock'" flush>
    <template #actions>
      <slot />
      <button
        v-if="data.rows.length > (limit ?? 4)"
        type="button"
        class="link-action"
        @click="expanded = !expanded"
      >
        {{ expanded ? '收起' : '全部记录 (' + data.rows.length + ')' }}
      </button>
    </template>
    <div v-if="data.rows.length" class="overflow-x-auto">
      <table class="strategy-table">
        <thead>
          <tr>
            <th v-for="h in data.headers" :key="h">{{ h }}</th>
          </tr>
        </thead>
        <tbody>
          <tr v-for="(row, i) in expanded ? data.rows : data.rows.slice(0, limit ?? 4)" :key="i">
            <td v-for="(cell, j) in row" :key="j" :class="tones[cell]">
              <span v-if="tones[cell]" class="dot inline-block mr-2 align-middle" />
              {{ cell }}
            </td>
          </tr>
        </tbody>
      </table>
    </div>
    <EmptyState v-else title="暂无记录" icon="inbox" />
    <slot name="details" />
  </StrategyPanel>
</template>

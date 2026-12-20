<script setup lang="ts">
import StrategyPanel from '@/components/strategy/StrategyPanel.vue'

defineProps<{ title: string; editable: boolean }>()
const enabled = defineModel<boolean | undefined>({ default: undefined })
</script>
<template>
  <StrategyPanel :title="title" icon="sliders-horizontal">
    <template #actions>
      <template v-if="enabled !== undefined">
        <span class="text-muted">功能投入</span>
        <el-switch v-model="enabled" :disabled="!editable" aria-label="功能投入" />
      </template>
    </template>
    <slot name="selector" />
    <fieldset class="strategy-fields flex-1" :disabled="!editable" :inert="!editable">
      <slot />
    </fieldset>
    <slot name="hint" />
  </StrategyPanel>
</template>

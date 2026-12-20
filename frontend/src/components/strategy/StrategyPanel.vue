<script setup lang="ts">
import PanelBox from '@/components/common/PanelBox.vue'
import AppIcon from '@/components/common/AppIcon.vue'

defineProps<{ title: string; icon: string; flush?: boolean }>()
</script>
<template>
  <PanelBox flush>
    <header
      class="flex flex-wrap items-center gap-2.5 border-b border-line px-4 py-3 lg:px-6 min-h-[60px]"
    >
      <AppIcon :name="icon" :size="20" class="text-accent" />
      <h2 class="mr-auto text-section font-semibold">{{ title }}</h2>
      <slot name="actions" />
    </header>
    <div class="flex flex-1 flex-col min-w-0" :class="!flush && 'p-4 gap-4 lg:p-6'"><slot /></div>
  </PanelBox>
</template>

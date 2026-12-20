<script setup lang="ts" generic="T extends string">
import AppIcon from '@/components/common/AppIcon.vue'

defineProps<{
  label: string
  options: readonly { value: T; label: string; icon?: string; hint?: string }[]
  modelValue: T
  disabled?: boolean
}>()

defineEmits<{ 'update:modelValue': [value: T] }>()
</script>
<template>
  <div
    role="group"
    :aria-label="label"
    class="flex gap-1 rounded-md bg-surface p-1 border border-line"
  >
    <button
      v-for="option in options"
      :key="option.value"
      type="button"
      :aria-pressed="modelValue === option.value"
      :disabled="disabled"
      class="flex flex-1 flex-col items-center justify-center rounded px-2 py-1.5 text-body font-medium transition-colors"
      :class="
        option.value === modelValue
          ? 'bg-sel text-accent ring-1 ring-inset ring-accent/25'
          : 'text-muted hover:bg-raised hover:text-ink'
      "
      @click="$emit('update:modelValue', option.value)"
    >
      <span class="flex items-center gap-2">
        <AppIcon v-if="option.icon" :name="option.icon" />
        {{ option.label }}
      </span>
      <span v-if="option.hint" class="mt-1 text-caption text-muted">{{ option.hint }}</span>
    </button>
  </div>
</template>

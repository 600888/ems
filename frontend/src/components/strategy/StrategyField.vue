<script setup lang="ts">
import FormField from '@/components/common/FormField.vue'
import AppIcon from '@/components/common/AppIcon.vue'
import type { Option } from '@/types/strategy'

const model = defineModel<string | number>({ required: true })

defineProps<{
  label: string
  options?: readonly (string | Option)[]
  unit?: string
  type?: 'number' | 'text' | 'date'
  disabled?: boolean
  placeholder?: string
  error?: string
}>()

function input(e: Event) {
  const el = e.target as HTMLInputElement
  model.value = el.type === 'number' ? el.valueAsNumber : el.value
}
</script>
<template>
  <FormField :label="label" :error="error" v-slot="{ id, invalid, descriptionId }">
    <div class="field" :class="{ 'opacity-60': disabled, 'border-danger!': invalid }">
      <select v-if="options" :id="id" v-model="model" :disabled="disabled">
        <option
          v-for="o in options"
          :key="typeof o === 'string' ? o : o.value"
          :value="typeof o === 'string' ? o : o.value"
        >
          {{ typeof o === 'string' ? o : o.label }}
        </option>
      </select>
      <input
        v-else
        :id="id"
        :value="Number.isNaN(model) ? '' : model"
        :type="type ?? (typeof model === 'number' ? 'number' : 'text')"
        step="any"
        :placeholder="placeholder"
        :disabled="disabled"
        :aria-invalid="invalid"
        :aria-describedby="invalid ? descriptionId : undefined"
        @input="input"
      />
      <AppIcon v-if="options" name="chevron-down" class="suffix" />
      <span v-else-if="unit" class="suffix">{{ unit }}</span>
    </div>
  </FormField>
</template>
<style scoped>
.field {
  display: flex;
  align-items: center;
  position: relative;
  background: var(--c-sidebox);
  border: 1px solid var(--el-border-color-darker);
  border-radius: 5px;
  height: 40px;
}
.field:focus-within {
  border-color: var(--c-accent);
}
input,
select {
  min-width: 0;
  width: 100%;
  height: 100%;
  padding: 0 12px;
  background: transparent;
  outline: none;
}
select {
  appearance: none;
  cursor: pointer;
  padding-right: 34px;
  text-overflow: ellipsis;
}
option {
  background: var(--c-panel);
}
input[type='number'] {
  padding-right: 52px;
  appearance: textfield;
}
input::-webkit-inner-spin-button {
  appearance: none;
}
.suffix {
  position: absolute;
  right: 12px;
  pointer-events: none;
  color: var(--c-muted);
  font-size: var(--font-size-small);
}
</style>

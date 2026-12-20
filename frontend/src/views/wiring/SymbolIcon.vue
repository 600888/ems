<script setup lang="ts">
import type { Kind } from '@/domain/wiring'

defineProps<{ kind: Kind }>()
import { paths } from '@/domain/wiring/paths'
</script>
<template>
  <svg
    viewBox="0 0 32 32"
    fill="none"
    stroke="currentColor"
    stroke-width="1.9"
    stroke-linecap="round"
    stroke-linejoin="round"
    aria-hidden="true"
  >
    <path :d="paths[kind]" />
  </svg>
</template>

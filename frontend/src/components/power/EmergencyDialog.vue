<script setup lang="ts">
import { ref } from 'vue'
import { emergencySummary, contacts, stopModes, restartModes } from '@/domain/power'
import type { Emergency, PowerReadings } from '@/types/power'
import type { Workspace } from '@/types/strategy'
import Field from '@/components/strategy/StrategyField.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import ActionBtn from '@/components/common/ActionBtn.vue'
import AppIcon from '@/components/common/AppIcon.vue'

const props = defineProps<{
  next: Emergency
  saved: Emergency
  data: Workspace
  readings: PowerReadings
  busy: boolean
  demo: boolean
}>()

defineEmits<{ confirm: [reason: string]; close: [] }>()
const reason = ref('')

const device = (d: Emergency) =>
  props.readings.devices.find((item) => item.value === d.device)?.label ?? d.device
</script>
<template>
  <el-dialog
    :model-value="true"
    title="确认更改急停设置"
    width="min(720px,95vw)"
    align-center
    :show-close="!busy"
    :close-on-click-modal="false"
    :close-on-press-escape="!busy"
    @close="$emit('close')"
  >
    <div class="strategy-fields">
      <p>
        {{ data.station }}　/　{{ data.domains.find((d) => d.value === data.domain)?.label }}　/　{{
          next.port
        }}
      </p>
      <div class="flex gap-4 items-center bg-sidebox p-5 rounded">
        <div class="flex-1">
          <p class="text-muted mb-2">当前设置</p>
          {{ device(saved) }}
          <p>{{ emergencySummary(saved) }}</p>
        </div>
        <AppIcon name="arrow-right" />
        <div class="flex-1 text-accent">
          <p class="text-muted mb-2">更改后</p>
          {{ device(next) }}
          <p>{{ emergencySummary(next) }}</p>
        </div>
      </div>
      <InfoBar
        tone="warn"
        :text="
          readings.capabilities
            ? next.enabled
              ? '急停触发时 EMS 撤销接管并停止遥调。现场联锁负责停机及脱扣，解除后需人工接管。'
              : '退出后 EMS 不再根据此输入闭锁遥调。现场联锁不受影响。'
            : next.enabled
              ? next.port +
                ' ' +
                contacts[next.contact] +
                '时，' +
                stopModes[next.mode] +
                '。信号解除后' +
                restartModes[next.restart] +
                '。'
              : '保存后该输入端口将不再触发此急停联动。'
        "
      />
      <Field
        v-model="reason"
        label="变更原因"
        placeholder="填写变更原因"
        :error="reason.length > 256 ? '变更原因不能超过 256 个字符' : ''"
        :disabled="busy"
      />
    </div>
    <template #footer>
      <div class="flex flex-wrap gap-3 items-center">
        <span class="mr-auto text-muted">
          {{ demo ? '开发演示，仅在本次演示中保存' : '保存后立即生效' }}
        </span>
        <ActionBtn :disabled="busy" @click="$emit('close')">取消</ActionBtn>
        <ActionBtn
          variant="primary"
          :disabled="!reason.trim() || reason.length > 256"
          :loading="busy"
          @click="$emit('confirm', reason.trim())"
        >
          确认保存
        </ActionBtn>
      </div>
    </template>
  </el-dialog>
</template>

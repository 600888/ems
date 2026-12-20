<script setup lang="ts">
import { computed } from 'vue'
import type { PowerReadings, Emergency } from '@/types/power'
import type { Workspace } from '@/types/strategy'
import { options, contacts, stopModes, restartModes } from '@/domain/power'
import { stationClock } from '@/domain/strategy'
import PowerForm from './PowerForm.vue'
import EventHistory from './EventHistory.vue'
import Field from '@/components/strategy/StrategyField.vue'
import StrategyPanel from '@/components/strategy/StrategyPanel.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import AppIcon from '@/components/common/AppIcon.vue'

const props = defineProps<{
  data: Workspace
  readings: PowerReadings
  editable: boolean
  saved: Emergency
}>()

const d = defineModel<Emergency>({ required: true })
const ports = computed(
  () => props.readings.devices.find((v) => v.value === d.value.device)?.ports ?? [],
)
const signal = computed(() => props.readings.emergency)

const chain = computed(() => [
  [
    'cable',
    props.saved.port + ' · 输入触点',
    signal.value?.contact ? contacts[signal.value.contact] : '—',
  ],
  [
    'shield-check',
    '急停信号',
    signal.value?.triggered == null ? '—' : signal.value.triggered ? '已触发' : '未触发',
  ],
  ['cpu', '逆变器状态', signal.value?.inverter || '—'],
  ['battery', '电池状态', signal.value?.battery || '—'],
])
</script>
<template>
  <div class="strategy-columns">
    <PowerForm title="DI 急停设置" :editable="editable" v-model="d.enabled">
      <h3 class="strategy-section">输入信号</h3>
      <Field
        v-model="d.device"
        label="急停装置"
        :options="readings.devices"
        @update:model-value="d.port = ports[0] ?? ''"
      />
      <div class="field-pair">
        <Field v-model="d.port" label="输入端口" :options="ports" />
        <Field
          v-model="d.contact"
          label="急停触发状态"
          :options="options(contacts)"
          :disabled="!!readings.capabilities"
        />
      </div>
      <InfoBar
        :tone="signal?.triggered ? 'danger' : 'info'"
        :text="saved.port + ' 当前' + chain[0][2] + '，急停信号' + chain[1][2] + '。'"
      />
      <div class="hairline" />
      <h3 class="strategy-section">联动动作</h3>
      <Field
        v-model="d.mode"
        label="急停模式"
        :options="options(stopModes)"
        :disabled="!!readings.capabilities"
      />
      <Field
        v-model="d.restart"
        label="信号解除后"
        :options="options(restartModes)"
        :disabled="!!readings.capabilities"
      />
      <template #hint>
        <InfoBar
          tone="warn"
          :text="
            readings.capabilities
              ? '触点和动作由工程接线确定。EMS 只撤销接管并停止遥调，停机和脱扣由现场联锁执行。'
              : '修改触发状态可能立即引发停机。保存前请确认现场条件。'
          "
        />
      </template>
    </PowerForm>
    <div class="strategy-stack">
      <StrategyPanel title="急停信号监视" icon="activity">
        <div class="flex flex-1 flex-col sm:flex-row items-center gap-3">
          <template v-for="([icon, label, value], i) in chain" :key="label">
            <AppIcon v-if="i" name="arrow-right" class="text-subtle rotate-90 sm:rotate-0" />
            <div
              class="flex w-full sm:flex-1 flex-col items-center justify-center gap-2 min-h-32 bg-sidebox border border-line rounded-md"
            >
              <AppIcon :name="icon" :size="26" class="text-accent" />
              <span class="text-muted">{{ label }}</span>
              <b
                class="text-section"
                :class="
                  i === 1 && signal?.triggered
                    ? 'text-danger'
                    : value === '—'
                      ? 'text-muted'
                      : 'text-accent'
                "
              >
                {{ value }}
              </b>
            </div>
          </template>
        </div>
        <InfoBar
          :text="
            signal
              ? '最近一次采样时间为 ' + stationClock(signal.time, data.zone) + '。'
              : '暂无急停信号数据。'
          "
        />
      </StrategyPanel>
      <EventHistory kind="di" :time="data.time" :zone="data.zone" :events="readings.events.di" />
    </div>
  </div>
</template>

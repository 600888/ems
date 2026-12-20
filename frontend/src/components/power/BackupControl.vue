<script setup lang="ts">
import { computed } from 'vue'
import type { Backup, PowerReadings } from '@/types/power'
import { fmt } from '@/domain/power'
import PowerForm from './PowerForm.vue'
import PowerRange from './PowerRange.vue'
import Field from '@/components/strategy/StrategyField.vue'
import TrendPanel from '@/components/strategy/TrendPanel.vue'
import InfoBar from '@/components/common/InfoBar.vue'

const props = defineProps<{
  readings: PowerReadings
  saved: Backup
  zone: string
  editable: boolean
}>()

const b = defineModel<Backup>({ required: true })
const soc = computed(() => props.readings.soc.at(-1)?.actual ?? null)

const state = computed(() =>
  !props.saved.enabled
    ? '备用电策略已退出'
    : props.readings.rechargePower == null
      ? '未知'
      : props.readings.rechargePower > 0
        ? '补电中'
        : '未补电',
)
</script>
<template>
  <div class="strategy-columns">
    <PowerForm v-model="b.enabled" title="备用电策略设置" :editable="editable">
      <h3 class="strategy-section">备用电量</h3>
      <div class="field-pair">
        <Field v-model="b.reserve" label="备电保护 SOC" unit="%" />
        <Field v-model="b.trigger" label="补电触发 SOC" unit="%" />
        <Field v-model="b.power" label="补电功率" unit="kW" />
        <Field v-model="b.priority" label="优先储能充电 K 值" />
      </div>
      <InfoBar :text="'储能 SOC 降至 ' + fmt(b.reserve) + '% 时停止正常放电。'" />
      <div class="hairline" />
      <h3 class="strategy-section">补电条件</h3>
      <p class="switch-line py-2">
        开始补电
        <b class="text-warn">SOC ≤ {{ fmt(b.trigger) }}%</b>
      </p>
      <p class="switch-line py-2">
        结束补电
        <b class="text-ok">SOC ≥ {{ fmt(b.reserve) }}%</b>
      </p>
      <p class="switch-line py-2">
        当前状态
        <b class="text-accent">{{ state }}</b>
      </p>
      <template #hint><InfoBar text="优先充电功率按储能额定有功功率与 K 值计算。" /></template>
    </PowerForm>
    <div class="strategy-stack">
      <TrendPanel
        title="备电与补电趋势"
        :samples="readings.soc"
        :hours="12"
        :zone="zone"
        unit="%"
        :metrics="[
          { label: '当前 SOC', value: soc, color: 'accent' },
          { label: '备电保护 SOC', value: saved.reserve, color: 'warn' },
          { label: '补电触发 SOC', value: saved.trigger, color: 'purple' },
          { label: '补电功率实测', value: readings.rechargePower, color: 'ink', unit: 'kW' },
        ]"
        :lines="[
          { key: 'actual', label: '系统 SOC', color: 'accent' },
          { key: 'target', label: '备电保护', constant: saved.reserve, color: 'warn' },
          { key: 'request', label: '补电触发', constant: saved.trigger, color: 'purple' },
        ]"
      />
      <PowerRange
        title="备电区间"
        icon="battery-charging"
        :status="state"
        tone="accent"
        :value="soc"
        :low="saved.reserve"
        :high="100"
        :start="0"
        :split="saved.trigger"
        label="当前 SOC"
        unit="%"
        low-label="备电保护"
        high-label="上限"
      >
        <InfoBar
          v-if="soc != null"
          :text="
            '系统 SOC ' +
            (soc >= saved.reserve ? '高于或等于' : '低于') +
            '备电保护值，差值为 ' +
            fmt(Math.abs(soc - saved.reserve)) +
            ' 个百分点。'
          "
        />
      </PowerRange>
    </div>
  </div>
</template>

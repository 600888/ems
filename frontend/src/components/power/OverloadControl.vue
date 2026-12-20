<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import type { Overload, PowerReadings } from '@/types/power'
import { fmt, threshold } from '@/domain/power'
import PowerForm from './PowerForm.vue'
import PowerRange from './PowerRange.vue'
import Field from '@/components/strategy/StrategyField.vue'
import TrendPanel from '@/components/strategy/TrendPanel.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import ActionBtn from '@/components/common/ActionBtn.vue'

const props = defineProps<{
  readings: PowerReadings
  saved: Overload
  zone: string
  editable: boolean
}>()

const o = defineModel<Overload>({ required: true })

const meters = computed(() =>
  props.readings.meters.filter(
    (m) =>
      !props.readings.capabilities ||
      (m.value !== props.readings.capabilities.gridMeter) === o.value.parallel,
  ),
)

const machines = computed(() => (o.value.parallel ? [o.value, ...o.value.others] : [o.value]))
const savedMachines = computed(() =>
  props.saved.parallel ? [props.saved, ...props.saved.others] : [props.saved],
)
const selected = ref(0)
watch(savedMachines, () => {
  if (!savedMachines.value[selected.value]) selected.value = 0
})
const machine = computed(() => savedMachines.value[selected.value] ?? props.saved)
const limit = computed(() => threshold(machine.value))
const samples = computed(() => props.readings.loads[machine.value.meter] ?? [])
const load = computed(() => samples.value.at(-1)?.actual ?? null)
const margin = computed(() => (load.value == null ? null : limit.value - load.value))
const spare = computed(() =>
  meters.value.find((m) => !machines.value.some((t) => t.meter === m.value)),
)

function toggleParallel(enabled: boolean | string | number) {
  if (props.readings.capabilities) {
    o.value.meter = meters.value[0]?.value ?? ''
    o.value.others = []
  }

  if (enabled && !o.value.others.length) add()
}

function add() {
  if (spare.value)
    o.value.others.push({
      meter: spare.value.value,
      capacity: o.value.capacity,
      factor: o.value.factor,
    })
}
</script>
<template>
  <div class="strategy-columns">
    <PowerForm v-model="o.enabled" title="变压器保护设置" :editable="editable">
      <h3 class="strategy-section">变压器配置</h3>
      <div class="switch-line">
        <div>
          多变压器并联保护
          <p>开启后，分别配置各台并联变压器的监视电表与容量。</p>
        </div>
        <el-switch
          v-model="o.parallel"
          aria-label="多变压器并联保护"
          :disabled="!!readings.capabilities && readings.meters.length < 3 && !o.parallel"
          @change="toggleParallel"
        />
      </div>
      <template v-for="(item, i) in machines" :key="i">
        <div v-if="o.parallel" class="switch-line">
          变压器 {{ i + 1 }}
          <button v-if="i" type="button" class="text-danger" @click="o.others.splice(i - 1, 1)">
            移除
          </button>
        </div>
        <Field v-model="item.meter" label="过载监视电表" :options="meters" />
        <div class="field-pair">
          <Field v-model="item.capacity" label="变压器容量" unit="kVA" />
          <Field v-model="item.factor" label="有功折算系数" />
        </div>
        <InfoBar
          :text="
            '保护触发阈值　' +
            fmt(item.capacity) +
            ' × ' +
            fmt(item.factor) +
            ' = ' +
            fmt(threshold(item)) +
            ' kW'
          "
        />
      </template>
      <ActionBtn
        v-if="o.parallel"
        :disabled="!spare"
        disabled-reason="没有其他可用电表"
        icon="plus"
        @click="add"
      >
        添加变压器
      </ActionBtn>
      <div class="hairline" />
      <h3 class="strategy-section">过载调节</h3>
      <div class="switch-line">
        <div>
          动态扩容
          <p>储能充电功率降至零后，若仍过载，允许储能放电。</p>
        </div>
        <el-switch v-model="o.dynamic" aria-label="动态扩容" />
      </div>
      <template #hint><InfoBar text="右侧按已保存的监视电表和保护参数显示主变负荷。" /></template>
    </PowerForm>
    <div class="strategy-stack">
      <TrendPanel
        title="主变有功负荷"
        :samples="samples"
        :hours="4"
        :zone="zone"
        unit="kW"
        :metrics="[
          { label: '当前负荷', value: load, color: 'accent' },
          { label: '保护触发阈值', value: limit, color: 'warn' },
          {
            label: '剩余裕量',
            value: margin,
            color: margin != null && margin < 0 ? 'danger' : 'ok',
          },
          {
            label: '阈值占用率',
            value: load == null ? null : (load * 100) / limit,
            unit: '%',
            color: 'ink',
          },
        ]"
        :lines="[
          { key: 'actual', label: '主变负荷', color: 'accent' },
          { key: 'target', label: '保护触发阈值', constant: limit, color: 'warn' },
        ]"
      >
        <template #status>
          <select
            v-if="saved.parallel"
            v-model="selected"
            aria-label="查看变压器"
            class="power-select"
          >
            <option v-for="(t, i) in savedMachines" :key="t.meter" :value="i">
              变压器 {{ i + 1 }}
            </option>
          </select>
        </template>
      </TrendPanel>
      <PowerRange
        title="主变负荷区间"
        icon="gauge"
        :value="load"
        :low="0"
        :high="limit"
        :end="machine.capacity"
        label="当前负荷"
        unit="kW"
        low-label=""
        high-label="变压器保护"
        :status="
          !saved.enabled
            ? '已退出'
            : margin == null
              ? '无数据'
              : margin <= 0
                ? '达到阈值'
                : '低于阈值'
        "
        :tone="!saved.enabled || margin == null ? 'mute' : margin <= 0 ? 'warn' : 'ok'"
      >
        <InfoBar
          :text="
            saved.dynamic
              ? '已允许动态扩容，过载时优先降低储能充电功率。'
              : '动态扩容关闭，过载时仅降低充电功率。'
          "
        />
      </PowerRange>
    </div>
  </div>
</template>

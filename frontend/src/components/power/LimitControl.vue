<script setup lang="ts">
import { computed } from 'vue'
import type { Workspace } from '@/types/strategy'
import type { Limits, PowerReadings } from '@/types/power'
import { feedLimit, fmt } from '@/domain/power'
import PowerForm from './PowerForm.vue'
import PowerRange from './PowerRange.vue'
import Field from '@/components/strategy/StrategyField.vue'
import TrendPanel from '@/components/strategy/TrendPanel.vue'
import InfoBar from '@/components/common/InfoBar.vue'

const props = defineProps<{
  data: Workspace
  readings: PowerReadings
  saved: Limits
  editable: boolean
}>()

const model = defineModel<Limits>({ required: true })

const meters = computed(() =>
  props.readings.meters.filter(
    (m) => !props.readings.capabilities || m.value === props.readings.capabilities.gridMeter,
  ),
)

const actual = computed(() => props.readings.grid.at(-1)?.actual ?? null)
const high = computed(() => (props.saved.purchase === 'limited' ? props.saved.purchaseMax : null))
const feed = computed(() => feedLimit(props.saved, props.readings.ratedKw))
const margin = computed(() =>
  actual.value == null || high.value == null ? null : high.value - actual.value,
)

const exceeded = computed(
  () =>
    actual.value != null &&
    ((margin.value != null && margin.value < 0) ||
      (feed.value != null && actual.value < -feed.value)),
)
</script>
<template>
  <div class="strategy-columns">
    <PowerForm title="并网限值设置" :editable="editable">
      <h3 class="strategy-section">取电控制</h3>
      <div class="field-pair">
        <Field
          v-model="model.purchase"
          label="取电控制方式"
          :options="[
            { label: '取电限功率', value: 'limited' },
            { label: '无限制', value: 'unlimited' },
          ]"
        />
        <Field
          v-model="model.purchaseMax"
          label="取电功率上限"
          unit="kW"
          :disabled="model.purchase === 'unlimited'"
        />
      </div>
      <Field v-model="model.meter" label="计量来源" :options="meters" />
      <div class="hairline" />
      <h3 class="strategy-section">馈网控制</h3>
      <div class="field-pair">
        <Field
          v-model="model.feed"
          label="馈网控制方式"
          :options="[
            { label: '馈网限功率', value: 'limited' },
            { label: '无限制', value: 'unlimited' },
          ]"
        />
        <Field
          v-model="model.phase"
          label="馈网控制模式"
          :options="[
            { label: '总有功控制', value: 'total' },
            { label: '分相有功控制', value: 'phase' },
          ]"
          :disabled="model.feed === 'unlimited' || !!readings.capabilities"
        />
        <Field
          v-model="model.feedUnit"
          label="限值单位"
          :options="[
            { label: '功率值 (kW)', value: 'kW' },
            { label: '额定功率比例 (%)', value: '%' },
          ]"
          :disabled="model.feed === 'unlimited'"
        />
        <Field
          v-model="model.feedMax"
          label="馈网功率上限"
          :unit="model.feedUnit"
          :disabled="model.feed === 'unlimited'"
        />
      </div>
      <div class="hairline" />
      <div class="switch-line">
        <div>
          其他发电系统
          <p>存在未接入 EMS 的第三方发电设备时开启。</p>
        </div>
        <el-switch v-model="model.external" aria-label="其他发电系统" />
      </div>
      <Field
        v-if="model.external"
        v-model="model.externalKw"
        label="其他发电系统额定功率"
        unit="kW"
      />
      <template #hint>
        <InfoBar
          :text="
            data.settings.export.enabled
              ? '防逆流已投入，调整馈网限值时请同时核对防逆流参数。'
              : '防逆流已退出，当前按馈网控制方式运行。'
          "
        />
      </template>
    </PowerForm>
    <div class="strategy-stack">
      <TrendPanel
        title="并网点有功功率"
        :samples="readings.grid"
        :hours="4"
        :zone="data.zone"
        unit="kW"
        :metrics="[
          { label: '实时并网功率', value: actual, color: 'accent' },
          {
            label: '取电剩余裕量',
            value: margin,
            color: margin != null && margin < 0 ? 'danger' : 'ok',
          },
          { label: '取电上限', value: high, color: 'warn' },
          { label: '馈网上限', value: feed, color: 'purple' },
        ]"
        :lines="[
          { key: 'actual', label: '并网点实测', color: 'accent' },
          ...(high === null
            ? []
            : [{ key: 'target' as const, label: '取电上限', constant: high, color: 'warn' }]),
          ...(feed === null
            ? []
            : [{ key: 'request' as const, label: '馈网上限', constant: -feed, color: 'purple' }]),
        ]"
      />
      <PowerRange
        title="并网功率范围"
        icon="arrow-left-right"
        :status="
          actual == null
            ? '无数据'
            : exceeded
              ? '越限'
              : saved.phase === 'phase'
                ? '分相控制'
                : '总功率未越限'
        "
        :tone="actual == null ? 'mute' : exceeded ? 'warn' : 'ok'"
        :low="-(feed ?? 0)"
        :high="high ?? 0"
        :split="0"
        :value="high != null && feed != null ? actual : null"
        label="当前功率"
        unit="kW"
        low-label="馈网"
        high-label="取电"
      >
        <InfoBar
          :tone="exceeded ? 'warn' : 'info'"
          :text="
            high && actual != null
              ? '当前取电占上限的 ' +
                fmt((Math.max(0, actual) * 100) / high) +
                '%。图中显示已保存的限值。'
              : '未限制取电或缺少有效读数。'
          "
        />
      </PowerRange>
    </div>
  </div>
</template>

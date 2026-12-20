<script setup lang="ts">
import { computed } from 'vue'
import type { Protection, Settings, Workspace } from '@/types/strategy'
import { powerTabs } from '@/domain/power'
import StrategyPanel from '@/components/strategy/StrategyPanel.vue'
import StrategyField from '@/components/strategy/StrategyField.vue'
import ModePicker from '@/components/strategy/ModePicker.vue'
import TrendPanel from '@/components/strategy/TrendPanel.vue'
import AppIcon from '@/components/common/AppIcon.vue'
import InfoBar from '@/components/common/InfoBar.vue'
import EmptyState from '@/components/common/EmptyState.vue'

const props = defineProps<{ section: Protection; data: Workspace; editable: boolean }>()
const form = defineModel<Settings>({ required: true })
const d = computed(() => form.value.demand),
  e = computed(() => form.value.export)
const limit = computed(() => e.value.margin - (e.value.mode === 'zero' ? 0 : e.value.allowed))
const actual = computed(() => props.data.trends[props.section].at(-1)?.actual)

const diff = computed(() =>
  actual.value == null
    ? null
    : props.section === 'export'
      ? actual.value - limit.value
      : d.value.limit - actual.value,
)

const budget = computed(() => {
  const b = props.data.budget
  if (!b || b.window !== d.value.window) return null

  const total = (d.value.limit * d.value.window) / 60,
    reserved = b.lag + d.value.margin
  if (!(total > 0 && reserved >= 0)) return null

  const available = total - reserved - b.used
  return {
    total,
    available,
    minutes: Math.floor(b.remainingSeconds / 60),
    seconds: String(b.remainingSeconds % 60).padStart(2, '0'),
    items: [
      { label: '已购', value: b.used, color: 'accent' },
      { label: '剩余可用', value: Math.max(0, available), color: 'ok' },
      { label: '延迟与裕量', value: reserved, color: 'warn' },
    ],
  }
})

const steps = computed(() => [
  ['battery', '限制放电', '先降低储能放电功率'],
  ...(e.value.charge ? [['battery-charging', '吸收余电', '按可充功率增加充电']] : []),
  ...(e.value.pv ? [['sun', '光伏限发', '仍有风险时收紧出力']] : []),
  ['bell-ring', '风险告警', '上网风险仍未消除'],
])
</script>
<template>
  <div class="strategy-columns">
    <StrategyPanel :title="powerTabs[section][0] + '设置'" :icon="powerTabs[section][1]">
      <template #actions>
        <span class="text-muted">功能投入</span>
        <el-switch v-model="form[section].enabled" aria-label="功能投入" :disabled="!editable" />
      </template>
      <fieldset class="strategy-fields" :disabled="!editable" :inert="!editable">
        <template v-if="section === 'demand'">
          <h3 class="strategy-section">计量与限值</h3>
          <StrategyField v-model="d.meter" label="计量来源" :options="data.channels.demand" />
          <div class="field-pair">
            <StrategyField v-model="d.limit" label="目标需量" unit="kW" />
            <StrategyField v-model="d.window" label="固定计费窗口" unit="min" />
            <StrategyField v-model="d.margin" label="能量裕量" unit="kWh" />
            <StrategyField v-model="d.lead" label="调节提前量" unit="s" />
          </div>
          <div class="hairline" />
          <h3 class="strategy-section">调节方式</h3>
          <div class="switch-line">
            <div>
              允许储能放电
              <p>先减少充电功率，仍有超限风险时允许放电削峰。</p>
            </div>
            <el-switch v-model="d.discharge" aria-label="允许储能放电" />
          </div>
          <div class="switch-line">
            <StrategyField
              v-model="d.cap"
              label="限制瞬时购电功率"
              unit="kW"
              :disabled="!d.instant"
            />
            <el-switch v-model="d.instant" aria-label="限制瞬时购电功率" />
          </div>
          <StrategyField label="窗口数据不完整时" model-value="暂停需量调度并告警" disabled />
        </template>
        <template v-else>
          <h3 class="strategy-section">并网限制</h3>
          <ModePicker
            label="并网限制"
            v-model="e.mode"
            :options="
              [
                { value: 'zero', label: '零上网' },
                { value: 'limited', label: '限额上网' },
              ] as const
            "
            @update:model-value="
              (v) => {
                if (v === 'zero') e.allowed = 0
              }
            "
          />
          <div class="field-pair">
            <StrategyField
              v-model="e.allowed"
              label="允许上网功率"
              unit="kW"
              :disabled="e.mode === 'zero'"
            />
            <StrategyField v-model="e.margin" label="购电裕量" unit="kW" />
            <StrategyField v-model="e.hysteresis" label="退出迟滞" unit="kW" />
            <StrategyField v-model="e.stable" label="恢复稳定时间" unit="s" />
            <StrategyField v-model="e.interval" label="控制周期" unit="s" />
            <StrategyField v-model="e.timeout" label="反馈超时" unit="s" />
          </div>
          <div class="hairline" />
          <h3 class="strategy-section">光储协同</h3>
          <div class="switch-line">
            <div>
              允许储能转为充电
              <p>放电降至零后仍有上网风险时，允许储能吸收余电。</p>
            </div>
            <el-switch v-model="e.charge" aria-label="允许储能转为充电" />
          </div>
          <div class="switch-line">
            <div>
              允许光伏限发
              <p>仅对已验收且支持功率回读的逆变器执行限发。</p>
            </div>
            <el-switch v-model="e.pv" aria-label="允许光伏限发" />
          </div>
        </template>
      </fieldset>
      <InfoBar
        class="mt-auto"
        :tone="section === 'demand' ? 'info' : 'warn'"
        :text="
          section === 'demand'
            ? '计费时区为 ' + data.zone + '，上网电量不抵扣购电量。'
            : 'PCC 电表失联时暂停依赖该表的新指令并告警，禁止用旧值解除限发。'
        "
      />
    </StrategyPanel>
    <div v-if="section === 'demand'" class="strategy-stack">
      <TrendPanel
        title="购电需量趋势"
        unit="kW"
        :zone="data.zone"
        :samples="data.trends.demand"
        bars
        :metrics="[
          { label: '本窗口预计需量', value: actual, color: 'accent' },
          { label: '目标需量', value: d.limit, color: 'warn' },
          { label: '预计剩余裕度', value: diff, color: diff != null && diff < 0 ? 'danger' : 'ok' },
        ]"
        :lines="[
          { key: 'target', constant: d.limit, label: '目标需量', color: 'warn' },
          { key: 'actual', label: '购电需量', color: 'brand' },
        ]"
      />
      <StrategyPanel title="本窗口电量预算" icon="clock-3">
        <template #actions>
          <span v-if="budget" class="text-accent">
            剩余 {{ budget.minutes }}:{{ budget.seconds }}
          </span>
        </template>
        <template v-if="budget">
          <div class="flex justify-between">
            窗口总预算
            <strong>{{ budget.total.toFixed(1) }} kWh</strong>
          </div>
          <div class="flex h-3 overflow-hidden rounded">
            <div
              v-for="b in budget.items"
              :key="b.label"
              :style="{
                width: (100 * b.value) / budget.total + '%',
                background: 'var(--c-' + b.color + ')',
              }"
            />
          </div>
          <div class="flex flex-wrap justify-between gap-2">
            <span
              v-for="b in budget.items"
              :key="b.label"
              class="flex items-center gap-2 text-muted"
            >
              <i class="dot" :style="{ color: 'var(--c-' + b.color + ')' }" />
              {{ b.label }} {{ b.value.toFixed(1) }} kWh
            </span>
          </div>
          <InfoBar
            :tone="budget.available < 0 ? 'warn' : 'info'"
            :text="
              budget.available < 0
                ? '预算不足，请核查本窗口购电量。'
                : '剩余可用电量已扣除通信延迟和能量裕量。'
            "
          />
        </template>
        <EmptyState v-else title="暂无该计费窗口的预算数据" />
      </StrategyPanel>
    </div>
    <div v-else class="strategy-stack">
      <TrendPanel
        title="并网点有功功率"
        unit="kW"
        :zone="data.zone"
        :samples="data.trends.export"
        :metrics="[
          { label: '并网点实测', value: actual, color: 'accent' },
          { label: '控制下限', value: limit, color: 'warn' },
          { label: '距控制下限', value: diff, color: diff != null && diff < 0 ? 'danger' : 'ok' },
        ]"
        :lines="[
          { key: 'target', label: '控制下限', constant: limit, color: 'warn' },
          { key: 'actual', label: '并网点实测', color: 'accent' },
        ]"
      />
      <StrategyPanel title="防逆流动作顺序" icon="list-ordered">
        <template #actions>
          <span class="text-muted text-small">控制下限 = 购电裕量 − 允许上网功率</span>
        </template>
        <div class="flex flex-col sm:flex-row gap-3 items-center py-3">
          <template v-for="([icon, title, desc], i) in steps" :key="title">
            <AppIcon v-if="i" name="chevron-right" class="text-subtle rotate-90 sm:rotate-0" />
            <div class="flex-1 text-center">
              <AppIcon
                :name="icon"
                :size="26"
                class="mx-auto mb-2"
                :class="icon === 'bell-ring' ? 'text-warn' : 'text-accent'"
              />
              <b>{{ title }}</b>
              <p class="mt-2 text-small text-muted">{{ desc }}</p>
            </div>
          </template>
        </div>
        <InfoBar
          :text="
            '并网点功率持续高于 ' +
            Number((limit + e.hysteresis).toFixed(3)) +
            ' kW 达 ' +
            e.stable +
            ' 秒后，逐步解除限制。'
          "
        />
      </StrategyPanel>
    </div>
  </div>
</template>

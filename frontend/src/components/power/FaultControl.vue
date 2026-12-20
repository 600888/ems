<script setup lang="ts">
import { computed } from 'vue'
import type { Peer, Loss, PowerReadings } from '@/types/power'
import type { Workspace } from '@/types/strategy'
import { peers, actions, options, fmt } from '@/domain/power'
import ModePicker from '@/components/strategy/ModePicker.vue'
import PowerForm from './PowerForm.vue'
import EventHistory from './EventHistory.vue'
import Field from '@/components/strategy/StrategyField.vue'
import StrategyPanel from '@/components/strategy/StrategyPanel.vue'
import InfoBar from '@/components/common/InfoBar.vue'

const props = defineProps<{
  data: Workspace
  readings: PowerReadings
  editable: boolean
  peer: Peer
}>()

defineEmits<{ select: [peer: Peer] }>()
const model = defineModel<Loss>({ required: true })

const rows = computed(() =>
  peers.map((p) => ({
    ...p,
    signal: props.readings.peers[p.value],
    rule: props.data.settings[p.value],
  })),
)
</script>
<template>
  <div class="strategy-columns">
    <PowerForm title="通信异常策略设置" :editable="editable" v-model="model.enabled">
      <template #selector>
        <h3 class="strategy-section">监测对象</h3>
        <ModePicker
          label="监测对象"
          :options="peers"
          :model-value="peer"
          @update:model-value="$emit('select', $event)"
        />
      </template>
      <template v-if="peer !== 'lcLoss'">
        <div class="hairline" />
        <h3 class="strategy-section">触发条件</h3>
        <div class="grid gap-3 sm:grid-cols-3">
          <Field v-model="model.timeout" label="单次通信超时" unit="ms" />
          <Field v-model="model.window" label="异常计数窗口" unit="s" />
          <Field v-model="model.count" label="窗口内异常次数" unit="次" />
        </div>
        <InfoBar
          :text="
            '连续中断超过 ' +
            fmt(model.window) +
            ' 秒，或 ' +
            fmt(model.window) +
            ' 秒内超时 ' +
            fmt(model.count) +
            ' 次，满足任一条件即触发。'
          "
        />
      </template>
      <div class="hairline" />
      <h3 class="strategy-section">处置动作</h3>
      <div class="field-pair">
        <Field
          v-model="model.action"
          label="异常响应方式"
          :options="
            options(actions).filter((item) => !readings.capabilities || item.value !== 'stop')
          "
          :disabled="peer === 'lcLoss'"
        />
        <Field
          v-if="model.action === 'zero'"
          v-model="model.ramp"
          label="降至零功率用时"
          unit="s"
        />
      </div>
      <template #hint>
        <InfoBar text="右侧显示各通信对象已保存的规则。切换对象前请先保存修改。" />
      </template>
    </PowerForm>
    <div class="strategy-stack">
      <StrategyPanel title="通信状态与处置规则" icon="network" flush>
        <div class="overflow-x-auto">
          <table class="strategy-table">
            <thead>
              <tr>
                <th
                  v-for="h in [
                    '通信对象',
                    '通信状态',
                    '当前延时',
                    '窗口内超时',
                    '处置方式',
                    '功能投退',
                  ]"
                  :key="h"
                >
                  {{ h }}
                </th>
              </tr>
            </thead>
            <tbody>
              <tr
                v-for="{ value, label, rule, signal } in rows"
                :key="value"
                :class="{ current: value === peer }"
              >
                <td>
                  <button
                    type="button"
                    class="hover:text-accent"
                    @click="peer !== value && $emit('select', value)"
                  >
                    {{ label }}
                  </button>
                </td>
                <td :class="!signal ? 'text-muted' : signal.online ? 'text-ok' : 'text-danger'">
                  {{ !signal ? '—' : signal.online ? '正常' : '中断' }}
                </td>
                <td>{{ signal?.delay == null ? '—' : signal.delay + ' ms' }}</td>
                <td>
                  {{
                    signal?.count == null || !rule ? '—' : signal.count + ' / ' + rule.count + ' 次'
                  }}
                </td>
                <td>{{ rule ? actions[rule.action] : '—' }}</td>
                <td>{{ !rule ? '—' : rule.enabled ? '投入' : '退出' }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </StrategyPanel>
      <EventHistory
        kind="fault"
        :time="data.time"
        :zone="data.zone"
        :events="readings.events.fault"
      />
    </div>
  </div>
</template>

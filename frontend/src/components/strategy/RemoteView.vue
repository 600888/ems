<script setup lang="ts">
import { computed } from 'vue'
import type { Settings, Workspace, RecordList } from '@/types/strategy'
import { canTakeOver, tabInfo } from '@/domain/strategy'
import InfoBar from '@/components/common/InfoBar.vue'
import StatusTag from '@/components/common/StatusTag.vue'
import StrategyPanel from './StrategyPanel.vue'
import StrategyField from './StrategyField.vue'
import ModePicker from './ModePicker.vue'
import RecordTable from './RecordTable.vue'
const props = defineProps<{ data: Workspace; section: 'vpp' | 'dispatch'; editable: boolean }>()
const form = defineModel<Settings>({ required: true })
const v = computed(() => form.value.vpp),
  d = computed(() => form.value.dispatch)
const active = computed(() => props.data.control === props.section)
const platforms = computed<RecordList>(() => ({
  headers: ['平台名称', '通道', '通信状态', '授权状态', '控制权', '最近心跳'],
  rows: props.data.platforms.map((p) => [
    p.label,
    p.protocol,
    p.online ? '在线' : '离线',
    { control: '有效', read: '只读', expired: '已过期' }[p.access],
    active.value && props.data.settings.vpp.platform === p.value
      ? '已接管'
      : canTakeOver(props.data, 'vpp', p.value)
        ? '未接管'
        : '不可接管',
    p.lastHeartbeat,
  ]),
}))
</script>
<template>
  <div class="strategy-columns">
    <StrategyPanel :title="tabInfo[section][0] + '设置'" :icon="tabInfo[section][1]">
      <template #actions
        ><StatusTag :label="active ? '已获控制权' : '未接管'" :tone="active ? 'ok' : 'mute'"
      /></template>
      <fieldset class="strategy-fields" :disabled="!editable" :inert="!editable">
        <template v-if="section === 'vpp'">
          <h3 class="strategy-section">平台接入</h3>
          <StrategyField v-model="v.platform" label="已接入平台" :options="data.platforms" />
          <div class="field-pair">
            <StrategyField
              :model-value="data.domains.find((x) => x.value === data.domain)?.label ?? data.domain"
              label="授权范围"
              disabled
            />
            <StrategyField
              v-model="v.target"
              label="指令类型"
              :options="['储能有功功率', '并网点有功功率']"
            />
            <StrategyField v-model="v.from" label="授权起始日期" type="date" /><StrategyField
              v-model="v.to"
              label="授权结束日期"
              type="date"
            />
          </div>
          <div class="hairline" />
          <h3 class="strategy-section">异常处理</h3>
          <div class="field-pair">
            <StrategyField v-model="v.validSeconds" label="指令有效期" unit="s" /><StrategyField
              v-model="v.heartbeat"
              label="心跳超时"
              unit="s"
            />
          </div>
          <StrategyField model-value="暂停平台指令并告警" label="失联处理" disabled />
        </template>
        <template v-else>
          <h3 class="strategy-section">调度来源</h3>
          <StrategyField v-model="d.channel" label="调度通道" :options="data.channels.dispatch" />
          <ModePicker
            v-model="d.format"
            label="指令形式"
            :options="
              [
                { value: 'instant', label: '实时功率' },
                { value: 'schedule', label: '远程计划曲线' },
              ] as const
            "
          />
          <StrategyField
            v-model="d.target"
            label="控制目标"
            :options="['并网点有功功率', '储能净功率']"
          />
          <StrategyField
            v-if="d.format === 'schedule'"
            v-model="d.interpolation"
            label="插值方式"
            :options="['阶梯', '线性']"
          />
          <div class="hairline" />
          <h3 class="strategy-section">有效性检查</h3>
          <div class="field-pair">
            <StrategyField :model-value="data.zone" label="时区" disabled /><StrategyField
              v-model="d.heartbeat"
              label="心跳超时"
              unit="s"
            />
          </div>
          <StrategyField model-value="暂停跟踪并告警" label="指令缺失或过期时" disabled />
        </template>
      </fieldset>
      <InfoBar class="mt-auto" text="通道连接不授予控制权，接管需单独确认。" />
    </StrategyPanel>
    <div class="strategy-stack">
      <RecordTable
        v-if="section === 'vpp'"
        class="flex-1"
        title="平台接入状态"
        icon="network"
        :data="platforms"
      >
        <template #details
          ><div class="p-6 space-y-4">
            <h3 class="strategy-section">接管检查</h3>
            <InfoBar
              :tone="canTakeOver(data, 'vpp', v.platform) ? 'ok' : 'warn'"
              :text="
                canTakeOver(data, 'vpp', v.platform)
                  ? '平台在线，控制授权有效，已通过接管检查。'
                  : '暂不可接管，请核实通信状态、授权、目标点绑定和待确认指令。'
              "
            /></div
        ></template>
      </RecordTable>
      <RecordTable
        v-else-if="d.format === 'schedule'"
        title="远程调度计划"
        icon="clock-3"
        :data="data.records.schedule"
      />
      <RecordTable
        class="flex-1"
        :title="section === 'vpp' ? '平台指令记录' : '调度接收记录'"
        :data="data.records[section]"
      />
    </div>
  </div>
</template>

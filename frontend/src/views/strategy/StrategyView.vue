<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import { useStrategy } from '@/composables/useStrategy'
import {
  controlName,
  tabInfo,
  modes,
  sources,
  protections,
  modeOf,
  scheduleApplies,
} from '@/domain/strategy'
import type { Change, Source, Mode } from '@/types/strategy'
import ActionBtn from '@/components/common/ActionBtn.vue'
import StatusTag from '@/components/common/StatusTag.vue'
import EmptyState from '@/components/common/EmptyState.vue'
import AppIcon from '@/components/common/AppIcon.vue'
import ModePicker from '@/components/strategy/ModePicker.vue'
import RegulationView from '@/components/strategy/RegulationView.vue'
import RemoteView from '@/components/strategy/RemoteView.vue'
import ProtectionView from '@/components/strategy/ProtectionView.vue'
import ManualView from '@/components/strategy/ManualView.vue'
import ScheduleView from '@/components/strategy/ScheduleView.vue'
import ControlDialog from '@/components/strategy/ControlDialog.vue'
import './strategy.css'

const {
  nav,
  demo,
  workspace: data,
  form,
  loading,
  saving,
  error,
  blocked,
  dirty,
  control,
  writable,
  issue,
  reset,
  load,
  navigate,
  save,
  submit,
} = useStrategy()
const dev = import.meta.env.DEV
const dialog = ref<Source>()
const selected = computed(() =>
  nav.value.tab === 'demand' || nav.value.tab === 'export'
    ? sources[nav.value.mode][0]
    : nav.value.tab,
)
const help = {
  plan: '计划值受设备能力、SOC、需量控制和防逆流约束。',
  manual: '提交新目标需确认控制范围、有效时长和功率。',
  agc: '仅保存 AGC 调节参数，不影响 AVC 无功设置。',
  avc: '仅保存 AVC 调节参数，不影响 AGC 有功设置。',
  vpp: '保存平台参数不会转移控制权。',
  dispatch: '远程调度生效后，本地计划不参与控制。',
  demand: '按站点时区对齐固定窗口，上网电量不抵扣购电量。',
  export: '并网点购电为正，上网为负。EMS 调节不能替代现场保护。',
}
function mode(value: Mode) {
  if (value !== nav.value.mode) navigate({ mode: value, tab: sources[value][0] })
}
function selectDomain(event: Event) {
  const select = event.target as HTMLSelectElement
  const domain = select.value
  // 等待路由守卫确认，保留与当前数据相匹配的调度域。
  select.value = data.value!.domain
  navigate({ domain })
}
async function confirm(change: Change) {
  if (await submit(change)) {
    dialog.value = undefined
    if (change.kind === 'control') navigate({ mode: modeOf(change.source), tab: change.source })
  }
  if (blocked.value) dialog.value = undefined
}
watch([nav, data], () => {
  dialog.value = undefined
})
</script>
<template>
  <div class="strategy-page">
    <header>
      <div class="flex flex-wrap items-center gap-x-4 gap-y-2 min-h-14">
        <h1 class="text-title font-semibold sm:border-r border-line sm:pr-5">策略配置</h1>
        <ModePicker
          label="浏览模式"
          class="w-full sm:w-[268px]"
          :disabled="saving"
          :options="modes"
          :model-value="nav.mode"
          @update:model-value="mode"
        />
        <StatusTag v-if="demo" tone="warn" label="开发演示 · 不下发设备" />
        <span
          v-else-if="data?.status"
          class="text-small text-muted max-w-md break-words"
          role="status"
        >
          {{ data.status }}
        </span>
        <div class="flex flex-wrap items-center gap-3 xl:ml-auto">
          <span class="text-muted">当前控制</span>
          <span
            class="flex items-center gap-2 font-semibold"
            :class="data?.control ? 'text-ok' : 'text-muted'"
            ><i class="dot" />{{ data ? controlName(data.control) : '—' }}</span
          >
          <ActionBtn
            size="sm"
            icon="arrow-left-right"
            class="text-accent! bg-sel!"
            :disabled="
              !control ||
              saving ||
              blocked ||
              dirty ||
              !Object.values(data?.ready ?? {}).some(Boolean)
            "
            :disabled-reason="dirty ? '先保存或撤销修改' : '控制权限或服务不可用'"
            @click="dialog = selected"
            >切换控制权</ActionBtn
          >
          <template v-if="data">
            <label class="flex items-center gap-2 text-muted"
              ><AppIcon name="network" />调度域
              <select
                class="bg-panel text-ink rounded border border-line p-2 max-w-52"
                :value="data.domain"
                :disabled="saving"
                @change="selectDomain"
              >
                <option v-for="d in data.domains" :key="d.value" :value="d.value">
                  {{ d.label }}
                </option>
              </select></label
            >
            <ActionBtn
              variant="ghost"
              size="sm"
              icon="refresh-cw"
              aria-label="刷新策略数据"
              :disabled="dirty || saving"
              @click="load"
            />
          </template>
        </div>
      </div>
      <nav class="strategy-tabs" aria-label="策略分类">
        <div
          v-for="(group, i) in [sources[nav.mode], protections]"
          :key="i"
          class="flex flex-wrap items-center gap-x-3 sm:gap-x-7"
        >
          <span v-if="i" class="text-muted text-small">全局保护</span>
          <button
            v-for="key in group"
            :key="key"
            type="button"
            :aria-label="tabInfo[key][0]"
            :disabled="saving"
            :aria-current="nav.tab === key ? 'page' : undefined"
            @click="navigate({ tab: key })"
          >
            <AppIcon :name="tabInfo[key][1]" :size="17" />{{ tabInfo[key][0] }}
            <i
              v-if="data && (key === 'demand' || key === 'export')"
              class="dot"
              :class="data.settings[key].enabled ? 'text-ok' : 'text-subtle'"
              :title="data.settings[key].enabled ? '已启用' : '已停用'"
            />
          </button>
        </div>
      </nav>
    </header>
    <el-skeleton v-if="loading" :rows="10" animated />
    <EmptyState
      v-else-if="!data || !form"
      title="策略数据不可用"
      :desc="error"
      icon="cloud-off"
      tone="warn"
      :min-height="340"
    >
      <div class="flex gap-2">
        <ActionBtn icon="refresh-cw" @click="load">重新加载</ActionBtn
        ><ActionBtn v-if="dev && !demo" variant="primary" @click="navigate({ demo: '1' })"
          >打开开发演示</ActionBtn
        >
      </div>
    </EmptyState>
    <template v-else>
      <ScheduleView
        v-if="nav.tab === 'plan'"
        v-model="form.plan"
        :editable="writable"
        :active="
          data.control === 'plan' && !dirty && scheduleApplies(form.plan, data.time, data.zone)
        "
        :time="data.time"
        :zone="data.zone"
      />
      <ManualView
        v-else-if="nav.tab === 'manual'"
        v-model="form.manual"
        :data="data"
        :editable="writable"
      />
      <RegulationView
        v-else-if="nav.tab === 'grid'"
        v-model="form[nav.grid]"
        :data="data"
        :kind="nav.grid"
        :editable="writable"
        @select="(v) => navigate({ grid: v })"
      />
      <RemoteView
        v-else-if="nav.tab === 'dispatch' || nav.tab === 'vpp'"
        :key="nav.tab"
        v-model="form"
        :section="nav.tab"
        :data="data"
        :editable="writable"
      />
      <ProtectionView
        v-else
        :key="nav.tab"
        v-model="form"
        :section="nav.tab"
        :data="data"
        :editable="writable"
      />
      <footer class="panel flex flex-wrap items-center gap-3 min-h-[60px] px-4 py-2.5">
        <AppIcon :name="error || issue ? 'triangle-alert' : 'info'" class="text-accent" />
        <span class="mr-auto" :class="error || issue ? 'text-warn' : 'text-muted'" role="status">{{
          error || issue || help[nav.section]
        }}</span>
        <ActionBtn v-if="blocked" @click="load">重新读取</ActionBtn>
        <template v-else-if="!writable && !saving"><StatusTag tone="mute" label="只读" /></template>
        <template v-else-if="nav.tab === 'manual'">
          <ActionBtn v-if="dirty" @click="reset">撤销修改</ActionBtn>
          <ActionBtn v-if="data.control === 'manual'" :disabled="dirty" @click="dialog = 'plan'"
            >退出手动模式</ActionBtn
          >
          <ActionBtn
            variant="primary"
            icon="send"
            :disabled="!!issue || !data.ready.manual"
            @click="dialog = 'manual'"
            >提交手动设定</ActionBtn
          >
        </template>
        <template v-else>
          <span class="text-small text-muted">{{
            demo ? '仅在本次演示中保存' : '保存后立即生效'
          }}</span>
          <ActionBtn icon="rotate-ccw" :disabled="!dirty || saving" @click="reset"
            >撤销修改</ActionBtn
          >
          <ActionBtn
            variant="primary"
            icon="save"
            :loading="saving"
            :disabled="!dirty || !!issue"
            @click="save"
            >保存配置</ActionBtn
          >
        </template>
      </footer>
      <ControlDialog
        v-if="dialog"
        :initial="dialog"
        :manual="form.manual"
        :manual-only="dirty"
        :data="data"
        :busy="saving"
        :demo="demo"
        @confirm="confirm"
        @close="dialog = undefined"
      />
    </template>
  </div>
</template>

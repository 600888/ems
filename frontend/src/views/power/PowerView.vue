<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import { useStrategy } from '@/composables/useStrategy'
import { controlName } from '@/domain/strategy'
import { powerKeys, powerTabs, powerHelp } from '@/domain/power'
import ActionBtn from '@/components/common/ActionBtn.vue'
import AppIcon from '@/components/common/AppIcon.vue'
import StatusTag from '@/components/common/StatusTag.vue'
import EmptyState from '@/components/common/EmptyState.vue'
import ProtectionView from '@/components/power/ProtectionView.vue'
import LimitControl from '@/components/power/LimitControl.vue'
import OverloadControl from '@/components/power/OverloadControl.vue'
import BackupControl from '@/components/power/BackupControl.vue'
import SocControl from '@/components/power/SocControl.vue'
import EmergencyControl from '@/components/power/EmergencyControl.vue'
import EmergencyDialog from '@/components/power/EmergencyDialog.vue'
import FaultControl from '@/components/power/FaultControl.vue'
import '@/styles/strategy.css'
import '@/styles/power.css'

const {
  power: nav,
  demo,
  workspace: data,
  form,
  loading,
  saving,
  error,
  blocked,
  dirty,
  writable,
  issue,
  reset,
  load,
  navigate,
  save,
} = useStrategy()

const dev = import.meta.env.DEV
const confirming = ref(false)
const readings = computed(() => data.value?.power)
const isProtection = computed(() => nav.value.tab === 'demand' || nav.value.tab === 'export')
const available = computed(
  () => isProtection.value || !!(readings.value && form.value?.[nav.value.section]),
)

function switchDomain(e: Event) {
  const el = e.target as HTMLSelectElement
  const domain = el.value
  el.value = data.value!.domain
  navigate({ domain })
}

async function persist(reason?: string) {
  if ((await save(reason)) || blocked.value) confirming.value = false
}

watch([nav, data], () => {
  confirming.value = false
})
</script>
<template>
  <div class="strategy-page power-page">
    <header>
      <div class="flex flex-wrap items-center gap-3 min-h-14">
        <h1 class="text-title font-semibold sm:border-r border-line sm:pr-5">功率控制</h1>
        <span v-if="readings?.gridConnected != null" class="text-ok flex items-center gap-2">
          <i class="dot" />
          {{ readings.gridConnected ? '并网运行' : '离网运行' }}
        </span>
        <StatusTag v-if="demo" tone="warn" label="开发演示 · 不下发设备" />
        <ActionBtn
          v-else-if="dev && data && available && !readings"
          size="sm"
          variant="ghost"
          @click="navigate({ demo: '1' })"
        >
          打开开发演示
        </ActionBtn>
        <span v-if="!demo && data?.status" class="text-muted text-small">{{ data.status }}</span>
        <div v-if="data" class="flex flex-wrap items-center gap-3 xl:ml-auto">
          <span class="text-muted">{{ data.station }}</span>
          <span class="text-muted sm:pl-4 sm:border-l border-line">当前控制</span>
          <b>{{ controlName(data.control) }}</b>
          <label class="flex items-center gap-2 text-muted sm:pl-4 sm:border-l border-line">
            <AppIcon name="network" />
            调度域
            <select
              class="power-select"
              :value="data.domain"
              :disabled="saving"
              @change="switchDomain"
            >
              <option v-for="d in data.domains" :key="d.value" :value="d.value">
                {{ d.label }}
              </option>
            </select>
          </label>
          <ActionBtn
            variant="ghost"
            icon="refresh-cw"
            aria-label="刷新功率控制"
            :disabled="dirty || saving"
            @click="load"
          />
        </div>
      </div>
      <nav class="strategy-tabs" aria-label="功率控制分类">
        <div class="flex flex-wrap gap-x-3 sm:gap-x-7">
          <button
            v-for="key in powerKeys"
            :key="key"
            type="button"
            :disabled="saving"
            :aria-current="key === nav.tab ? 'page' : undefined"
            @click="key !== nav.tab && navigate({ tab: key, part: undefined })"
          >
            <AppIcon :name="powerTabs[key][1]" :size="17" />
            {{ powerTabs[key][0] }}
          </button>
        </div>
      </nav>
    </header>
    <el-skeleton v-if="loading" :rows="10" animated />
    <EmptyState
      v-else-if="!data || !form || !available"
      class="flex-1"
      icon="cloud-off"
      tone="warn"
      :title="data ? powerTabs[nav.tab][0] + '尚未接入' : '功率控制数据不可用'"
      :desc="error || '当前调度域未提供此项配置与运行数据，可切换至需量控制或防逆流。'"
    >
      <div class="flex flex-wrap gap-2">
        <ActionBtn icon="refresh-cw" @click="load">重新加载</ActionBtn>
        <ActionBtn v-if="dev && !demo" variant="primary" @click="navigate({ demo: '1' })">
          打开开发演示
        </ActionBtn>
      </div>
    </EmptyState>
    <template v-else>
      <ProtectionView
        v-if="nav.tab === 'demand' || nav.tab === 'export'"
        :key="nav.tab"
        v-model="form"
        :data="data"
        :section="nav.tab"
        :editable="writable"
      />
      <template v-else-if="readings">
        <LimitControl
          v-if="nav.tab === 'limits' && form.limits && data.settings.limits"
          v-model="form.limits"
          :data="data"
          :readings="readings"
          :saved="data.settings.limits"
          :editable="writable"
        />
        <OverloadControl
          v-else-if="nav.tab === 'overload' && form.overload && data.settings.overload"
          v-model="form.overload"
          :saved="data.settings.overload"
          :readings="readings"
          :zone="data.zone"
          :editable="writable"
        />
        <BackupControl
          v-else-if="nav.tab === 'backup' && form.backup && data.settings.backup"
          v-model="form.backup"
          :saved="data.settings.backup"
          :readings="readings"
          :zone="data.zone"
          :editable="writable"
        />
        <SocControl
          v-else-if="nav.tab === 'soc' && form[nav.mode] && data.settings[nav.mode]"
          v-model="form[nav.mode]!"
          :mode="nav.mode"
          :readings="readings"
          :saved="data.settings[nav.mode]!"
          :editable="writable"
          :issue="issue"
          @select="(part) => navigate({ part })"
        />
        <EmergencyControl
          v-else-if="nav.tab === 'di' && form.di && data.settings.di"
          v-model="form.di"
          :saved="data.settings.di"
          :readings="readings"
          :data="data"
          :editable="writable"
        />
        <FaultControl
          v-else-if="nav.tab === 'fault' && form[nav.peer]"
          v-model="form[nav.peer]!"
          :peer="nav.peer"
          :data="data"
          :readings="readings"
          :editable="writable"
          @select="(part) => navigate({ part })"
        />
      </template>
      <footer class="panel flex flex-wrap items-center gap-3 min-h-[60px] px-4 py-2.5">
        <AppIcon
          :name="error || issue ? 'triangle-alert' : 'info'"
          :class="error || issue ? 'text-warn' : 'text-accent'"
        />
        <span role="status" class="mr-auto" :class="error || issue ? 'text-warn' : 'text-muted'">
          {{ error || issue || powerHelp[nav.tab] }}
        </span>
        <ActionBtn v-if="blocked" @click="load">重新读取</ActionBtn>
        <StatusTag v-else-if="!writable && !saving" tone="mute" label="只读" />
        <template v-else>
          <span class="text-small text-muted">
            {{
              demo
                ? '仅在本次演示中保存'
                : nav.section === 'socIsland' && readings?.capabilities
                  ? '仅保存离网参数'
                  : '保存后立即生效'
            }}
          </span>
          <ActionBtn icon="rotate-ccw" :disabled="!dirty || saving" @click="reset">
            撤销修改
          </ActionBtn>
          <ActionBtn
            variant="primary"
            icon="save"
            :loading="saving"
            :disabled="!dirty || !!issue"
            @click="nav.tab === 'di' ? (confirming = true) : persist()"
          >
            保存配置
          </ActionBtn>
        </template>
      </footer>
      <EmergencyDialog
        v-if="confirming && form.di && data.settings.di && readings"
        :data="data"
        :readings="readings"
        :saved="data.settings.di"
        :next="form.di"
        :busy="saving"
        :demo="demo"
        @confirm="persist"
        @close="confirming = false"
      />
    </template>
  </div>
</template>

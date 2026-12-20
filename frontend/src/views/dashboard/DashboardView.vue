<script setup lang="ts">
import { computed, onBeforeUnmount, ref } from 'vue'
import { ElMessage } from 'element-plus'
import {
  ArrowDownLeft,
  ArrowUpRight,
  Battery,
  BatteryCharging,
  BellRing,
  ChartColumn,
  ChartSpline,
  ChevronRight,
  Factory,
  Maximize,
  Minimize,
  Pause,
  Play,
  RefreshCw,
  Settings2,
  Sun,
  Sunset,
  Workflow,
} from '@lucide/vue'
import ActionBtn from '@/components/common/ActionBtn.vue'
import LineChart from '@/components/charts/LineChart.vue'
import { alarmLevels, alarmTime } from '@/domain/alarm'
import { branches, legend, flowState, formatValue } from '@/domain/dashboard'
import EnergyFlow from './EnergyFlow.vue'
import PointSettings from './PointSettings.vue'
import { useDashboard } from '@/composables/useDashboard'
import type { Mode } from '@/mocks/dashboard'

const mode = ref<Mode>('live')
const hours = ref(12)
const editing = ref(false)
const motion = window.matchMedia('(prefers-reduced-motion: reduce)')
const paused = ref(motion.matches)

function syncMotion() {
  paused.value = motion.matches
}

motion.addEventListener('change', syncMotion)
onBeforeUnmount(() => motion.removeEventListener('change', syncMotion))

const {
  readings,
  updated,
  status,
  station,
  control,
  bindings,
  liveMetrics,
  devices,
  retry,
  save,
  series,
  end,
  canAlarm,
  alarmCount,
  alarmRows,
  alarmStatus,
  historyStatus,
} = useDashboard(mode, hours)

const demo = computed(() => mode.value !== 'live')

const energy = [
  ['generation', '光伏发电', Sun, 'pv'],
  ['charge', '储能充电', BatteryCharging, 'storage'],
  ['purchase', '电网购电', ArrowDownLeft, 'grid'],
  ['consumption', '负载用电', Factory, 'load'],
  ['discharge', '储能放电', Battery, 'storage'],
  ['feed', '余电上网', ArrowUpRight, 'grid'],
] as const

const chargeState = computed(() => flowState('storage', readings.value.storage).state)

const ticks = computed(() => {
  const values = series.value.flatMap((s) => s.values.map((v) => v ?? 0))
  const min = Math.min(0, ...values),
    max = Math.max(0, ...values)
  const target = (max - min) / 8 || 1
  const scale = 10 ** Math.floor(Math.log10(target))
  const step = ([1, 2, 2.5, 5, 10].find((v) => v * scale >= target) ?? 10) * scale
  const top = Math.ceil(max / step),
    bottom = Math.floor(min / step)
  return top === bottom
    ? [1, 0.5, 0]
    : Array.from({ length: top - bottom + 1 }, (_, i) => Number(((top - i) * step).toPrecision(5)))
})

const clock = (time: number) => alarmTime(time, true)

const axis = (time: number) => clock(time).slice(0, 5)

const page = ref<HTMLElement>()
const full = ref(false)

function sync() {
  full.value = document.fullscreenElement === page.value
}

document.addEventListener('fullscreenchange', sync)
onBeforeUnmount(() => document.removeEventListener('fullscreenchange', sync))

async function toggleFull() {
  try {
    if (full.value) await document.exitFullscreen()
    else await page.value?.requestFullscreen()
  } catch {
    ElMessage.warning('浏览器未允许全屏显示')
  }
}
</script>
<template>
  <div ref="page" class="dashboard">
    <header class="overview-bar">
      <h1>运行概览</h1>
      <span class="station truncate">
        {{ demo ? '华东示范储能站' : (station?.name ?? '站端') }}
      </span>
      <router-link class="strategy" to="/monitor/strategy">
        <span class="text-muted">控制模式</span>
        {{ control || '查看策略' }}
        <ChevronRight :size="16" />
      </router-link>
      <div class="tools">
        <span v-if="demo" class="weather">
          <component :is="mode === 'noon' ? Sun : Sunset" class="text-warn" :size="20" />
          晴 {{ mode === 'noon' ? 26 : 23 }} °C
        </span>
        <span
          class="source"
          :class="!demo && status === '实时更新' ? 'text-ok' : 'text-warn'"
          role="status"
        >
          <RefreshCw v-if="!demo" :size="15" />
          {{ status }}
          <time v-if="updated">{{ clock(updated) }}</time>
        </span>
        <button v-if="!demo && !station" class="text-accent" @click="retry++">重试</button>
        <ActionBtn v-if="!demo && station" size="sm" @click="editing = true">
          <Settings2 :size="15" />
          测点设置
        </ActionBtn>
        <select v-model="mode" aria-label="数据模式">
          <option value="live">实时监视</option>
          <option value="noon">午间演示</option>
          <option value="evening">傍晚演示</option>
        </select>
        <ActionBtn size="sm" @click="toggleFull">
          <component :is="full ? Minimize : Maximize" :size="15" />
          {{ full ? '退出全屏' : '全屏' }}
        </ActionBtn>
      </div>
    </header>
    <div class="overview-grid">
      <section class="energy-map">
        <header>
          <h2>
            <Workflow />
            {{ demo ? '能量流向演示' : '实时能量流向' }}
          </h2>
          <button
            type="button"
            class="mr-auto inline-flex items-center gap-1 rounded p-1 text-small text-muted hover:bg-raised hover:text-ink"
            :aria-label="paused ? '播放流向动画' : '暂停流向动画'"
            :title="paused ? '播放流向动画' : '暂停流向动画'"
            @click="paused = !paused"
          >
            <component :is="paused ? Play : Pause" :size="16" />
            <span v-if="paused" class="hidden sm:inline">播放</span>
          </button>
          <router-link to="/monitor/wiring">
            查看主接线图
            <ChevronRight />
          </router-link>
        </header>
        <EnergyFlow :readings="readings" :paused="paused" />
      </section>
      <section class="battery-state">
        <header>
          <h2>
            <BatteryCharging />
            储能状态
          </h2>
          <router-link to="/monitor/overview">
            设备监视
            <ChevronRight />
          </router-link>
        </header>
        <div class="battery-body">
          <div class="soc" :style="{ '--soc': (readings.soc ?? 0) + '%' }">
            <strong>{{ formatValue(readings.soc, 1) }}%</strong>
            <span>SOC</span>
          </div>
          <dl>
            <div>
              <dt>运行状态</dt>
              <dd :class="{ 'text-ok': readings.storage != null }">
                {{ chargeState }}{{ ['充电', '放电'].includes(chargeState) ? '中' : '' }}
              </dd>
            </div>
            <div>
              <dt>电池健康度</dt>
              <dd>{{ formatValue(readings.soh, 1) }}%</dd>
            </div>
            <div>
              <dt>可充电量</dt>
              <dd>{{ formatValue(readings.availableCharge) }} MWh</dd>
            </div>
            <div>
              <dt>可放电量</dt>
              <dd>{{ formatValue(readings.availableDischarge) }} MWh</dd>
            </div>
          </dl>
        </div>
      </section>
      <section class="daily">
        <header>
          <h2>
            <ChartColumn />
            今日电量
          </h2>
          <span class="text-muted">MWh</span>
        </header>
        <dl>
          <div v-for="[key, title, icon, tone] in energy" :key="key">
            <dt>
              <component :is="icon" :size="17" :style="{ color: 'var(--' + tone + ')' }" />
              {{ title }}
            </dt>
            <dd>{{ formatValue(readings[key]) }}</dd>
          </div>
        </dl>
      </section>
      <section class="trend">
        <header>
          <h2>
            <ChartSpline />
            功率趋势
            <small>MW</small>
          </h2>
          <div class="legend">
            <span v-for="k in branches" :key="k">
              <i :style="{ background: 'var(--' + k + ')' }" />
              {{ legend[k] }}
            </span>
          </div>
          <select v-model.number="hours" aria-label="功率趋势时间范围">
            <option v-for="h in [1, 6, 12, 24]" :key="h" :value="h">近 {{ h }} 小时</option>
          </select>
        </header>
        <div v-if="historyStatus" class="empty">{{ historyStatus }}</div>
        <LineChart
          v-else
          :series="series"
          :y-ticks="ticks"
          :time-range="[end - hours * 3600000, end]"
          :sample-interval-ms="300000"
          :format-axis-time="axis"
          :format-hover-time="clock"
        />
      </section>
      <section class="alerts">
        <header>
          <h2>
            <BellRing />
            活动告警
            <small v-if="alarmCount != null">{{ alarmCount }}</small>
          </h2>
          <router-link v-if="canAlarm" to="/alarms">
            告警中心
            <ChevronRight />
          </router-link>
        </header>
        <div v-if="alarmStatus" class="empty">{{ alarmStatus }}</div>
        <ul v-else>
          <li v-for="item in alarmRows.slice(0, 3)" :key="item.alarm_id">
            <span :class="item.severity">{{ alarmLevels[item.severity].label }}</span>
            <div class="min-w-0">
              <b class="block truncate" :title="item.name">{{ item.name }}</b>
              <p class="truncate text-muted" :title="item.device_name">{{ item.device_name }}</p>
            </div>
            <time>{{ clock(item.occurred_at_ms) }}</time>
          </li>
        </ul>
      </section>
    </div>
    <PointSettings
      v-if="editing && station"
      :devices="devices"
      :bindings="bindings"
      :live-metrics="liveMetrics"
      :save="save"
      @close="editing = false"
    />
  </div>
</template>
<style scoped src="@/styles/dashboard.css"></style>

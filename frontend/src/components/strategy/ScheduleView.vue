<script setup lang="ts">
import { computed, ref } from 'vue'
import { ElMessage, ElMessageBox } from 'element-plus'
import type { Schedule, Period } from '@/types/strategy'
import {
  clock,
  minute,
  parsePeriods,
  periodError,
  planSegments,
  signed,
  stationClock,
} from '@/domain/strategy'
import StrategyPanel from './StrategyPanel.vue'
import StrategyField from './StrategyField.vue'
import ModePicker from './ModePicker.vue'
import ActionBtn from '@/components/common/ActionBtn.vue'
import InfoBar from '@/components/common/InfoBar.vue'

const plan = defineModel<Schedule>({ required: true })
const props = defineProps<{ editable: boolean; time: number; zone: string; active: boolean }>()
const ess = computed(() => plan.value.target === 'ess')
const segments = computed(() => planSegments(plan.value))
const peak = computed(() =>
  Math.max(100, ...segments.value.map((s) => Math.ceil(Math.abs(s.power) / 100) * 100)),
)
const hours = computed(() => segments.value.reduce((n, s) => n + s.end - s.start, 0) / 60)

const total = (key: 'positive' | 'negative') =>
  segments.value
    .reduce((n, s) => n + s[key], 0)
    .toLocaleString('zh-CN', { maximumFractionDigits: 2 })

const current = computed(() => minute(stationClock(props.time, props.zone).slice(0, 5)))

const direction = (v: number) =>
  !v ? '待机' : v > 0 ? (ess.value ? '放电' : '购电') : ess.value ? '充电' : '上网'

const tone = (v: number) =>
  v === 0 ? 'var(--c-muted)' : v > 0 ? 'var(--c-ok)' : 'var(--power-negative)'

const editor = ref<{
  index: number
  start: string
  end: string
  direction: string
  power: number
}>()

const candidate = computed<Period>(() => {
  const e = editor.value!
  return {
    start: minute(e.start),
    end: minute(e.end),
    power: e.direction === '0' ? 0 : e.power * Number(e.direction),
  }
})

const other = computed(() => plan.value.periods.filter((_, i) => i !== editor.value?.index))

const conflict = computed(
  () =>
    editor.value &&
    other.value.find((s) => s.start < candidate.value.end && s.end > candidate.value.start),
)

const issue = computed(() =>
  editor.value
    ? editor.value.direction !== '0' && !(editor.value.power > 0)
      ? '请输入正数功率'
      : periodError(candidate.value, other.value)
    : '',
)

function edit(index = -1) {
  const p = plan.value.periods[index]
  let start = 0

  for (const s of plan.value.periods) {
    if (s.start > start) break
    start = s.end
  }

  const end = plan.value.periods.find((s) => s.start > start)?.start ?? 1440

  editor.value = {
    index,
    start: clock(p?.start ?? (start === 1440 ? 0 : start)),
    end: clock(p?.end ?? end),
    direction: String(Math.sign(p?.power ?? 0)),
    power: Math.abs(p?.power ?? 0),
  }
}

function confirm() {
  if (issue.value || !props.editable) return

  plan.value.periods = [...other.value, candidate.value].sort((a, b) => a.start - b.start)
  editor.value = undefined
}

async function remove(index: number) {
  const old = plan.value.periods

  try {
    await ElMessageBox.confirm('删除后该时段将按缺段规则处理。', '删除时段', {
      confirmButtonText: '删除',
      cancelButtonText: '取消',
    })
  } catch {
    return
  }

  if (plan.value.periods === old && props.editable) old.splice(index, 1)
}

const upload = ref<HTMLInputElement>()

async function importFile() {
  const el = upload.value!,
    file = el.files?.[0],
    target = plan.value
  el.value = ''
  if (!file) return

  try {
    if (file.size > 256 * 1024) throw Error('文件不能超过 256 KB')

    const rows = parsePeriods(await file.text())
    if (
      !(await ElMessageBox.confirm(
        '已校验 ' + rows.length + ' 个时段，替换当前表格？',
        '导入 CSV',
        { confirmButtonText: '替换', cancelButtonText: '取消' },
      ).then(
        () => true,
        () => false,
      ))
    )
      return
    if (target === plan.value && props.editable) target.periods = rows
  } catch (e) {
    ElMessage.error(e instanceof Error ? e.message : '导入失败')
  }
}
</script>
<template>
  <div class="flex min-w-0 flex-1 flex-col gap-3">
    <fieldset class="panel plan-fields" :disabled="!editable" :inert="!editable">
      <label class="flex flex-col gap-2 text-muted text-small">
        策略启用
        <el-switch v-model="plan.enabled" aria-label="策略启用" />
      </label>
      <StrategyField label="计划名称" v-model="plan.name" />
      <StrategyField
        label="控制目标"
        v-model="plan.target"
        :options="[
          { value: 'ess', label: '储能净功率' },
          { value: 'pcc', label: '并网点有功功率' },
        ]"
      />
      <StrategyField label="生效日期" v-model="plan.from" type="date" />
      <StrategyField label="结束日期" v-model="plan.to" type="date" />
      <StrategyField
        label="重复周期"
        v-model="plan.repeat"
        :options="['每天', '周一至周五', '周六至周日']"
      />
      <StrategyField
        label="插值方式"
        v-model="plan.interpolation"
        :options="[
          { value: 'step', label: '阶梯' },
          { value: 'linear', label: '线性' },
        ]"
      />
      <StrategyField label="缺失时段处理" model-value="储能零功率" disabled />
    </fieldset>
    <StrategyPanel title="全天功率曲线" icon="chart-no-axes-combined" flush>
      <template #actions>
        <span class="text-small text-muted">kW</span>
        <span v-for="v in [-1, 1]" :key="v" :style="{ color: tone(v) }">
          {{ direction(v) }} ({{ v > 0 ? '+' : '−' }})
          {{ total(v === 1 ? 'positive' : 'negative') }} kWh
        </span>
        <span class="text-muted text-small">{{ zone }}</span>
      </template>
      <div class="overflow-x-auto">
        <div
          class="relative ml-16 mr-9 mt-4 mb-10 h-[150px] min-w-[580px]"
          role="img"
          :aria-label="'全天' + (ess ? '储能净功率' : '并网点功率') + '曲线，详情见时段表'"
        >
          <div
            v-for="v in [1, 0.5, 0, -0.5, -1]"
            :key="v"
            class="absolute inset-x-0 border-t"
            :class="v ? 'border-line' : 'border-subtle'"
            :style="{ top: (1 - v) * 50 + '%' }"
          >
            <span class="absolute right-full mr-3 text-muted text-caption -translate-y-1/2">
              {{ signed(v * peak) }}
            </span>
          </div>
          <div
            v-for="(_, i) in 13"
            :key="i"
            class="absolute top-full mt-2 -translate-x-1/2 text-caption text-muted"
            :style="{ left: (i / 12) * 100 + '%' }"
          >
            {{ clock(i * 120) }}
          </div>
          <button
            v-for="(s, i) in segments"
            :key="s.start"
            class="absolute inset-y-0 hover:bg-raised/40"
            :style="{
              left: s.start / 14.4 + '%',
              width: (s.end - s.start) / 14.4 + '%',
              color: tone(s.power),
            }"
            :title="clock(s.start) + ' – ' + clock(s.end) + ' · ' + signed(s.power) + ' kW'"
            :aria-label="'编辑 ' + clock(s.start) + ' 时段'"
            :disabled="!editable"
            @click="edit(i)"
          >
            <svg
              class="absolute inset-0 w-full h-full"
              viewBox="0 0 100 100"
              preserveAspectRatio="none"
              aria-hidden="true"
            >
              <path
                :d="
                  'M0 50 V' +
                  (50 - (s.power / peak) * 50) +
                  ' L100 ' +
                  (50 - (s.endPower / peak) * 50) +
                  ' V50'
                "
                fill="currentColor"
                fill-opacity=".16"
                stroke="currentColor"
                stroke-width="2"
                vector-effect="non-scaling-stroke"
              />
            </svg>
            <span
              v-if="s.end - s.start >= 100"
              class="absolute left-1/2 -translate-x-1/2 -translate-y-1/2 text-small whitespace-nowrap"
              :style="{ top: (s.power ? 50 - (s.power / peak) * 25 : 40) + '%' }"
            >
              {{ s.power ? signed(s.power) : '待机' }}
            </span>
          </button>
        </div>
      </div>
    </StrategyPanel>
    <StrategyPanel title="时段设置" icon="list-ordered" flush class="flex-1">
      <template #actions>
        <span :class="hours === 24 ? 'text-ok' : 'text-warn'" class="mr-auto text-small">
          {{ segments.length }} 段 · 已覆盖 {{ Number(hours.toFixed(2)) }} 小时{{
            hours === 24 ? '，无重叠' : '，空档按储能零功率处理'
          }}
        </span>
        <input ref="upload" hidden type="file" accept=".csv,text/csv" @change="importFile" />
        <ActionBtn
          size="sm"
          icon="upload"
          :disabled="!editable"
          title="CSV 格式：开始时间,结束时间,功率(kW)"
          @click="upload?.click()"
        >
          导入曲线
        </ActionBtn>
        <ActionBtn size="sm" icon="plus" :disabled="!editable" @click="edit()">添加时段</ActionBtn>
      </template>
      <div class="overflow-x-auto">
        <table class="strategy-table compact">
          <thead>
            <tr>
              <th
                v-for="label in [
                  '序号',
                  '开始时间',
                  '结束时间',
                  '持续时长',
                  '运行方式',
                  '目标功率 (kW)',
                  '计划电量 (kWh)',
                  '操作',
                ]"
                :key="label"
              >
                {{ label }}
              </th>
            </tr>
          </thead>
          <tbody>
            <tr
              v-for="(s, i) in segments"
              :key="s.start"
              :class="{ 'bg-selrow': active && s.start <= current && current < s.end }"
            >
              <td>{{ String(i + 1).padStart(2, '0') }}</td>
              <td>
                {{ clock(s.start) }}
                <small
                  v-if="active && s.start <= current && current < s.end"
                  class="ml-1 text-accent"
                >
                  当前时段
                </small>
              </td>
              <td>{{ clock(s.end) }}</td>
              <td>{{ Number(((s.end - s.start) / 60).toFixed(2)) }} 小时</td>
              <td :style="{ color: tone(s.power) }">● {{ direction(s.power) }}</td>
              <td :style="{ color: tone(s.power) }">
                {{ signed(s.power) }}
                <template v-if="s.power !== s.endPower">→ {{ signed(s.endPower) }}</template>
              </td>
              <td>
                {{ Math.abs(s.energy).toLocaleString('zh-CN', { maximumFractionDigits: 2 }) }}
              </td>
              <td>
                <button class="link-action" :disabled="!editable" @click="edit(i)">编辑</button>
                <button
                  class="ml-4 text-muted hover:text-danger"
                  :disabled="!editable"
                  @click="remove(i)"
                >
                  删除
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <p v-if="!segments.length" class="p-8 text-center text-muted">
        暂无时段，请添加时段或导入 CSV 曲线。
      </p>
    </StrategyPanel>
    <el-dialog
      v-if="editor"
      :model-value="true"
      align-center
      width="min(620px,95vw)"
      :title="editor.index < 0 ? '添加时段' : '编辑时段 ' + (editor.index + 1)"
      :close-on-click-modal="false"
      @close="editor = undefined"
    >
      <div class="grid gap-5">
        <p>{{ plan.name }} · {{ plan.repeat }} · {{ zone }}</p>
        <div class="field-pair">
          <StrategyField v-model="editor.start" label="开始时间" placeholder="00:00" />
          <StrategyField v-model="editor.end" label="结束时间" placeholder="24:00" />
        </div>
        <InfoBar v-if="issue" tone="danger" :text="issue">
          {{ issue }}
          <button
            v-if="conflict && conflict.start > candidate.start"
            class="link-action ml-3"
            @click="editor.end = clock(conflict.start)"
          >
            改为 {{ clock(conflict.start) }}
          </button>
        </InfoBar>
        <ModePicker
          label="运行方式"
          v-model="editor.direction"
          :options="[-1, 0, 1].map((v) => ({ value: String(v), label: direction(v) }))"
        />
        <StrategyField
          v-if="editor.direction !== '0'"
          v-model="editor.power"
          label="目标功率"
          unit="kW"
        />
        <InfoBar
          :text="
            (ess ? '储能净功率' : '并网点有功功率') +
            ' ' +
            signed(candidate.power) +
            ' kW，确认后更新预览，保存配置后生效。'
          "
        />
      </div>
      <template #footer>
        <div class="flex gap-3 justify-end">
          <ActionBtn @click="editor = undefined">取消</ActionBtn>
          <ActionBtn variant="primary" :disabled="!!issue" @click="confirm">确认修改</ActionBtn>
        </div>
      </template>
    </el-dialog>
  </div>
</template>
<style scoped>
.plan-fields {
  display: grid;
  grid-template-columns: 110px repeat(7, minmax(0, 1fr));
  gap: 16px;
  padding: 14px 24px;
  align-items: center;
}
@media (max-width: 1499px) {
  .plan-fields {
    grid-template-columns: repeat(4, minmax(0, 1fr));
  }
}
@media (max-width: 800px) {
  .plan-fields {
    grid-template-columns: repeat(2, minmax(0, 1fr));
    padding: 14px;
  }
}
@media (max-width: 410px) {
  .plan-fields {
    grid-template-columns: 1fr;
  }
}
</style>

<script setup lang="ts">
import { ref, computed, watch } from 'vue'
import {
  Link2,
  Unlink,
  PanelRightClose,
  SlidersHorizontal,
  LockKeyhole,
  LockKeyholeOpen,
} from '@lucide/vue'
import {
  fields,
  interpret,
  colors,
  isSwitch,
  type Tone,
  type SymbolNode,
  type Binding,
  type Wire,
} from '@/domain/wiring'
import type { LivePoint } from '@/api/monitor'
import SymbolIcon from './SymbolIcon.vue'

const props = defineProps<{
  focusField: string
  n?: SymbolNode
  wire?: Wire
  symbols: SymbolNode[]
  devices: { id: string; name: string }[]
  points: Map<string, LivePoint>
  example: boolean
  treeError: boolean
  loading: boolean
}>()

const emit = defineEmits<{
  update: [patch: Partial<SymbolNode>]
  close: []
  retry: []
  line: [patch: Pick<Partial<Wire>, 'tone' | 'flow'>]
  remove: []
}>()

const key = ref('')
const locked = defineModel<boolean>('locked', { required: true })
const options = computed(() => (props.n ? fields(props.n) : []))

watch(
  () => props.n?.id,
  () => {
    key.value = options.value[0] ?? ''
    locked.value = false
  },
  { immediate: true },
)

watch(
  () => [props.focusField, props.n?.id],
  () => {
    if (options.value.includes(props.focusField)) key.value = props.focusField
  },
  { immediate: true },
)

const current = computed(() => props.n?.bindings[key.value])
const type = computed(() => (props.n && isSwitch(props.n) ? 'yx' : 'yc'))

const available = computed(() =>
  [...props.points]
    .filter(([k]) => {
      const [device, t] = JSON.parse(k)
      return device === current.value?.device && t === type.value
    })
    .map(([, p]) => p),
)

function link(b?: Binding) {
  const bindings = { ...props.n!.bindings }

  if (b) bindings[key.value] = b
  else delete bindings[key.value]

  emit('update', { bindings })
}

function val(e: Event) {
  return (e.target as HTMLInputElement).value
}

const sample = computed(() =>
  props.n ? interpret(props.n, key.value, props.example, props.points) : null,
)
const axes = ['x', 'y', 'w', 'h'] as const

function geometry(k: (typeof axes)[number], e: Event) {
  const n = props.n!
  const num = Number(val(e))
  if (!Number.isFinite(num)) return

  const p: Partial<SymbolNode> = {}

  if (k === 'x' || k === 'y') p[k] = num + (k === 'x' ? n.w : n.h) / 2
  else {
    p[k] = Math.max(4, num)

    if (locked.value) {
      const other = k === 'w' ? 'h' : 'w'
      p[other] = Math.round((n[other] * p[k]) / n[k])
    }
  }

  emit('update', p)
}
</script>
<template>
  <aside class="wire-side wire-inspector">
    <header>
      <SlidersHorizontal />
      编辑与绑定
      <button title="收起属性面板" @click="emit('close')">
        <PanelRightClose />
      </button>
    </header>
    <div v-if="wire" class="wire-fields">
      <h3>连接线</h3>
      <label>
        线路颜色
        <select :value="wire.tone" @change="emit('line', { tone: val($event) as Tone })">
          <option v-for="(name, k) in colors" :key="k" :value="k">{{ name }}</option>
        </select>
      </label>
      <label>
        潮流数据来源
        <select :value="wire.flow ?? ''" @change="emit('line', { flow: val($event) || undefined })">
          <option value="">不显示潮流</option>
          <option
            v-for="source in symbols.filter((s) => ['电网', '变压器', '电池簇'].includes(s.kind))"
            :key="source.id"
            :value="source.id"
          >
            {{ source.name }} · 有功
          </option>
        </select>
      </label>
      <p v-if="wire.flow">有功为正时，箭头从连线终点指向起点。</p>
      <button @click="emit('remove')">删除连接线</button>
    </div>
    <div v-else-if="n" class="wire-fields">
      <div class="flex items-center gap-3">
        <SymbolIcon class="wire-badge" :kind="n.kind" />
        <div class="min-w-0 flex-1">
          <b class="block truncate text-lead text-ink">{{ n.label || n.name }}</b>
          {{ n.kind }}
        </div>
        <span v-if="current?.point" class="flex items-center gap-1 text-ok">
          <Link2 :size="16" />
          已绑定
        </span>
        <span v-else-if="example && n.demo" class="text-warn">示例</span>
      </div>
      <label>
        图元名称
        <input
          maxlength="48"
          :value="n.name"
          @change="
            emit('update', {
              name: val($event),
              ...(n.label === n.name ? { label: val($event) } : {}),
            })
          "
        />
      </label>
      <label v-if="n.name !== n.label">
        显示标注
        <input maxlength="48" :value="n.label" @change="emit('update', { label: val($event) })" />
      </label>
      <div>
        位置与尺寸
        <button
          class="float-right"
          title="锁定宽高比"
          :class="{ 'text-accent': locked }"
          @click="locked = !locked"
        >
          <component :is="locked ? LockKeyhole : LockKeyholeOpen" :size="16" />
        </button>
        <div class="wire-geometry">
          <label v-for="k in axes" :key="k">
            <span>{{ k.toUpperCase() }}</span>
            <input
              :aria-label="k.toUpperCase()"
              type="number"
              :value="Math.round(n[k] - (k === 'x' ? n.w / 2 : k === 'y' ? n.h / 2 : 0))"
              @change="geometry(k, $event)"
            />
            px
          </label>
        </div>
      </div>
      <label v-if="!isSwitch(n)">
        图元颜色
        <select :value="n.tone" @change="emit('update', { tone: val($event) as Tone })">
          <option v-for="(name, k) in colors" :key="k" :value="k">{{ name }}</option>
        </select>
      </label>
      <template v-if="options.length">
        <h3>
          数据绑定
          <button v-if="current" @click="link()">
            <Unlink :size="14" />
            解除绑定
          </button>
        </h3>
        <label v-if="options.length > 1">
          绑定属性
          <select v-model="key">
            <option v-for="field in options" :key="field" :value="field">
              {{ field }}{{ n.bindings[field]?.point ? ' · 已绑定' : '' }}
            </option>
          </select>
        </label>
        <label>
          关联设备
          <select
            :value="current?.device ?? ''"
            @change="link(val($event) ? { device: val($event), point: '', type } : undefined)"
          >
            <option value="">
              {{ loading ? '设备加载中' : devices.length ? '请选择设备' : '暂无可用设备' }}
            </option>
            <option v-for="d in devices" :key="d.id" :value="d.id">{{ d.name }}</option>
          </select>
        </label>
        <button v-if="treeError" class="text-warn" @click="emit('retry')">
          设备树读取失败，点击重试
        </button>
        <div class="grid grid-cols-[80px_1fr] gap-3">
          <label>
            点位类型
            <input readonly :value="type === 'yx' ? '遥信' : '遥测'" />
          </label>
          <label class="min-w-0">
            关联点位
            <select
              :disabled="!current"
              :value="current?.point ?? ''"
              @change="current && link({ ...current, point: val($event) })"
            >
              <option value="">
                {{ current && !available.length ? '暂无可选点位' : '请选择点位' }}
              </option>
              <option
                v-for="p in available"
                :key="p.definition.point_id"
                :disabled="p.quality === 'disabled'"
                :value="p.definition.point_id"
              >
                {{ p.definition.name }} · {{ p.definition.code }}
              </option>
            </select>
          </label>
        </div>
        <div class="wire-live">
          <i :class="{ good: sample?.value != null }" />
          当前值
          <b>
            {{ (isSwitch(n) ? sample?.rawValue : sample?.value) ?? '—' }}
            {{
              isSwitch(n)
                ? sample?.value == null
                  ? '未知'
                  : sample.value
                    ? '· 合闸'
                    : '· 分闸'
                : sample?.unit
            }}
          </b>
          <small>
            {{
              sample?.row?.sample
                ? new Date(sample.row.sample.timestamp).toLocaleTimeString('zh-CN', {
                    hour12: false,
                  })
                : example && n.demo
                  ? '示例'
                  : '—'
            }}
          </small>
        </div>
        <template v-if="isSwitch(n)">
          <h3>状态映射</h3>
          <table>
            <thead>
              <tr>
                <th>点值</th>
                <th>显示状态</th>
                <th>图元样式</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="v in [1, 0]" :key="v">
                <td>{{ v }}</td>
                <td>
                  <select
                    :aria-label="v + ' 的显示状态'"
                    :value="Number(!!n.invert)"
                    @change="emit('update', { invert: !!Number(val($event)) })"
                  >
                    <option value="0">{{ v ? '合闸' : '分闸' }}</option>
                    <option value="1">{{ v ? '分闸' : '合闸' }}</option>
                  </select>
                </td>
                <td>
                  <select
                    :aria-label="v + ' 的图元样式'"
                    :value="
                      Boolean(v) !== !!n.invert
                        ? (n.closedColor ?? 'danger')
                        : (n.openColor ?? 'ok')
                    "
                    :style="{
                      color:
                        'var(--c-' +
                        (Boolean(v) !== !!n.invert
                          ? (n.closedColor ?? 'danger')
                          : (n.openColor ?? 'ok')) +
                        ')',
                    }"
                    @change="
                      emit('update', {
                        [Boolean(v) !== !!n.invert ? 'closedColor' : 'openColor']: val($event),
                      })
                    "
                  >
                    <option
                      v-for="(_, k) in colors"
                      :key="k"
                      :value="k"
                      :style="{ color: 'var(--c-' + k + ')' }"
                    >
                      {{ Boolean(v) !== !!n.invert ? '▮' : '▯' }}
                      {{
                        {
                          accent: '青',
                          ok: '绿',
                          warn: '橙',
                          ink: '白',
                          subtle: '灰',
                          danger: '红',
                        }[k]
                      }}
                    </option>
                  </select>
                </td>
              </tr>
              <tr>
                <td>无效</td>
                <td>未知</td>
                <td>☒</td>
              </tr>
            </tbody>
          </table>
        </template>
      </template>
    </div>
    <p v-else class="p-6 text-muted">在画布上选择图元或连接线以编辑属性</p>
  </aside>
</template>

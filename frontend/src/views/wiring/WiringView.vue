<script setup lang="ts">
import { ref, computed, onBeforeUnmount, reactive } from 'vue'
import {
  Blocks,
  ChevronDown,
  Search,
  Pointer,
  PanelLeftClose,
  PanelLeftOpen,
  PanelRightOpen,
  MousePointer2,
  Hand,
  Undo2,
  Redo2,
  Waypoints,
  Type,
  SquareDashed,
  AlignHorizontalJustifyCenter,
  AlignVerticalJustifyCenter,
  Group,
  Copy,
  Trash2,
  Grid3x3,
  Magnet,
  Minus,
  Plus,
  Scan,
  Maximize,
  Minimize,
  Layers,
  PencilLine,
  SquarePen,
  CheckCircle2,
} from '@lucide/vue'
import { ElMessage, ElMessageBox } from 'element-plus'
import ActionBtn from '@/components/common/ActionBtn.vue'
import { library, type Kind } from '@/domain/wiring'
import SymbolIcon from './SymbolIcon.vue'
import WiringCanvas from './WiringCanvas.vue'
import WiringInspector from './WiringInspector.vue'
import { useDrawing, issueText } from '@/composables/useDrawing'
import { useWiringData } from '@/composables/useWiringData'
import '@/styles/wiring.css'

const {
  drawing,
  diagrams,
  busy,
  canEdit,
  failure,
  station,
  revision,
  stale,
  changed,
  notice,
  issues,
  focusField,
  token,
  denied,
  locate,
  refresh,
  saveAs,
  deleteDrawing,
  importLocal,
  edit,
  preview,
  tool,
  grid,
  snap,
  selected,
  nodes,
  node,
  wire,
  dirty,
  undo,
  redo,
  start,
  create,
  switchTo,
  cancel,
  save,
  check,
  change,
  history,
  update,
  updateWire,
  remove,
  copy,
  align,
  group,
  move,
  add,
  pick,
} = useDrawing()

const { devices, points, status, updated, treeError, loadDevices, loading } = useWiringData(
  drawing,
  edit,
  revision,
  stale,
  issues,
  changed,
  denied,
)

const page = ref<HTMLElement>(),
  canvas = ref<InstanceType<typeof WiringCanvas>>()

const left = ref(true),
  locked = ref(false),
  right = ref(true),
  space = ref(false),
  scale = ref(100),
  full = ref(false),
  query = ref('')

const layers = reactive({ labels: true, values: true, arrows: true })
const layerLabels = { labels: '设备标注', values: '运行数据', arrows: '有功潮流' }

const groups = computed(() =>
  Object.entries(library)
    .map(([name, items]) => ({
      name,
      items: items.filter((k) => k.toLowerCase().includes(query.value.trim().toLowerCase())),
    }))
    .filter((g) => g.items.length),
)

const hint = computed(() =>
  tool.value === 'connect'
    ? node.value
      ? '请选择连接终点'
      : '请选择连接起点'
    : tool.value === 'box'
      ? '拖动框选图元'
      : tool.value === 'text'
        ? '点击画布添加文本'
        : wire.value
          ? '已选中连接线'
          : selected.value.length
            ? '已选中 ' + selected.value.length + ' 个图元　' + (node.value?.label ?? '')
            : '点击图元进行编辑',
)

const tools = computed(() => [
  { label: '选择', icon: MousePointer2, mode: 'select' },
  { label: '平移', icon: Hand, mode: 'pan' },
  {
    label: '撤销',
    icon: Undo2,

    run: () => history(true),

    disabled: !undo.value.length,
    split: true,
  },
  { label: '重做', icon: Redo2, run: () => history(false), disabled: !redo.value.length },
  { label: '连接线', icon: Waypoints, mode: 'connect', split: true },
  { label: '文本', icon: Type, mode: 'text' },
  { label: '框选', icon: SquareDashed, mode: 'box' },
  {
    label: '水平居中',
    icon: AlignHorizontalJustifyCenter,

    run: () => align('x'),

    disabled: nodes.value.length < 2,
    split: true,
  },
  {
    label: '垂直居中',
    icon: AlignVerticalJustifyCenter,

    run: () => align('y'),

    disabled: nodes.value.length < 2,
  },
  { label: '组合 / 取消组合', icon: Group, run: group, disabled: nodes.value.length < 2 },
  { label: '复制', icon: Copy, run: copy, disabled: !nodes.value.length, split: true },
  { label: '删除', icon: Trash2, run: remove, disabled: !selected.value.length },
])

function showPreview() {
  preview.value = true
  edit.value = false
  tool.value = 'select'
}

function brushed(ids: string[]) {
  selected.value = ids
  tool.value = 'select'
}

async function rename() {
  try {
    const result = await ElMessageBox.prompt('图纸名称', '重命名接线图', {
      appendTo: page.value,
      inputValue: drawing.value.name,
      inputPattern: /^.{1,48}$/,
      confirmButtonText: '确定',
      cancelButtonText: '取消',
      inputErrorMessage: '请输入 1 至 48 个字符',
    })
    if (result.value.trim()) change(() => (drawing.value.name = result.value.trim()))
  } catch {
    return
  }
}

function drag(e: DragEvent, k: Kind) {
  e.dataTransfer?.setData('application/ems-symbol', k)
}

function fullscreen() {
  full.value = !!document.fullscreenElement
}

async function toggleFull() {
  try {
    if (full.value) await document.exitFullscreen()
    else await page.value?.requestFullscreen()
  } catch {
    ElMessage.warning('浏览器未允许全屏显示')
  }
}

function keydown(e: KeyboardEvent) {
  if (
    busy.value ||
    !edit.value ||
    e.target instanceof HTMLInputElement ||
    e.target instanceof HTMLSelectElement ||
    document.querySelector('.el-message-box')
  )
    return

  if (e.code === 'Space') {
    space.value = true
    e.preventDefault()
  }

  if (e.key === 'Escape') {
    tool.value = 'select'
    selected.value = []
  }

  if (e.key === 'Delete' || e.key === 'Backspace') remove()

  if (e.ctrlKey || e.metaKey) {
    const k = e.key.toLowerCase()
    if (['s', 'z', 'y', 'd'].includes(k)) e.preventDefault()
    if (k === 'z' || k === 'y') history(k === 'z' && !e.shiftKey)
    if (k === 's') save()
    if (k === 'd') copy()
  }
}

function release(e: KeyboardEvent) {
  if (e.code === 'Space') space.value = false
}

function resetSpace() {
  space.value = false
}

document.addEventListener('fullscreenchange', fullscreen)
window.addEventListener('keydown', keydown)
window.addEventListener('keyup', release)
window.addEventListener('blur', resetSpace)

onBeforeUnmount(() => {
  document.removeEventListener('fullscreenchange', fullscreen)
  window.removeEventListener('keydown', keydown)
  window.removeEventListener('keyup', release)
  window.removeEventListener('blur', resetSpace)
})
</script>
<template>
  <section ref="page" class="wiring-page" :inert="busy" :aria-busy="busy">
    <header class="wire-head">
      <h1>主接线图</h1>
      <template v-if="drawing.id">
        <i class="wire-divider" />
        <el-dropdown trigger="click" @command="switchTo" :teleported="!full">
          <button class="wire-name">
            <span>{{ drawing.name }}{{ dirty ? ' *' : '' }}</span>
            <ChevronDown :size="16" />
          </button>
          <template #dropdown>
            <el-dropdown-menu>
              <el-dropdown-item v-for="d in diagrams" :key="d.drawing_id" :command="d.drawing_id">
                {{ d.name }}
              </el-dropdown-item>
              <template v-if="canEdit && !edit && !preview">
                <el-dropdown-item divided @click="create()">＋ 新建接线图</el-dropdown-item>
                <el-dropdown-item @click="create(true)">从储能站模板新建</el-dropdown-item>
                <el-dropdown-item @click="importLocal">导入本机图纸</el-dropdown-item>
                <el-dropdown-item v-if="token" divided @click="deleteDrawing">
                  <span class="text-danger">删除当前图纸</span>
                </el-dropdown-item>
              </template>
            </el-dropdown-menu>
          </template>
        </el-dropdown>
        <button v-if="edit" title="修改图名" @click="rename"><PencilLine :size="16" /></button>
        <div class="flex-1" />
        <span class="wire-status" :class="status === '实时更新' ? 'text-ok' : 'text-warn'">
          <CheckCircle2 v-if="status === '实时更新'" :size="16" />
          <span v-else>●</span>
          {{ status }}
          <small v-if="updated">{{ updated }}</small>
        </span>
        <i class="wire-divider" />
        <template v-if="edit">
          <ActionBtn variant="ghost" @click="cancel">退出编辑</ActionBtn>
          <ActionBtn v-if="token" @click="saveAs">另存为</ActionBtn>
          <ActionBtn icon="list-checks" @click="check">校验</ActionBtn>
          <ActionBtn icon="eye" @click="showPreview">预览</ActionBtn>
          <ActionBtn variant="primary" icon="save" title="保存到当前站，整站共享" @click="save">
            保存接线图
          </ActionBtn>
        </template>
        <template v-else>
          <el-dropdown trigger="click" :hide-on-click="false" :teleported="!full">
            <button class="wire-action">
              <Layers :size="16" />
              图层
            </button>
            <template #dropdown>
              <el-dropdown-menu>
                <el-dropdown-item
                  v-for="(label, k) in layerLabels"
                  :key="k"
                  @click="layers[k] = !layers[k]"
                >
                  {{ layers[k] ? '✓' : '　' }} {{ label }}
                </el-dropdown-item>
              </el-dropdown-menu>
            </template>
          </el-dropdown>
          <button class="wire-action" @click="toggleFull">
            <component :is="full ? Minimize : Maximize" :size="16" />
            {{ full ? '退出全屏' : '全屏' }}
          </button>
          <button
            v-if="canEdit"
            class="wire-action"
            @click="preview ? ((edit = true), (preview = false)) : start()"
          >
            <SquarePen :size="16" />
            {{ preview ? '返回编辑' : '编辑接线图' }}
          </button>
        </template>
      </template>
      <button v-if="drawing.id && !edit && !preview" class="wire-action" @click="refresh(true)">
        刷新
      </button>
    </header>
    <div v-if="failure || !drawing.id" class="wire-empty">
      <Blocks :size="40" class="text-accent" />
      <h2>{{ failure || (busy ? '正在读取站端图纸…' : '当前站暂无主接线图') }}</h2>
      <p v-if="station && !failure">
        {{ station }} ·
        {{ canEdit ? '保存后，具有整站权限的用户即可查看' : '请联系管理员创建共享图纸' }}
      </p>
      <div v-if="!busy" class="flex gap-3">
        <template v-if="canEdit && !failure">
          <ActionBtn variant="primary" @click="create()">新建接线图</ActionBtn>
          <ActionBtn @click="create(true)">从储能站模板新建</ActionBtn>
          <ActionBtn @click="importLocal">导入本机图纸</ActionBtn>
        </template>
        <ActionBtn @click="refresh(true)">{{ failure ? '重试' : '刷新' }}</ActionBtn>
      </div>
    </div>
    <template v-else>
      <div v-if="notice || issues.length" class="wire-issues">
        <p v-if="notice">{{ notice }}</p>
        <details v-if="issues.length" :open="issues.some((item) => item.severity === 'error')">
          <summary class="cursor-pointer">图纸检查 · {{ issues.length }} 项提示</summary>
          <button
            v-for="(issue, i) in issues"
            :key="i"
            :class="{ 'text-danger': issue.severity === 'error' }"
            @click="((right = true), locate(issue))"
          >
            {{ issueText(issue) }}
          </button>
        </details>
      </div>
      <section class="wire-body">
        <aside v-if="edit && left" class="wire-side wire-library">
          <header>
            <Blocks />
            图元库
            <button title="收起图元库" @click="left = false">
              <PanelLeftClose />
            </button>
          </header>
          <div class="wire-scroll">
            <label class="wire-search">
              <Search :size="16" />
              <input v-model="query" placeholder="搜索图元" />
            </label>
            <details v-for="g in groups" :key="g.name" open>
              <summary>
                <ChevronDown :size="16" />
                {{ g.name }}
              </summary>
              <div class="wire-icons">
                <button
                  v-for="k in g.items"
                  :key="k"
                  draggable="true"
                  :class="{ active: k === node?.kind || (k === '连接线' && tool === 'connect') }"
                  :title="k"
                  @dragstart="drag($event, k)"
                  @click="canvas?.add(k)"
                >
                  <SymbolIcon :kind="k" />
                  {{ k }}
                </button>
              </div>
            </details>
            <p v-if="!groups.length">没有匹配的图元</p>
            <footer>
              <Pointer :size="17" />
              拖动图元到画布中添加
            </footer>
          </div>
        </aside>
        <div class="wire-board">
          <div v-if="edit" class="wire-tools">
            <button v-if="!left" title="展开图元库" @click="left = true"><PanelLeftOpen /></button>
            <template v-for="t in tools" :key="t.label">
              <i v-if="t.split" class="wire-divider" />
              <button
                :title="t.label"
                :aria-label="t.label"
                :disabled="t.disabled"
                :class="{ active: t.mode === tool }"
                @click="t.mode ? (tool = t.mode) : t.run?.()"
              >
                <component :is="t.icon" />
              </button>
            </template>
            <div class="flex-1" />
            <button title="网格" :class="{ active: grid }" @click="grid = !grid">
              <Grid3x3 />
            </button>
            <button title="吸附" :class="{ active: snap }" @click="snap = !snap"><Magnet /></button>
            <i class="wire-divider" />
            <div class="wire-zoom">
              <button title="缩小" @click="canvas?.zoom(1 / 1.2)"><Minus /></button>
              <button title="重置缩放" @click="canvas?.fit()">{{ scale }}%</button>
              <button title="放大" @click="canvas?.zoom(1.2)"><Plus /></button>
              <i class="wire-divider" />
              <button title="适应画布" @click="canvas?.fit()">
                <Scan />
              </button>
            </div>
            <button v-if="!right" title="展开属性面板" @click="right = true">
              <PanelRightOpen />
            </button>
          </div>
          <div class="wire-viewport">
            <WiringCanvas
              ref="canvas"
              :drawing="drawing"
              :edit="edit"
              :space="space"
              :tool="tool"
              :selected="selected"
              :points="points"
              :grid="grid"
              :locked="locked"
              :layers="layers"
              @scale="scale = $event"
              @brush="brushed"
              @pick="pick"
              @move="move"
              @resize="update"
              @add="add"
            />
            <div v-if="edit" class="wire-floating">
              <span>
                <b class="hv" />
                35 kV
                <b class="lv" />
                10 kV
                <b class="dc" />
                直流
              </span>
              <span>
                <i class="closed" />
                合闸
                <i class="open" />
                分闸
              </span>
            </div>
          </div>
          <footer v-if="edit" class="wire-foot editing">
            <Scan :size="16" class="text-accent" />
            {{ hint }}
            <div class="flex-1" />
            <span>按住空格拖动画布　│　滚轮缩放　│　网格间距　16 px</span>
          </footer>
          <footer v-else class="wire-foot">
            <div class="wire-legend">
              <b class="hv" />
              35 kV
              <b class="lv" />
              10 kV
              <b class="dc" />
              直流
              <i class="wire-divider" />
              <i class="closed" />
              合闸
              <i class="open" />
              分闸
              <b class="idle" />
              停运 / 未知
              <i class="wire-divider" />
              <strong class="text-accent">→</strong>
              有功潮流方向
            </div>
            <div class="wire-zoom">
              <button title="缩小" @click="canvas?.zoom(1 / 1.2)"><Minus /></button>
              <button title="重置缩放" @click="canvas?.fit()">{{ scale }}%</button>
              <button title="放大" @click="canvas?.zoom(1.2)"><Plus /></button>
              <i class="wire-divider" />
              <button title="适应画布" @click="canvas?.fit()">
                <Scan />
              </button>
            </div>
          </footer>
        </div>
        <WiringInspector
          v-if="edit && right"
          v-model:locked="locked"
          :focus-field="focusField"
          :n="node"
          :wire="wire"
          :symbols="drawing.nodes"
          :devices="devices"
          :points="points"
          :tree-error="treeError"
          :loading="loading"
          :example="drawing.example"
          @close="right = false"
          @retry="loadDevices"
          @update="update"
          @line="updateWire"
          @remove="remove"
        />
      </section>
    </template>
  </section>
</template>

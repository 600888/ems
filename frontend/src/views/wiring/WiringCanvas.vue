<script setup lang="ts">
import { onMounted, onBeforeUnmount, ref, watch } from 'vue'
import {
  Graph,
  NodeEvent,
  EdgeEvent,
  CanvasEvent,
  GraphEvent,
  type IElementEvent,
  type IPointerEvent,
} from '@antv/g6'
import { useThemeStore } from '@/stores/theme'
import { graphData, type Layers } from '@/domain/wiring/electricalGraph'
import { library, type Kind, type Drawing, type SymbolNode } from '@/domain/wiring'
import type { LivePoint } from '@/api/monitor'

const props = defineProps<{
  drawing: Drawing
  edit: boolean
  tool: string
  space: boolean
  grid: boolean
  locked: boolean
  selected: string[]
  points: Map<string, LivePoint>
  layers: Layers
}>()

const emit = defineEmits<{
  pick: [id: string, multi?: boolean]
  move: [moves: { id: string; x: number; y: number }[]]
  resize: [patch: Partial<SymbolNode>]
  add: [kind: Kind, x: number, y: number]
  brush: [ids: string[]]
  scale: [percent: number]
}>()

const host = ref<HTMLDivElement>()
const theme = useThemeStore()
let graph: Graph,
  observer: ResizeObserver,
  ready = false,
  dragging = false
let base = 1
let corner: { node: SymbolNode; dx: number; dy: number; current: SymbolNode } | undefined

function grabCorner(event: IElementEvent) {
  corner = undefined
  if (
    pan() ||
    props.tool !== 'select' ||
    props.selected.length !== 1 ||
    props.selected[0] !== event.target.id
  )
    return

  const node = props.drawing.nodes.find((n) => n.id === event.target.id)
  if (!node) return

  const x = event.canvas.x - node.x,
    y = event.canvas.y - node.y

  if (Math.abs(Math.abs(x) - node.w / 2) <= 5 && Math.abs(Math.abs(y) - node.h / 2) <= 5) {
    corner = { node, dx: Math.sign(x) || 1, dy: Math.sign(y) || 1, current: node }
  }
}

function stretch(event: IElementEvent) {
  if (!corner) return

  const { node, dx, dy } = corner
  const ax = node.x - (dx * node.w) / 2,
    ay = node.y - (dy * node.h) / 2
  const w = Math.max(8, Math.round(dx * (event.canvas.x - ax)))
  const h = props.locked
    ? Math.round((w * node.h) / node.w)
    : Math.max(4, Math.round(dy * (event.canvas.y - ay)))
  corner.current = { ...node, x: ax + (dx * w) / 2, y: ay + (dy * h) / 2, w, h }
  const drawing = {
    ...props.drawing,
    nodes: props.drawing.nodes.map((n) => (n.id === node.id ? corner!.current : n)),
  }
  graph.setData(graphData({ ...props, drawing }, getComputedStyle(host.value!)))
  void graph.draw()
}

const pan = () => !props.edit || props.space || props.tool === 'pan'

function contents() {
  return graphData(props, getComputedStyle(host.value!))
}

function redraw() {
  if (!ready || dragging) return

  graph.setData(contents())
  void graph.draw()
}

function transform() {
  if (!host.value || !ready) return

  const [x, y] = graph.getViewportByCanvas([0, 0]),
    z = graph.getZoom()
  emit('scale', Math.round((100 * z) / base))
  host.value.style.backgroundSize = 16 * z + 'px ' + 16 * z + 'px'
  host.value.style.backgroundPosition = x - 8 * z + 'px ' + (y - 8 * z) + 'px'
}

async function fit() {
  if (!ready || !host.value) return

  const { clientWidth: w, clientHeight: h } = host.value
  if (w < 1 || h < 1) return

  graph.resize(w, h)
  const [width, height] = props.edit ? [1216, 824] : [1872, 870]
  base = Math.min(w / width, h / height)
  await graph.zoomTo(base, false)
  if (graph.destroyed) return

  const [x, y] = graph.getViewportByCanvas([width / 2, height / 2])
  await graph.translateBy([w / 2 - x, h / 2 - y], false)
  transform()
}

function zoom(factor: number) {
  if (ready) void graph.zoomTo(graph.getZoom() * factor, false)
}

function add(kind: Kind, e?: DragEvent) {
  if (!props.edit || !ready) return

  const [x, y] = e
    ? graph.getCanvasByClient([e.clientX, e.clientY])
    : graph.getCanvasByViewport([host.value!.clientWidth / 2, host.value!.clientHeight / 2])
  emit('add', kind, x, y)
}

function drop(e: DragEvent) {
  const k = e.dataTransfer?.getData('application/ems-symbol') as Kind
  if (Object.values(library).flat().includes(k)) add(k, e)
}

onMounted(async () => {
  const container = host.value!

  graph = new Graph({
    container,
    animation: false,
    zoomRange: [0.05, 5],
    data: contents(),
    node: {
      type: 'ems-electrical',
      state: { selected: { halo: false, stroke: 'transparent', lineWidth: 0 } },
    },
    edge: { type: 'ems-conductor' },
    behaviors: [
      { type: 'zoom-canvas', sensitivity: 0.3, animation: false },
      { type: 'drag-canvas', enable: pan },
      {
        type: 'drag-element',
        animation: false,

        enable: () => !corner && !pan() && props.tool === 'select',

        onFinish: (ids: string[]) => {
          dragging = false
          emit(
            'move',
            ids.map((id) => {
              const [x, y] = graph.getElementPosition(id)
              return { id, x, y }
            }),
          )
        },
      },
      {
        type: 'brush-select',
        trigger: ['drag'],

        enable: () => !pan() && props.tool === 'box',

        enableElements: ['node'],

        onSelect: (states: Record<string, string[]>) => emit('brush', Object.keys(states)),
      },
    ],
  })

  graph.on(NodeEvent.POINTER_DOWN, grabCorner)
  graph.on(NodeEvent.DRAG, stretch)

  graph.on(NodeEvent.DRAG_END, () => {
    if (!corner) return

    const { x, y, w, h } = corner.current
    corner = undefined
    dragging = false
    emit('resize', { x, y, w, h })
    redraw()
  })

  graph.on(NodeEvent.DRAG_START, () => {
    dragging = !pan() && props.tool === 'select'
  })
  graph.on(NodeEvent.CLICK, (e: IElementEvent) => {
    if (!pan()) emit('pick', e.target.id, e.shiftKey || e.ctrlKey)
  })
  graph.on(EdgeEvent.CLICK, (e: IElementEvent) => {
    if (!pan()) emit('pick', e.target.id)
  })

  graph.on(CanvasEvent.CLICK, (e: IPointerEvent) => {
    if (pan()) return
    if (props.tool === 'text') emit('add', '文本', e.canvas.x, e.canvas.y)
    else if (props.tool !== 'box') emit('pick', '')
  })

  graph.on(GraphEvent.AFTER_TRANSFORM, transform)
  await graph.render()
  if (graph.destroyed) return

  ready = true
  redraw()
  observer = new ResizeObserver(fit)
  observer.observe(container)
})

watch(
  [
    () => props.drawing,
    () => props.selected,
    () => props.points,
    () => props.layers,
    () => props.edit,
    () => theme.mode,
  ],
  redraw,
  { deep: true, flush: 'post' },
)

watch([() => props.edit, () => props.drawing.id], fit, { flush: 'post' })

onBeforeUnmount(() => {
  ready = false
  observer?.disconnect()
  graph?.destroy()
})

defineExpose({ add, zoom, fit })
</script>
<template>
  <div
    ref="host"
    class="wire-canvas"
    :class="{ 'wire-grid': grid && edit }"
    @dragover.prevent
    @drop.prevent="drop"
  />
</template>

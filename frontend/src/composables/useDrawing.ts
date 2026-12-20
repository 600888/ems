import { computed, ref, watch, onUnmounted } from 'vue'
import { onBeforeRouteLeave } from 'vue-router'
import { ElMessage } from 'element-plus'
import { wiringApi, type WiringDetail, type WiringSummary, type WiringIssue } from '@/api/wiring'
import { ApiError, errorMessage, type ApiResponse } from '@/api/http'
import { useAuthStore } from '@/stores/auth'
import {
  example,
  fromDocument,
  toDocument,
  sameDocument,
  type DrawingDocument,
  uid,
  size,
  symbol,
  validate,
  type Kind,
  type SymbolNode,
  type Drawing,
  type Wire,
} from '@/domain/wiring'

const empty = (): Drawing => ({ id: '', name: '', nodes: [], wires: [], example: false })

const labels: Record<string, string> = {
  wiring_id: '标识无效或重复',
  wiring_text: '请检查名称或标注',
  wiring_nodes: '需要 1 至 1000 个图元',
  wiring_wires: '最多 2000 条连线',
  wiring_device_unresolved: '找不到所属设备',
  wiring_point_unresolved: '点位不存在或归属已变更',
  wiring_disabled: '设备或点位已停用',
  wiring_unit_missing: '请核对缺失的单位',
  wiring_unit: '点位单位不匹配',
  wiring_binding_type: '点位类型不匹配',
  wiring_binding_field: '绑定属性不匹配',
  wiring_binding_id: '绑定不完整',
  wiring_binding_limit: '最多 2000 个绑定',
  wiring_geometry: '位置或尺寸越界',
  wiring_endpoint: '端点无效或重复连接',
  wiring_color: '颜色无效',
  wiring_tap: '抽头越界',
  wiring_flow: '潮流来源无效',
  wiring_flow_unbound: '潮流来源未绑定有功',
}

export function issueText(item: WiringIssue) {
  return (
    (labels[item.reason] ?? item.reason) +
    ' · ' +
    (item.node_id ?? item.wire_id ?? '') +
    ' ' +
    item.path
  )
}

export function useDrawing() {
  const auth = useAuthStore()
  const account = auth.user!.user_id
  const storage = 'ems.wiring.' + account
  const diagrams = ref<WiringSummary[]>([])

  const edit = ref(false),
    preview = ref(false),
    tool = ref('select'),
    snap = ref(true),
    grid = ref(true)

  const selected = ref<string[]>([])
  const drawing = ref<Drawing>(empty())
  const undo = ref<string[]>([]),
    redo = ref<string[]>([])
  const saved = ref(JSON.stringify(empty()))

  const text = () => JSON.stringify(drawing.value)

  const dirty = computed(() => saved.value !== text())
  const nodes = computed(() => drawing.value.nodes.filter((n) => selected.value.includes(n.id)))
  const node = computed(() => (nodes.value.length === 1 ? nodes.value[0] : undefined))
  const wire = computed(() => drawing.value.wires.find((w) => selected.value.includes(w.id)))

  function open(d: Drawing) {
    issues.value = []
    token.value = undefined
    stale.value = false
    notice.value = ''
    failure.value = ''
    focusField.value = ''
    drawing.value = d
    saved.value = text()
    edit.value = preview.value = false
    undo.value = []
    redo.value = []
    selected.value = []
    tool.value = 'select'
  }

  const busy = ref(false),
    canEdit = ref(false),
    failure = ref(''),
    station = ref('')
  const revision = ref(''),
    stale = ref(false),
    notice = ref('')
  const issues = ref<WiringIssue[]>([])
  const focusField = ref('')
  const token = ref<string>()
  let updatedAt = '',
    disposed = false,
    lastOpen = ''
  const working = computed(() => edit.value || preview.value)

  const storageKey = () => 'ems.wiring.active.' + account + '.' + station.value

  function accept(response: ApiResponse<WiringDetail>) {
    const { data, meta } = response
    if (disposed || auth.user?.user_id !== account) return
    if (station.value && station.value !== data.station_device_id)
      throw new Error('当前站已变更，请刷新')

    open(fromDocument(data.document))
    lastOpen = data.document.id
    canEdit.value = data.can_edit
    token.value = data.edit_token ?? undefined
    updatedAt = data.updated_at
    revision.value = meta.config_revision!
    issues.value = data.issues
    diagrams.value = [
      { drawing_id: lastOpen, name: data.document.name, updated_at: updatedAt },
      ...diagrams.value.filter((d) => d.drawing_id !== lastOpen),
    ]

    try {
      localStorage.setItem(storageKey(), lastOpen)
    } catch {
      /* 记忆选中项不影响保存 */
    }
  }

  function discard() {
    return !dirty.value || window.confirm('尚有未保存的修改，确定放弃吗？')
  }

  onBeforeRouteLeave(() => !auth.full || discard())

  function preventClose(e: BeforeUnloadEvent) {
    if (dirty.value) e.preventDefault()
  }

  function denied(e: unknown) {
    if (
      !(e instanceof ApiError) ||
      !(
        [401, 403].includes(e.status) ||
        e.reason === 'device_not_found' ||
        e.reason === 'station_not_allowed'
      )
    )
      return false

    open(empty())
    canEdit.value = false
    diagrams.value = []
    revision.value = ''
    station.value = ''
    failure.value = '当前账号没有整站接线图访问权限或会话已失效'
    return true
  }

  function changed() {
    stale.value = true
    notice.value = '工程配置已变化，已暂停取值。请点击校验重新核对绑定'
    if (!working.value && !busy.value) void refresh(true)
  }

  function locate(issue: WiringIssue) {
    const id = issue.node_id ?? issue.wire_id
    if (!id) return
    if (canEdit.value && !edit.value) start()
    selected.value = [id]
    focusField.value = issue.path.split('/bindings/')[1]?.split('/')[0] ?? ''
  }

  function showIssues(items: WiringIssue[]) {
    issues.value = items
    const issue = items.find((i) => i.severity === 'error')
    if (issue) locate(issue)
  }

  async function run(fn: () => Promise<void>) {
    if (busy.value || disposed || auth.user?.user_id !== account) return

    busy.value = true

    try {
      await fn()
    } catch (e) {
      if (disposed || denied(e)) return

      if (e instanceof ApiError) {
        if (e.reason === 'wiring_invalid' && Array.isArray(e.details)) showIssues(e.details)

        if (e.reason === 'config_revision_mismatch') {
          changed()
          return
        }

        if (e.reason === 'edit_conflict' || e.reason === 'wiring_not_found') {
          notice.value = '站端图纸已修改或删除。可以另存，或退出编辑重新打开'
          return
        }
      }

      const message = e instanceof Error ? e.message : errorMessage(e)

      if (working.value) ElMessage.error(message)
      else failure.value = message
    } finally {
      busy.value = false
    }
  }

  async function listAll() {
    const first = await wiringApi.list()
    const { data, meta } = first
    const items = [...data.items]

    for (let page = 2; (page - 1) * data.page_size < data.total; page++) {
      const next = await wiringApi.list(page)
      if (next.data.station_device_id !== data.station_device_id)
        throw new Error('站点已更换，请刷新')

      items.push(...next.data.items)
    }

    if (disposed || auth.user?.user_id !== account) return ''

    if (station.value && station.value !== data.station_device_id) {
      open(empty())
      lastOpen = ''
    }

    station.value = data.station_device_id
    canEdit.value = data.can_edit
    if (!canEdit.value && working.value) open(empty())
    diagrams.value = [...new Map(items.map((d) => [d.drawing_id, d])).values()]
    return meta.config_revision!
  }

  async function load(id: string) {
    try {
      accept(await wiringApi.detail(id))
    } catch (e) {
      if (e instanceof ApiError && e.reason === 'wiring_not_found') {
        open(empty())
        lastOpen = ''
        revision.value = await listAll()
        const first = diagrams.value[0]
        if (first && first.drawing_id !== id) accept(await wiringApi.detail(first.drawing_id))
        return
      }

      if (!working.value) open(empty())
      throw e
    }
  }

  async function refresh(force = false) {
    await run(async () => {
      const current = await listAll()
      if (disposed) return

      failure.value = ''

      if (working.value) {
        if (current !== revision.value) changed()
        else if (
          token.value &&
          diagrams.value.find((d) => d.drawing_id === drawing.value.id)?.updated_at !== updatedAt
        )
          notice.value = '站端图纸已修改或删除，本地编辑已保留'

        return
      }

      let id = drawing.value.id

      if (!id) {
        try {
          id = localStorage.getItem(storageKey()) ?? ''
        } catch {
          /* 本机存储不可用 */
        }

        if (!diagrams.value.some((d) => d.drawing_id === id))
          id = diagrams.value[0]?.drawing_id ?? ''
      }

      if (!id) {
        revision.value = current
        return
      }

      const summary = diagrams.value.find((d) => d.drawing_id === id)

      if (
        force ||
        !drawing.value.id ||
        !summary ||
        summary.updated_at !== updatedAt ||
        current !== revision.value ||
        stale.value ||
        canEdit.value !== !!token.value
      )
        await load(id)
    })
  }

  function foreground() {
    if (!document.hidden && !failure.value) void refresh()
  }

  const timer = window.setInterval(foreground, 30000)
  document.addEventListener('visibilitychange', foreground)
  window.addEventListener('beforeunload', preventClose)

  onUnmounted(() => {
    disposed = true
    window.clearInterval(timer)
    document.removeEventListener('visibilitychange', foreground)
    window.removeEventListener('beforeunload', preventClose)
  })

  void refresh(true)

  function start() {
    if (!canEdit.value) return

    edit.value = true
    preview.value = false
    selected.value = drawing.value.nodes.some((n) => n.id === 'QF102') ? ['QF102'] : []
  }

  function cancel() {
    if (!discard()) return
    if (lastOpen) void run(() => load(lastOpen))
    else {
      open(empty())
      void refresh(true)
    }
  }

  function create(template = false) {
    if (!canEdit.value || !discard()) return

    const d = template ? fromDocument(example()) : empty()
    d.id = uid()
    d.name = (template ? '储能站接线图 ' : '新建接线图 ') + (diagrams.value.length + 1)
    open(d)
    saved.value = ''
    start()
  }

  function switchTo(id: string) {
    if (discard()) void run(() => load(id))
  }

  function check() {
    if (!canEdit.value) return
    void run(async () => {
      const baseline = await listAll()
      if (!working.value || disposed) return

      const { data } = await wiringApi.validate(toDocument(drawing.value), baseline)
      showIssues(data.issues)
      revision.value = baseline
      stale.value = false
      notice.value = ''

      if (data.valid)
        ElMessage.success(data.issues.length ? '校验通过，请核对提示后保存' : '图纸校验通过')
    })
  }

  async function persist(doc: DrawingDocument, expected?: string) {
    try {
      return await wiringApi.save(doc, revision.value, expected)
    } catch (e) {
      if (!(e instanceof ApiError) || (e.effect !== 'Unknown' && e.status !== 504)) throw e

      try {
        const read = await wiringApi.detail(doc.id)
        if (sameDocument(read.data.document, doc)) return read
      } catch (err) {
        if (denied(err)) throw err
      }

      throw new Error('保存结果待核实，请先核对站端图纸。未自动重复提交')
    }
  }

  function save() {
    if (!canEdit.value || !edit.value) return

    if (stale.value) {
      ElMessage.warning('请先校验最新工程配置')
      return
    }

    const msg = validate(drawing.value)

    if (msg) {
      ElMessage.warning(msg)
      return
    }

    void run(async () => {
      const result = await persist(toDocument(drawing.value), token.value)
      accept(result)
      ElMessage.success('接线图已保存到站端')
    })
  }

  function saveAs() {
    if (stale.value) {
      ElMessage.warning('请先校验最新工程配置')
      return
    }

    const name = window.prompt('另存为新图纸，请输入新图名', drawing.value.name + ' 副本')?.trim()
    if (!name || name === drawing.value.name || !canEdit.value) return

    drawing.value = { ...drawing.value, id: uid(), name }
    token.value = undefined
    notice.value = ''
    undo.value = []
    redo.value = []
    save()
  }

  function deleteDrawing() {
    const expected = token.value,
      id = drawing.value.id
    if (
      !canEdit.value ||
      !expected ||
      working.value ||
      !window.confirm('确认删除共享图纸「' + drawing.value.name + '」？此操作不可撤销。')
    )
      return

    void run(async () => {
      try {
        await wiringApi.delete(id, expected)
      } catch (e) {
        if (
          !(e instanceof ApiError) ||
          (e.effect !== 'Unknown' && e.status !== 504 && e.reason !== 'wiring_not_found')
        )
          throw e

        await listAll()
        if (diagrams.value.some((d) => d.drawing_id === id))
          throw new Error('尚未确认删除，请刷新核对')

        try {
          await wiringApi.detail(id)
          throw new Error('图纸仍然存在，请刷新核对')
        } catch (err) {
          if (!(err instanceof ApiError && err.reason === 'wiring_not_found')) throw err
        }
      }

      open(empty())
      lastOpen = ''
      revision.value = await listAll()
      if (diagrams.value[0]) await load(diagrams.value[0].drawing_id)
      ElMessage.success('已删除共享图纸')
    })
  }

  function importLocal() {
    if (!canEdit.value || working.value) return
    void run(async () => {
      let items: Drawing[]

      try {
        items = JSON.parse(localStorage.getItem(storage) ?? '{}').items ?? []
      } catch {
        throw new Error('本机图纸无法解析，原件已保留')
      }

      if (!Array.isArray(items) || !items.length) {
        ElMessage.info('当前账号没有本机旧图纸')
        return
      }

      const report: string[] = []
      let last: ApiResponse<WiringDetail> | undefined

      for (const source of items) {
        if (disposed || auth.user?.user_id !== account) return

        const name = source?.name ?? '未命名'
        if (
          !window.confirm(
            '导入「' + name + '」到 ' + station.value + '？将移除演示数值并提交校验，原件保留。',
          )
        )
          continue

        try {
          const doc = toDocument({ ...source, id: uid() })
          const { data } = await wiringApi.validate(doc, revision.value)
          const problems = data.issues.map(issueText).join('\n')

          if (!data.valid) {
            report.push(name + ' 未导入\n' + problems)
            continue
          }

          if (
            disposed ||
            auth.user?.user_id !== account ||
            !window.confirm(
              [name + ' → ' + station.value, problems, '确认创建共享图纸？']
                .filter(Boolean)
                .join('\n'),
            )
          )
            continue

          last = await persist(doc)
          report.push(name + ' 导入成功')
        } catch (e) {
          if (denied(e)) return
          report.push(name + ' 导入失败，' + errorMessage(e))
        }
      }

      if (last) {
        accept(last)
        await listAll()
      }

      if (report.length) window.alert(report.join('\n'))
    })
  }

  function change(fn: () => void) {
    if (busy.value || !edit.value) return

    const before = text()
    fn()
    if (before === text()) return

    keepBindingIssues(JSON.parse(before))
    undo.value.push(before)
    if (undo.value.length > 60) undo.value.shift()
    redo.value = []
  }

  function keepBindingIssues(before: Drawing) {
    if (!issues.value.length) return

    const old = new Map(before.nodes.map((n) => [n.id, n]))
    const next = new Map(drawing.value.nodes.map((n, i) => [n.id, { n, i }]))

    issues.value = issues.value.flatMap((item) => {
      const key = item.path.split('/bindings/')[1]?.split('/')[0]
      const id = item.node_id
      if (!id || !key) return []

      const node = next.get(id)
      if (
        !node ||
        JSON.stringify(old.get(id)?.bindings[key]) !== JSON.stringify(node.n.bindings[key])
      )
        return []

      return [{ ...item, path: item.path.replace(/^\/nodes\/\d+/, '/nodes/' + node.i) }]
    })
  }

  function history(back: boolean) {
    if (busy.value || !edit.value) return

    const source = back ? undo : redo,
      target = back ? redo : undo
    const previous = source.value.pop()
    if (!previous) return

    target.value.push(text())
    const before = drawing.value
    drawing.value = JSON.parse(previous)
    keepBindingIssues(before)
    selected.value = []
    tool.value = 'select'
  }

  function constrain(n: SymbolNode) {
    n.w = Math.min(size.width, Math.max(4, n.w))
    n.h = Math.min(size.height, Math.max(4, n.h))
    n.x = Math.min(size.width - n.w / 2, Math.max(n.w / 2, n.x))
    n.y = Math.min(size.height - n.h / 2, Math.max(n.h / 2, n.y))
  }

  function update(patch: Partial<SymbolNode>) {
    const n = node.value
    if (!n) return

    change(() => {
      Object.assign(n, patch)
      constrain(n)

      if (patch.bindings && Object.values(patch.bindings).some((b) => b.point))
        drawing.value.example = false
    })
  }

  function updateWire(patch: Pick<Partial<Wire>, 'tone' | 'flow'>) {
    change(() => {
      if (wire.value) Object.assign(wire.value, patch)
    })
  }

  function remove() {
    const ids = new Set(selected.value)
    change(() => {
      const d = drawing.value
      d.nodes = d.nodes.filter((n) => !ids.has(n.id))
      d.wires = d.wires.filter((w) => !ids.has(w.id) && !ids.has(w.from) && !ids.has(w.to))
      for (const w of d.wires) if (w.flow && ids.has(w.flow)) delete w.flow
      selected.value = []
    })
  }

  function copy() {
    const map = new Map(nodes.value.map((n) => [n.id, uid()]))
    const groups = new Map(nodes.value.filter((n) => n.group).map((n) => [n.group!, uid()]))

    change(() => {
      const d = drawing.value

      for (const n of nodes.value) {
        const next = {
          ...n,
          id: map.get(n.id)!,
          group: n.group ? groups.get(n.group) : undefined,
          x: n.x + 32,
          y: n.y + 32,
          bindings: {},
          name: n.name + ' 副本',
          demo: undefined,
        }

        constrain(next)
        d.nodes.push(next)
      }

      const links = d.wires.filter((w) => map.has(w.from) && map.has(w.to))

      for (const w of links)
        d.wires.push({
          ...w,
          id: uid(),
          from: map.get(w.from)!,
          to: map.get(w.to)!,
          flow: map.get(w.flow ?? ''),
        })

      selected.value = [...map.values()]
    })
  }

  function align(axis: 'x' | 'y') {
    change(() => {
      const v = nodes.value.reduce((sum, n) => sum + n[axis], 0) / nodes.value.length

      for (const n of nodes.value) {
        n[axis] = Math.round(v)
        constrain(n)
      }
    })
  }

  function group() {
    const same = nodes.value[0]?.group && nodes.value.every((n) => n.group === nodes.value[0].group)
    const id = same ? undefined : uid()
    change(() => {
      for (const n of nodes.value) n.group = id
    })
  }

  const round = (x: number) => (snap.value ? Math.round(x / 16) * 16 : Math.round(x))

  function move(positions: { id: string; x: number; y: number }[]) {
    change(() => {
      for (const p of positions) {
        const n = drawing.value.nodes.find((n) => n.id === p.id)

        if (n) {
          n.x = round(p.x)
          n.y = round(p.y)
          constrain(n)
        }
      }
    })
    selected.value = positions.map((p) => p.id)
  }

  function add(kind: Kind, x: number, y: number) {
    if (kind === '连接线') {
      tool.value = 'connect'
      selected.value = []
      return
    }

    const item = symbol(kind, round(x), round(y))
    constrain(item)
    change(() => drawing.value.nodes.push(item))
    tool.value = 'select'
    selected.value = [item.id]
  }

  function pick(id: string, multi = false) {
    if (!edit.value) return

    const d = drawing.value,
      n = d.nodes.find((n) => n.id === id)

    if (tool.value === 'connect') {
      if (!n) {
        selected.value = []
        return
      }

      const a = node.value

      if (!a) {
        selected.value = [id]
        return
      }

      if (a === n) return

      if (d.wires.some((w) => [w.from, w.to].includes(id) && [w.from, w.to].includes(a.id))) {
        ElMessage.info('图元已连接')
        return
      }

      const horizontal =
        a.kind !== '母线' && n.kind !== '母线' && Math.abs(a.x - n.x) > Math.abs(a.y - n.y)
      const bus = [a, n].find((s) => s.kind === '母线')
      const tap = bus ? Math.max(-0.5, Math.min(0.5, ((bus === n ? a : n).x - bus.x) / bus.w)) : 0
      change(() =>
        d.wires.push({ id: uid(), from: a.id, to: id, tone: bus?.tone ?? a.tone, tap, horizontal }),
      )
      tool.value = 'select'
      selected.value = [id]
      return
    }

    const ids = n?.group ? d.nodes.filter((m) => m.group === n.group).map((m) => m.id) : [id]

    selected.value = !id
      ? []
      : multi && n
        ? [
            ...selected.value.filter((k) => !ids.includes(k)),
            ...ids.filter((k) => !selected.value.includes(k)),
          ]
        : ids
  }

  watch(tool, (t) => {
    if (t === 'connect') selected.value = []
  })
  return {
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
  }
}

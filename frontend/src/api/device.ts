import { ApiError, requestResponse } from './http'
import { toRaw } from 'vue'
import type { DeviceNode } from '@/types/domain'
import type {
  EngineeringRecord,
  Page,
  Binding,
  Channel,
  Point,
  PointType,
  ImportJob,
  ImportEntry,
  Finding,
  StationImportInspection,
} from '@/types/engineering'

let revision = '',
  sessionEpoch = 0
const revisions = new WeakMap<object, string>()
const warnings = new WeakMap<object, Finding[]>()

export const revisionOf = (value: object) => revisions.get(toRaw(value)) ?? ''

export const warningsOf = (value: object) => warnings.get(toRaw(value)) ?? []

async function call<T>(path: string, body?: object | FormData): Promise<T> {
  const owner = sessionEpoch
  const result = await requestResponse<T>(path, body)
  if (owner !== sessionEpoch) throw new Error('账号已切换，请重新加载')

  if (result.data && typeof result.data === 'object' && Array.isArray(result.meta.warnings))
    warnings.set(result.data, result.meta.warnings as Finding[])

  if (result.meta.config_revision !== undefined) {
    revision = result.meta.config_revision
    const data = result.data

    if (data && typeof data === 'object') {
      revisions.set(data, revision)

      if ('items' in data && Array.isArray(data.items))
        for (const row of data.items)
          if (row && typeof row === 'object') revisions.set(row, revision)
    }
  }

  return result.data
}

function normalizeFlags(body: object): object {
  const flags = new Set(['enabled', 'can_collect', 'can_control', 'can_forward', 'soe', 'invert'])
  return Object.fromEntries(
    Object.entries(body).map(([key, value]) => [
      key,
      flags.has(key)
        ? Boolean(value)
        : value && typeof value === 'object' && !Array.isArray(value)
          ? normalizeFlags(value)
          : value,
    ]),
  )
}

export const engineeringRevision = () => revision

export function clearEngineeringSession() {
  sessionEpoch++
  revision = ''
}

async function write<T>(path: string, body: object, expected: string = revision) {
  if (!expected) throw new Error('请重新加载配置后再保存')
  return call<T>(path, { expected_config_revision: expected, ...normalizeFlags(body) })
}

export const stableId = (prefix: string) => `${prefix}-${crypto.randomUUID()}`

export const nodeIcon = (kind: string) =>
  ({ station: 'building-2', unit: 'boxes', device: 'cpu', component: 'battery' })[kind] ??
  'hard-drive'

async function allPages<T>(path: string, body: object = {}): Promise<Page<T>> {
  const items: T[] = []

  for (let page = 1; page <= 500; page++) {
    const result = await call<Page<T>>(path, { ...body, page, page_size: 200 })
    items.push(...result.items)
    if (page * 200 >= result.total) return { ...result, items }
    if (!result.items.length) throw new Error('分页结果已变化，请重新加载')
  }

  throw new Error('结果过多，请缩小查询范围')
}

type TreeRow = Pick<
  EngineeringRecord,
  'device_id' | 'parent_device_id' | 'name' | 'code' | 'node_kind'
> & {
  child_count: number
  has_children: boolean
}

const treePageSize = 500

const treePage = (page: number, fields: object) =>
  call<Page<TreeRow>>('/api/devices/tree', { ...fields, page, page_size: treePageSize })

function deviceNode(row: TreeRow): DeviceNode & { children: DeviceNode[] } {
  return {
    id: row.device_id,
    name: row.name,
    code: row.code,
    kind: row.node_kind,
    icon: nodeIcon(row.node_kind),
    isDevice: row.node_kind === 'device',
    count: row.child_count,
    children: [],
  }
}

async function loadTreeLevel(parentId?: string): Promise<DeviceNode[]> {
  const nodes: DeviceNode[] = []

  for (let page = 1; ; page++) {
    const result = await treePage(page, parentId ? { parent_device_id: parentId } : {})

    for (const row of result.items) {
      const node = deviceNode(row)
      if (row.has_children) node.children = await loadTreeLevel(node.id)
      nodes.push(node)
    }

    if (page * treePageSize >= result.total) return nodes
    if (!result.items.length) throw new Error('设备树已变化，请重新加载')
  }
}

export const deviceApi = {
  configuration: () =>
    call<{ station_device_id: string; config_revision: string }>(
      '/api/device-management/configuration',
    ),

  capabilities: () =>
    call<{
      protocols: string[]
      import_formats: string[]
      supported_point_types: PointType[]
      max_upload_bytes: number
    }>('/api/device-management/capabilities'),

  async tree(): Promise<DeviceNode[]> {
    const roots: DeviceNode[] = []
    const nodes = new Map<string, ReturnType<typeof deviceNode>>()
    let result: Page<TreeRow>

    try {
      result = await treePage(1, { recursive: true })
    } catch (error) {
      // 前端更新后可能仍在使用尚未重启的 Web 后端。
      if (
        error instanceof ApiError &&
        error.status === 400 &&
        error.reason === 'unknown_field' &&
        Array.isArray(error.details) &&
        error.details.some((detail) => detail?.field === 'recursive')
      )
        return loadTreeLevel()

      throw error
    }

    const treeRevision = revisionOf(result)

    for (let page = 1; ; page++) {
      if (page > 1) result = await treePage(page, { recursive: true })
      if (treeRevision !== revisionOf(result)) throw new Error('设备树已变化，请重新加载')

      for (const row of result.items) {
        const node = deviceNode(row)

        if (row.node_kind === 'station') roots.push(node)
        else {
          const parent = nodes.get(row.parent_device_id)
          if (!parent) throw new Error('设备树缺少父节点，请重新加载')

          parent.children.push(node)
        }

        nodes.set(node.id, node)
      }

      if (page * treePageSize >= result.total) return roots
      if (!result.items.length) throw new Error('设备树已变化，请重新加载')
    }
  },

  list: (filters = {}, page = 1, page_size = 200) =>
    call<Page<EngineeringRecord>>('/api/devices/list', { filters, page, page_size }),

  detail: (device_id: string) =>
    call<
      EngineeringRecord & {
        ancestors: EngineeringRecord[]
        source_device: EngineeringRecord | null
      }
    >('/api/devices/detail', { device_id }),

  create: (device_id: string, fields: object, expected?: string) =>
    write<EngineeringRecord>('/api/devices/create', { device_id, fields }, expected),

  update: (device_id: string, fields: object, expected?: string) =>
    write<EngineeringRecord>('/api/devices/update', { device_id, fields }, expected),

  remove: (device_id: string, expected?: string) =>
    write('/api/devices/delete', { device_id }, expected),

  clearStation: (
    device_id: string,
    confirmation_code: string,
    station_code: string,
    station_name: string,
    expected: string,
  ) =>
    write<{ station_device_id: string; station_code: string; station_name: string }>(
      '/api/device-management/clear',
      { device_id, confirmation_code, station_code, station_name },
      expected,
    ),

  allDevices: () => allPages<EngineeringRecord>('/api/devices/list'),

  types: () => allPages<Record<string, unknown>>('/api/device-types/list'),

  templates: () => allPages<Record<string, unknown>>('/api/device-templates/list'),

  applyTemplate: (body: object, expected?: string) =>
    write('/api/device-templates/apply', body, expected),

  channels: () => allPages<Channel>('/api/channels/list'),

  createChannel: (channel_id: string, fields: object, expected?: string) =>
    write<Channel>('/api/channels/create', { channel_id, fields }, expected),

  updateChannel: (channel_id: string, fields: object, expected?: string) =>
    write<Channel>('/api/channels/update', { channel_id, fields }, expected),

  removeChannel: (channel_id: string, expected?: string) =>
    write('/api/channels/delete', { channel_id }, expected),

  bindings: (device_id: string) => allPages<Binding>('/api/bindings/list', { device_id }),

  createBinding: (device_id: string, binding_id: string, fields: object, expected?: string) =>
    write<Binding>('/api/bindings/create', { device_id, binding_id, fields }, expected),

  updateBinding: (device_id: string, binding_id: string, fields: object, expected?: string) =>
    write<Binding>('/api/bindings/update', { device_id, binding_id, fields }, expected),

  removeBinding: (device_id: string, binding_id: string, expected?: string) =>
    write('/api/bindings/delete', { device_id, binding_id }, expected),

  points: (device_id: string, point_type: PointType, page = 1, filters = {}) =>
    call<Page<Point>>('/api/points/list', { device_id, point_type, page, page_size: 200, filters }),

  inherent: (device_id: string, point_type: PointType) =>
    allPages<Record<string, unknown>>('/api/inherent-points/list', {
      device_id,
      filters: { point_type },
    }),

  savePoint: (
    device_id: string,
    point_type: PointType,
    point_id: string,
    fields: object,
    create = false,
    expected?: string,
  ) =>
    write<Point>(
      `/api/points/${create ? 'create' : 'update'}`,
      { device_id, point_type, point_id, fields },
      expected,
    ),

  removePoint: (device_id: string, point_type: PointType, point_id: string, expected?: string) =>
    write('/api/points/delete', { device_id, point_type, point_id }, expected),

  imports: (device_id: string) =>
    call<Page<ImportJob>>('/api/point-imports/list', { device_id, page_size: 200 }),

  importDetail: (import_job_id: string) =>
    call<ImportJob>('/api/point-imports/detail', { import_job_id }),

  importRows: (import_job_id: string, page = 1) =>
    call<Page<ImportEntry>>('/api/point-imports/rows', { import_job_id, page, page_size: 200 }),

  upload: (file: File, metadata: object, station = false) => {
    const body = new FormData()
    body.append('file', file)
    body.append('metadata', JSON.stringify(metadata))
    return call<ImportJob>(
      station ? '/api/station-imports/create' : '/api/point-imports/create',
      body,
    )
  },

  inspectStationPackage: (file: File) => {
    const body = new FormData()
    body.append('file', file)
    body.append('metadata', '{}')
    return call<StationImportInspection>('/api/station-imports/inspect', body)
  },

  updateImportRow: (body: object) => call<ImportJob>('/api/point-imports/update-row', body),

  validateImport: (import_job_id: string, expected_preview_hash: string) =>
    call<ImportJob>('/api/point-imports/validate', { import_job_id, expected_preview_hash }),

  applyImport: (import_job_id: string, expected_preview_hash: string, expected?: string) =>
    write(
      '/api/point-imports/apply',
      { import_job_id, expected_preview_hash, mode: 'merge' },
      expected,
    ),

  validate: (device_id: string) =>
    write<{ valid: boolean; issues: Finding[] }>('/api/device-management/validate', { device_id }),
}

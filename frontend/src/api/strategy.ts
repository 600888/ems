import { ApiError, requestResponse } from './http'
import { sources } from '@/domain/strategy'
import type { StrategyService, Workspace } from '@/types/strategy'

function validPowerData({ power, settings }: Workspace) {
  // 现有站端仅返回需量控制和防逆流，两者不依赖扩展数据。
  if (power == null) return true

  return (
    Array.isArray(power.grid) &&
    Array.isArray(power.soc) &&
    Array.isArray(power.units) &&
    Array.isArray(power.meters) &&
    Array.isArray(power.devices) &&
    power.devices.every((device) => Array.isArray(device?.ports)) &&
    !!power.loads &&
    Object.values(power.loads).every(Array.isArray) &&
    !!power.peers &&
    Array.isArray(power.events?.di) &&
    Array.isArray(power.events?.fault) &&
    (!settings.overload || Array.isArray(settings.overload.others))
  )
}

function validWorkspace(w: Workspace) {
  if (!w?.domain || !w.zone || !Number.isFinite(w.time)) return false

  try {
    new Intl.DateTimeFormat('en', { timeZone: w.zone }).format(w.time)
  } catch {
    return false
  }

  const controls = [...sources.local, ...sources.remote]
  return (
    Array.isArray(w.domains) &&
    w.domains.some((d) => d?.value === w.domain) &&
    (w.control === null || controls.includes(w.control)) &&
    controls.every((k) => typeof w.ready?.[k] === 'boolean') &&
    typeof w.canConfigure === 'boolean' &&
    typeof w.canControl === 'boolean' &&
    Array.isArray(w.platforms) &&
    (['plan', 'manual', 'agc', 'avc', 'dispatch', 'vpp', 'demand', 'export'] as const).every(
      (k) => w.settings?.[k],
    ) &&
    Array.isArray(w.settings.plan.periods) &&
    validPowerData(w) &&
    (['manual', 'agc', 'avc', 'demand', 'dispatch'] as const).every((k) =>
      Array.isArray(w.channels?.[k]),
    ) &&
    (['manual', 'agc', 'avc', 'demand', 'export'] as const).every((k) =>
      Array.isArray(w.trends?.[k]),
    ) &&
    (['agc', 'avc', 'schedule', 'dispatch', 'vpp'] as const).every(
      (k) => Array.isArray(w.records?.[k]?.headers) && Array.isArray(w.records[k].rows),
    )
  )
}

async function call(
  path: string,
  body: { domain?: string } & Record<string, unknown>,
  signal?: AbortSignal,
) {
  const { data, meta } = await requestResponse<Workspace>('/api/strategy/' + path, body, { signal })
  if (
    !validWorkspace(data) ||
    (body.domain && data.domain !== body.domain) ||
    typeof meta.config_revision !== 'string' ||
    !meta.config_revision
  )
    throw new ApiError(
      502,
      'invalid_strategy',
      '策略服务响应不完整或调度域不匹配',
      path === 'query' ? 'NotApplicable' : 'Unknown',
    )

  return { workspace: data, revision: meta.config_revision }
}

export const strategyApi: StrategyService = {
  load: (domain, signal) => call('query', { domain: domain || undefined }, signal),

  submit: ({ workspace, revision }, change) =>
    call(change.kind, {
      domain: workspace.domain,
      config_revision: revision,
      expected_control: workspace.control,
      request_id: crypto.randomUUID(),
      ...change,
    }),
}

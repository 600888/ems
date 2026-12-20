export class ApiError extends Error {
  constructor(
    public status: number,
    public reason: string,
    message: string,
    public effect = 'NotApplied',
    public retryAfter = 0,
    public details: unknown = undefined,
  ) {
    super(message)
    this.name = 'ApiError'
  }
}

let csrfToken = ''

const reasonMessages: Record<string, string> = {
  wiring_not_found: '图纸已删除，请重新选择。',
  wiring_name_conflict: '站内已有同名图纸，请修改图名。',
  wiring_id_conflict: '该图纸已存在，请刷新后核对或另存。',
  wiring_invalid: '图纸校验未通过，请检查标出的问题。',
  wiring_document_corrupt: '图纸数据异常，请联系管理员检查数据库。',
  wiring_unavailable: '图纸服务未就绪，请检查 Web 数据库。',
  json_size: '图纸请求超过 1 MiB，请减小图纸规模。',
  strategy_unavailable: '策略服务未就绪，请检查数据库及进程状态。',
  strategy_point_reserved: '该遥调点已由策略进程管理，请通过策略配置提交目标。',
  strategy_not_ready: '控制条件尚未满足，请核实实时点、授权、保护参数和未决命令。',
  strategy_command_pending: '上一条指令仍在核验，请稍后重新读取。',
  strategy_channel_unbound: '请先在策略进程绑定调度通道。',
  active_channel_change: '请先将控制权切换到其他来源，再更换接管中的通道或平台。',
  manual_outside_limits: '手动目标超出当前设备或并网保护允许的功率范围。',
  invalid_manual_duration: '请选择有效控制范围，手动时长应为 1 至 1440 分钟。',
  incompatible_protections: '防逆流购电下限不能高于需量或瞬时购电上限。',
  invalid_demand: '请核对电表、窗口和需量参数，固定窗口应能整分一天。',
  invalid_export: '防逆流超时不能短于控制周期。',
  power_meter_unbound: '所选电表与并网点绑定不一致。',
  phase_control_unavailable: '当前调度域仅支持总有功控制。',
  invalid_power_limits: '请检查取电上限、馈网上限和额定功率。',
  rated_power_required: '请先绑定额定有功功率。',
  invalid_parallel_binding: '请核对全部并联变压器电表和分配比例。',
  invalid_overload: '请检查各变压器容量和折算系数。',
  invalid_backup: '请核对备电参数，备电保护值不能高于并网 SOC 上限。',
  invalid_soc_settings: '请检查 SOC 上下限、保护和恢复值。',
  soc_recharge_unbound: '请先绑定 SOC 主动补电功率。',
  di_unbound: '当前调度域未绑定急停输入。',
  di_wiring_mismatch: '急停触点和动作须与现场接线一致，信号解除后需人工接管。',
  invalid_loss_settings: '请核对通信超时、窗口、次数与降功率用时。',
  loss_source_unbound: '未绑定相应调度通道或通信状态点。',
  unsupported_loss_action: '该通道不支持所选异常响应方式。',
  strategy_reason_required: '请填写变更原因。',
  pv_control_unavailable: '当前站未绑定可验收的光伏限发能力。',
  unsupported_strategy_zone: '当前策略支持 Asia/Shanghai 和 UTC 时区。',
  string_required: '请求缺少字符串字段或字段类型不正确',
  origin_not_allowed: '请求来源与后端配置不一致，请检查 Web 的 allowed_origins。',
  config_revision_mismatch: '配置已被其他操作修改，请重新加载后再保存。',
  realtime_service_unavailable: '实时库尚未就绪，请检查实时库及采集服务。',
  history_service_unavailable: '历史查询服务尚未配置或未就绪。',
  history_bounds: '历史查询条件超出限制：最多 6 个测点、30 天、10000 条结果。',
  history_point_type: '历史查询仅支持遥测和遥信。',
  history_scope_mismatch: '历史样本与授权设备或测点不匹配，请检查存储数据。',
  history_order_mismatch: '历史数据顺序异常，请检查存储服务。',
  invalid_history_sample: '历史样本格式不正确，请检查存储服务。',
  alarm_service_unavailable: '告警数据库尚未就绪，请检查数据库配置。',
  alarm_archive_unavailable: '告警归档库暂不可用，无法读取历史或完整详情。',
  alarm_not_found: '告警不存在或已超出当前设备范围。',
  alarm_query_budget: '告警查询超出处理上限，请缩短时间范围或检查归档积压。',
  invalid_alarm_data: '告警记录异常，请检查告警归档。',
  control_service_unavailable: '遥控、遥调服务尚未接通。',
  invalid_realtime_sample: '实时样本格式不正确，请检查采集服务。',
  device_is_referenced: '设备仍被引用，无法删除。',
  import_confirmation_required: '请先修正并确认导入行，再应用点表。',
  configuration_invalid: '配置校验未通过，请检查通道、点位和依赖关系。',
  unscoped_station_clear: '清空整站配置需要全部设备的管理权限。',
  station_clear_root_required: '清空对象必须是当前站，请刷新后重试。',
  station_clear_confirmation_mismatch: '确认编码与当前站编码不一致，请重新输入。',
  invalid_device_code: '编码仅支持字母、数字、下划线和连字符。',
}

export function setCsrfToken(value: string) {
  csrfToken = value
}

export interface ApiResponse<T> {
  data: T
  meta: { config_revision?: string; request_id?: string; [key: string]: unknown }
}

export async function requestResponse<T>(
  path: string,
  body?: object | FormData,
  options: { anonymous?: boolean; signal?: AbortSignal; timeoutMs?: number } = {},
): Promise<ApiResponse<T>> {
  const controller = new AbortController()
  const multipart = body instanceof FormData
  const timeout = window.setTimeout(
    () => controller.abort(),
    options.timeoutMs ?? (multipart ? 120000 : 12000),
  )

  const abort = () => controller.abort()

  options.signal?.addEventListener('abort', abort, { once: true })
  if (options.signal?.aborted) controller.abort()

  try {
    const response = await fetch(path, {
      method: body === undefined ? 'GET' : 'POST',
      credentials: 'same-origin',
      cache: 'no-store',
      signal: controller.signal,
      headers: {
        Accept: 'application/json',
        ...(body === undefined || multipart ? {} : { 'Content-Type': 'application/json' }),
        ...(!options.anonymous && csrfToken ? { 'X-CSRF-Token': csrfToken } : {}),
      },
      ...(body === undefined ? {} : { body: multipart ? body : JSON.stringify(body) }),
    })

    const payload = await response.json().catch(() => null)

    if (!response.ok) {
      const error = payload?.error
      const reason = error?.reason ?? 'service_unavailable'

      if (
        !options.anonymous &&
        response.status === 401 &&
        ['unauthenticated', 'session_expired'].includes(reason)
      ) {
        window.dispatchEvent(new CustomEvent('ems:session-ended', { detail: 'expired' }))
      }

      throw new ApiError(
        response.status,
        reason,
        reasonMessages[reason] ?? error?.message ?? '服务暂时不可用，请稍后重试',
        error?.effect ?? (body && response.status >= 500 ? 'Unknown' : 'NotApplied'),
        Number(response.headers.get('Retry-After') ?? 0),
        error?.details,
      )
    }

    if (!payload || !('data' in payload))
      throw new ApiError(
        502,
        'invalid_response',
        '服务响应异常，请稍后重试',
        body ? 'Unknown' : 'NotApplicable',
      )

    return { data: payload.data as T, meta: payload.meta ?? {} }
  } catch (error) {
    if (error instanceof ApiError) throw error
    if (controller.signal.aborted)
      throw new ApiError(
        504,
        'request_timeout',
        '请求超时，请检查连接后重试',
        body ? 'Unknown' : 'NotApplicable',
      )

    throw new ApiError(
      503,
      'network_unavailable',
      '无法连接服务，请检查网络后重试',
      body ? 'Unknown' : 'NotApplicable',
    )
  } finally {
    window.clearTimeout(timeout)
    options.signal?.removeEventListener('abort', abort)
  }
}

export async function request<T>(
  path: string,
  body?: object | FormData,
  options: { anonymous?: boolean; signal?: AbortSignal; timeoutMs?: number } = {},
): Promise<T> {
  return (await requestResponse<T>(path, body, options)).data
}

export function errorMessage(error: unknown) {
  if (error instanceof ApiError && Array.isArray(error.details)) {
    const reasons = error.details.flatMap((detail: unknown) => {
      if (detail && typeof detail === 'object' && 'reason' in detail) return [String(detail.reason)]
      if (
        error.reason === 'string_required' &&
        detail &&
        typeof detail === 'object' &&
        'field' in detail
      )
        return [String(detail.field)]

      return []
    })
    if (reasons.length) return `${error.message}：${reasons.slice(0, 5).join('；')}`
  }

  return error instanceof Error ? error.message : '操作失败，请稍后重试'
}

import type { PowerReadings, PowerSettings } from './power'

export type Mode = 'local' | 'remote'
export type Source = 'plan' | 'manual' | 'grid' | 'vpp' | 'dispatch'
export type Regulation = 'agc' | 'avc'
export type Protection = 'demand' | 'export'
export type StrategySection = Exclude<Source, 'grid'> | Protection | Regulation
export type Section = StrategySection | keyof PowerSettings
export type Option = { value: string; label: string }

export interface Period {
  start: number
  end: number
  power: number
}

export interface Schedule {
  enabled: boolean
  name: string
  target: 'ess' | 'pcc'
  from: string
  to: string
  repeat: string
  interpolation: 'step' | 'linear'
  periods: Period[]
}

export interface Manual {
  scope: string
  direction: 'charge' | 'idle' | 'discharge'
  power: number
  minutes: number
  reason: string
}

export interface GridControl {
  enabled: boolean
  channel: string
  target: string
  validSeconds: number
  min: number
  max: number
  heartbeat: number
}

export interface Settings extends Partial<PowerSettings> {
  plan: Schedule
  manual: Manual
  agc: GridControl
  avc: GridControl
  demand: {
    enabled: boolean
    meter: string
    limit: number
    window: number
    margin: number
    lead: number
    discharge: boolean
    instant: boolean
    cap: number
  }
  export: {
    enabled: boolean
    mode: 'zero' | 'limited'
    allowed: number
    margin: number
    hysteresis: number
    stable: number
    interval: number
    timeout: number
    charge: boolean
    pv: boolean
  }
  vpp: {
    platform: string
    target: string
    from: string
    to: string
    validSeconds: number
    heartbeat: number
  }
  dispatch: {
    channel: string
    format: 'instant' | 'schedule'
    target: string
    interpolation: string
    heartbeat: number
  }
}

export interface Sample {
  time: number
  actual: number | null
  request?: number | null
  target?: number | null
}

export interface RecordList {
  headers: string[]
  rows: string[][]
}

export interface Platform extends Option {
  protocol: string
  online: boolean
  access: 'control' | 'read' | 'expired'
  lastHeartbeat: string
  ready: boolean
}

export interface Workspace {
  power?: PowerReadings
  status?: string
  domain: string
  domains: Option[]
  station: string
  zone: string
  control: Source | null
  canConfigure: boolean
  canControl: boolean
  settings: Settings
  channels: Record<Regulation | 'dispatch' | 'demand' | 'manual', Option[]>
  platforms: Platform[]
  ready: Record<Source, boolean>
  time: number
  trends: Record<Regulation | 'manual' | 'export' | 'demand', Sample[]>
  records: Record<Regulation | 'vpp' | 'dispatch' | 'schedule', RecordList>
  budget: { used: number; lag: number; remainingSeconds: number; window: number } | null
  task: {
    operator: string
    started: number
    expires: number
    limit: number
    soc: number
    constraint: string
  } | null
}

export type Change =
  | {
      kind: 'configure'
      section: Exclude<Section, 'manual'>
      value: NonNullable<Settings[Exclude<Section, 'manual'>]>
      reason?: string
    }
  | { kind: 'control'; source: Source; reason: string; manual?: Manual; platform?: string }

export interface StrategyResult {
  workspace: Workspace
  revision: string
}

export interface StrategyService {
  load(domain: string, signal: AbortSignal): Promise<StrategyResult>
  submit(current: StrategyResult, change: Change): Promise<StrategyResult>
}

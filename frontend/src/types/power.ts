import type { Option, Protection, Sample } from './strategy'

export type PowerTab = Protection | 'limits' | 'overload' | 'backup' | 'soc' | 'di' | 'fault'
export type SocMode = 'socGrid' | 'socIsland'
export type Peer = 'dispatchLoss' | 'lcLoss' | 'loggerLoss'

export interface Limits {
  meter: string
  purchase: 'limited' | 'unlimited'
  purchaseMax: number
  feed: 'limited' | 'unlimited'
  feedMax: number
  feedUnit: 'kW' | '%'
  phase: 'total' | 'phase'
  external: boolean
  externalKw: number
}

export interface Transformer {
  meter: string
  capacity: number
  factor: number
}

export interface Overload extends Transformer {
  enabled: boolean
  parallel: boolean
  others: Transformer[]
  dynamic: boolean
}

export interface Backup {
  enabled: boolean
  reserve: number
  trigger: number
  power: number
  priority: number
}

export interface Soc {
  balance: boolean
  sync: boolean
  min: number
  max: number
  lowWarn: number
  lowReset: number
  lowStop: number
  lowResume: number
  highWarn: number
  highReset: number
  highStop: number
  highResume: number
  recharge: number
}

export interface Emergency {
  enabled: boolean
  device: string
  port: string
  contact: 'open' | 'closed'
  mode: 'stop' | 'trip'
  restart: 'manual' | 'auto'
}

export interface Loss {
  enabled: boolean
  timeout: number
  window: number
  count: number
  action: 'zero' | 'hold' | 'stop'
  ramp: number
}

export interface PowerSettings {
  limits: Limits
  overload: Overload
  backup: Backup
  socGrid: Soc
  socIsland: Soc
  di: Emergency
  dispatchLoss: Loss
  lcLoss: Loss
  loggerLoss: Loss
}

export interface PowerEvent {
  time: number
  object: string
  event: string
  action: string
  result: string
}

export interface PowerReadings {
  capabilities?: Record<Peer, boolean> & { gridMeter: string; socRecharge: boolean }
  gridConnected: boolean | null
  meters: Option[]
  devices: (Option & { ports: string[] })[]
  ratedKw: number | null
  grid: Sample[]
  loads: Record<string, Sample[]>
  soc: Sample[]
  units: { label: string; soc: number | null }[]
  rechargePower: number | null
  emergency: {
    contact: 'open' | 'closed' | null
    triggered: boolean | null
    inverter: string
    battery: string
    time: number
  } | null
  peers: Partial<Record<Peer, { online: boolean; delay: number | null; count: number | null }>>
  events: { di: PowerEvent[]; fault: PowerEvent[] }
}

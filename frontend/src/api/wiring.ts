import { requestResponse } from './http'
import type { DrawingDocument } from '@/domain/wiring'

export interface WiringIssue {
  severity: 'warning' | 'error'
  reason: string
  path: string
  node_id?: string
  wire_id?: string
}

export interface WiringSummary {
  drawing_id: string
  name: string
  updated_at: string
}

interface Station {
  station_device_id: string
  can_edit: boolean
}

export interface WiringDetail extends Station {
  document: DrawingDocument
  updated_at: string
  edit_token: string | null
  issues: WiringIssue[]
}

interface WiringList extends Station {
  items: WiringSummary[]
  total: number
  page: number
  page_size: number
}

export const wiringApi = {
  list: (page = 1) => requestResponse<WiringList>('/api/wiring/list', { page, page_size: 100 }),

  detail: (drawing_id: string) =>
    requestResponse<WiringDetail>('/api/wiring/detail', { drawing_id }),

  validate: (document: DrawingDocument, expected_config_revision: string) =>
    requestResponse<{ valid: boolean; issues: WiringIssue[] }>('/api/wiring/validate', {
      document,
      expected_config_revision,
    }),

  save: (
    document: DrawingDocument,
    expected_config_revision: string,
    expected_edit_token?: string,
  ) =>
    requestResponse<WiringDetail>('/api/wiring/save', {
      document,
      expected_config_revision,
      expected_edit_token,
    }),

  delete: (drawing_id: string, expected_edit_token: string) =>
    requestResponse<{ drawing_id: string; deleted: boolean }>('/api/wiring/delete', {
      drawing_id,
      expected_edit_token,
    }),
}

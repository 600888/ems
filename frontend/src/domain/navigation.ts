/** 后台主导航（画板 01–08 共用） */
export interface NavItem {
  key: string
  label: string
  icon: string
  to?: string
  disabled?: boolean
}

export const adminNav: NavItem[] = [
  { key: 'devices', label: '设备管理', icon: 'hard-drive', to: '/admin/devices' },
  { key: 'comm', label: '通信配置', icon: 'network', to: '/admin/channels' },
  { key: 'models', label: '型号与点表', icon: 'layers', to: '/admin/templates' },
  { key: 'alarm', label: '告警规则', icon: 'bell-ring' },
  { key: 'users', label: '用户与权限', icon: 'users', to: '/admin/users' },
  { key: 'audit', label: '审计日志', icon: 'scroll-text', to: '/admin/audit' },
  { key: 'system', label: '系统指标', icon: 'settings', to: '/admin/system' },
]

/** 前台运行模块导航（画板 10–15 共用） */
export const monitorNav: NavItem[] = [
  { key: 'dashboard', label: '运行概览', icon: 'layout-dashboard', to: '/monitor/dashboard' },
  { key: 'wiring', label: '主接线图', icon: 'network', to: '/monitor/wiring' },
  { key: 'monitor', label: '设备监视', icon: 'monitor', to: '/monitor/overview' },
  { key: 'energy', label: '能量管理', icon: 'workflow', to: '/monitor/strategy' },
  { key: 'power', label: '功率控制', icon: 'sliders-horizontal', to: '/monitor/power' },
  { key: 'alarm', label: '告警中心', icon: 'bell-ring', to: '/alarms' },
  { key: 'history', label: '历史数据', icon: 'chart-no-axes-combined', to: '/history' },
]

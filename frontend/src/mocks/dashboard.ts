import { branches, chartSeries, type Readings } from '@/domain/dashboard'

export type Mode = 'live' | 'noon' | 'evening'

export function preview(mode: Exclude<Mode, 'live'>, hours: number) {
  const noon = mode === 'noon'
  const end = Date.parse('2026-10-27T' + (noon ? '13' : '17') + ':30:00+08:00')

  const readings: Readings = {
    installed: 10,
    peak: 6.82,
    soh: 98.6,
    ...(noon
      ? {
          pv: 8.6,
          grid: -1.6,
          storage: -2.4,
          load: 4.6,
          voltage: 10.26,
          frequency: 50.01,
          soc: 72.5,
          availableCharge: 4.2,
          availableDischarge: 15,
          generation: 39.3,
          consumption: 54.12,
          charge: 16,
          discharge: 6,
          purchase: 33.47,
          feed: 8.65,
        }
      : {
          pv: 0.6,
          grid: 1.8,
          storage: 3.2,
          load: 5.6,
          voltage: 10.19,
          frequency: 49.99,
          soc: 70.8,
          availableCharge: 4.6,
          availableDischarge: 14.6,
          generation: 59.78,
          consumption: 76.49,
          charge: 17.2,
          discharge: 7.6,
          purchase: 37.88,
          feed: 11.57,
        }),
  }

  const timestamps = Array.from(
    { length: hours * 12 + 1 },
    (_, i) => end - (hours * 12 - i) * 300000,
  )

  const points = timestamps.map((timestamp) => {
    const t = (timestamp / 3600000 + 8) % 24
    const i = Math.round(t * 12)

    const profile = (v: number[]) => {
      const n = Math.floor(t)
      return v[n] + (v[n + 1] - v[n]) * (t - n)
    }

    const pv =
      t <= 6 || t >= 18
        ? 0
        : Math.max(
            0,
            profile([
              0, 0, 0, 0, 0, 0, 0, 0.68, 2.5, 4.78, 6.33, 8.05, 9.18, 8.9, 8.32, 6.5, 4.2, 1.2, 0,
            ]) +
              0.15 * Math.sin(0.79 * i) -
              1.5 * Math.exp(-(((t - 10.4) / 0.17) ** 2)),
          )

    const load =
      profile([
        3.1, 2.8, 2.55, 2.8, 2.45, 2.6, 3.12, 4.25, 5.62, 6.2, 5.85, 5.6, 4.22, 4.4, 5, 5.72, 6.18,
        5.6, 5.6, 5.7, 5.4, 4, 3.6, 3.2, 3.1,
      ]) +
      0.16 * Math.sin(0.67 * i) +
      0.12 * Math.cos(2.81 * i)

    const storage =
      t < 5 ? -2 : t < 8 ? 0 : t < 11 ? 2 : t < 14 ? -2.4 : t < 17 ? 0 : t < 21 ? 3.2 : 0
    return { pv, load, storage, grid: load - pv - storage }
  })

  const series = branches.map((key) =>
    chartSeries(
      key,
      timestamps,
      points.map((p, i) => (i === points.length - 1 ? readings[key]! : Number(p[key].toFixed(2)))),
    ),
  )

  const alarms = [
    {
      alarm_id: 'a',
      severity: 'warning',
      name: '电池簇单体压差偏高',
      device_name: '储能单元 02 / BMS-02',
      occurred_at_ms: Date.parse('2026-10-27T13:24:18+08:00'),
    },
    {
      alarm_id: 'b',
      severity: 'info',
      name: '逆变器散热风扇转速偏低',
      device_name: '光伏区 01 / INV-03',
      occurred_at_ms: Date.parse('2026-10-27T12:48:06+08:00'),
    },
    {
      alarm_id: 'c',
      severity: 'info',
      name: '电表通信延时',
      device_name: '并网点 01 / 电表 02',
      occurred_at_ms: Date.parse('2026-10-27T11:35:42+08:00'),
    },
  ] as const

  return { readings, end, series, alarms }
}

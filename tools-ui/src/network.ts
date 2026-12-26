export type Times = (number | null)[]
export interface Ping {address: string, times: Times}

export function pingSummary(times: Times): {lost: number, low: number, middle: number, high: number} {
  const good = times.filter((time): time is number => time !== null)
  if (!good.length) return {lost: times.length, low: 0, middle: 0, high: 0}
  return {lost: times.length - good.length, low: Math.min(...good), middle: Math.round(good.reduce((sum, time) => sum + time, 0) / good.length), high: Math.max(...good)}
}

export const cleanHost = (text: string) => text.trim().replace(/^[a-z][a-z\d+.-]*:\/\//i, '').replace(/[/?#].*$/, '').replace(/^\[(.*)\](:\d+)?$/, '$1').replace(/^([^:]+):\d+$/, '$1')

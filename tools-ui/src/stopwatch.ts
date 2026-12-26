import type {Data} from '../../studio-ui/src/model'

export interface Watch {before: number, since: number | null, laps: number[]}
export interface Lap {index: number, time: number, total: number}

const amount = (value: unknown): value is number => typeof value === 'number' && Number.isFinite(value) && value >= 0

export function restore(saved: Data, now: number): Watch {
  const since = amount(saved.since) && saved.since <= now ? saved.since : null
  const laps = Array.isArray(saved.laps) ? (saved.laps as unknown[]).filter(amount) : []
  return {before: amount(saved.before) ? saved.before : 0, since, laps}
}

export const elapsed = (watch: Watch, now: number) => watch.before + (watch.since === null ? 0 : Math.max(0, now - watch.since))

export function toggled(watch: Watch, now: number): Watch {
  return watch.since === null ? {...watch, since: now} : {...watch, before: elapsed(watch, now), since: null}
}

export const withLap = (watch: Watch, now: number): Watch =>
  watch.since === null ? watch : {...watch, laps: [...watch.laps, elapsed(watch, now)]}

export const lapRows = (watch: Watch): Lap[] =>
  watch.laps.map((total, index) => ({index: index + 1, time: total - (watch.laps[index - 1] ?? 0), total})).reverse()

export function clock(milliseconds: number): string {
  const hundredths = Math.floor(milliseconds / 10)
  const two = (value: number) => String(value).padStart(2, '0')
  const hours = Math.floor(hundredths / 360000)
  return `${hours ? two(hours) + ':' : ''}${two(Math.floor(hundredths / 6000) % 60)}:${two(Math.floor(hundredths / 100) % 60)}.${two(hundredths % 100)}`
}

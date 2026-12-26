import {afterGap, instants, offsetAt, offsetText, wallTime} from './zone'

export type Unit = 'auto' | 's' | 'ms' | 'us' | 'ns'
export type Form = 's' | 'ms' | 'us' | 'ns' | 'iso' | 'wall' | 'date' | 'mail'
export interface Instant {nanos: bigint, form: Form, note?: 'gap' | 'overlap'}
export class TimeError extends Error { constructor(readonly code: string) { super(code) } }

const scale = {s: 1_000_000_000n, ms: 1_000_000n, us: 1000n, ns: 1n}
const farthest = 8_640_000_000_000_000n * 1_000_000n
const months = ['jan', 'feb', 'mar', 'apr', 'may', 'jun', 'jul', 'aug', 'sep', 'oct', 'nov', 'dec']

export const milliseconds = (nanos: bigint) => Number((nanos - (nanos % 1_000_000n + 1_000_000n) % 1_000_000n) / 1_000_000n)
const floored = (value: bigint, by: bigint) => (value - (value % by + by) % by) / by

interface Parts {year: number, month: number, day: number, hour?: number, minute?: number, second?: number, fraction?: string, offset?: string}

function build({year, month, day, hour = 0, minute = 0, second = 0, fraction = '', offset}: Parts, form: Form, zone: string): Instant {
  if (hour > 23 || minute > 59 || second > 59) throw new TimeError('clock')
  const wall = wallTime(year, month, day, hour, minute, second), check = new Date(wall)
  if (!Number.isFinite(wall) || check.getUTCMonth() !== month - 1 || check.getUTCDate() !== day) throw new TimeError('date')
  const extra = BigInt(fraction.slice(0, 9).padEnd(9, '0'))
  const make = (time: number, note?: Instant['note']): Instant => {
    const nanos = BigInt(time) * 1_000_000n + extra
    if (nanos > farthest || nanos < -farthest) throw new TimeError('range')
    return note ? {nanos, form, note} : {nanos, form}
  }
  if (offset !== undefined) {
    if (/^(z|utc?|gmt)$/i.test(offset)) return make(wall)
    const [, sign, hours, minutes = '00'] = /^([+-])(\d\d):?(\d\d)?$/.exec(offset)!
    if (Number(hours) > 18 || Number(minutes) > 59) throw new TimeError('offset')
    return make(wall - (sign === '-' ? -1 : 1) * (Number(hours) * 60 + Number(minutes)) * 60000)
  }
  const found = instants(wall, zone)
  if (!found.length) return make(afterGap(wall, zone), 'gap')
  return make(found[0], found.length > 1 ? 'overlap' : undefined)
}

export function readTime(source: string, zone: string, unit: Unit = 'auto'): Instant {
  const text = source.trim().replace(/^["']|["']$/g, '')
  const number = /^([+-]?)(\d+)(?:[.,](\d+))?$/.exec(text)
  if (number && !(unit === 'auto' && /^\d{1,2}\.\d{1,2}$/.test(text))) {
    const [, sign, whole, fraction = ''] = number, digits = whole.replace(/^0+(?=\d)/, '').length
    const form = unit !== 'auto' ? unit : fraction || digits <= 11 ? 's' : digits <= 14 ? 'ms' : digits <= 17 ? 'us' : 'ns'
    const part = fraction ? BigInt(fraction.slice(0, 9).padEnd(9, '0')) * scale[form] / 1_000_000_000n : 0n
    const nanos = (BigInt(whole) * scale[form] + part) * (sign === '-' ? -1n : 1n)
    if (nanos > farthest || nanos < -farthest) throw new TimeError('range')
    return {nanos, form}
  }
  const iso = /^([+-]\d{6}|\d{4})-(\d\d)-(\d\d)(?:[T ]+(\d\d):(\d\d)(?::(\d\d)(?:[.,](\d+))?)?\s*(Z|UTC|GMT|[+-]\d\d(?::?\d\d)?)?)?$/i.exec(text)
    ?? /^(\d{4})(\d\d)(\d\d)T(\d\d)(\d\d)(?:(\d\d)(?:[.,](\d+))?)?(Z|[+-]\d\d(?::?\d\d)?)?$/i.exec(text)
  if (iso) {
    const [, year, month, day, hour, minute, second, fraction, offset] = iso
    return build({year: Number(year), month: Number(month), day: Number(day), hour: Number(hour ?? 0), minute: Number(minute ?? 0), second: Number(second ?? 0), fraction, offset}, offset ? 'iso' : hour ? 'wall' : 'date', zone)
  }
  const dotted = /^(\d{1,2})[./](\d{1,2})[./](\d{4})(?:,?\s+(\d{1,2}):(\d\d)(?::(\d\d))?)?$/.exec(text)
  if (dotted) {
    if (text.includes('/')) throw new TimeError('slash')
    const [, day, month, year, hour, minute, second] = dotted
    return build({year: Number(year), month: Number(month), day: Number(day), hour: Number(hour ?? 0), minute: Number(minute ?? 0), second: Number(second ?? 0)}, hour ? 'wall' : 'date', zone)
  }
  const mail = /^(?:[a-z]{3},?\s+)?(\d{1,2})[\s-]([a-z]{3})[\s-](\d{4})\s+(\d\d):(\d\d)(?::(\d\d))?\s*(GMT|UTC?|Z|[+-]\d{4})$/i.exec(text)
  if (mail) {
    const [, day, name, year, hour, minute, second, offset] = mail, month = months.indexOf(name.toLowerCase()) + 1
    if (!month) throw new TimeError('unknown')
    return build({year: Number(year), month, day: Number(day), hour: Number(hour), minute: Number(minute), second: Number(second ?? 0), offset}, 'mail', zone)
  }
  throw new TimeError('unknown')
}

export const inUnit = (nanos: bigint, unit: Exclude<Unit, 'auto'>) => String(floored(nanos, scale[unit]))

export function isoText(nanos: bigint, zone: string): string {
  const time = milliseconds(nanos), offset = offsetAt(time, zone)
  const wall = new Date(time + offset).toISOString()
  const fraction = String((nanos % 1_000_000_000n + 1_000_000_000n) % 1_000_000_000n).padStart(9, '0').replace(/(000){1,3}$/, '')
  return wall.replace(/\.\d{3}Z$/, '') + (fraction && '.' + fraction) + (zone === 'UTC' ? 'Z' : offsetText(offset))
}

export function mailText(nanos: bigint, zone: string): string {
  const time = milliseconds(nanos), offset = offsetAt(time, zone)
  return new Date(time + offset).toUTCString().replace(/GMT$/, offsetText(offset).slice(0, 6).replace(':', ''))
}

export function weekOf(nanos: bigint, zone: string): {year: number, week: number, day: number} {
  const time = milliseconds(nanos), date = new Date(time + offsetAt(time, zone))
  const start = wallTime(date.getUTCFullYear()), today = wallTime(date.getUTCFullYear(), date.getUTCMonth() + 1, date.getUTCDate())
  const thursday = new Date(today + (4 - (date.getUTCDay() || 7)) * 86400000), year = thursday.getUTCFullYear()
  return {year, week: Math.floor((thursday.getTime() - wallTime(year)) / 604800000) + 1, day: Math.round((today - start) / 86400000) + 1}
}

import {afterGap, instants, offsetAt, wallTime} from './zone'

export const fieldNames = ['second', 'minute', 'hour', 'day', 'month', 'weekday'] as const
export type FieldName = typeof fieldNames[number]
export interface Part {from: number, to: number, step: number, all: boolean}
export interface Field {name: FieldName, text: string, parts: Part[], values: number[], any: boolean, star: boolean}
export interface Cron {fields: Record<FieldName, Field>, seconds: boolean, reboot: boolean}
export class CronError extends Error { constructor(readonly code: string, readonly field: FieldName | '' = '', readonly found = '') { super(code) } }

const limits: Record<FieldName, [number, number]> = {second: [0, 59], minute: [0, 59], hour: [0, 23], day: [1, 31], month: [1, 12], weekday: [0, 7]}
const names: Partial<Record<FieldName, string[]>> = {month: ['jan', 'feb', 'mar', 'apr', 'may', 'jun', 'jul', 'aug', 'sep', 'oct', 'nov', 'dec'], weekday: ['sun', 'mon', 'tue', 'wed', 'thu', 'fri', 'sat']}
const macros: Record<string, string> = {'@yearly': '0 0 1 1 *', '@annually': '0 0 1 1 *', '@monthly': '0 0 1 * *', '@weekly': '0 0 * * 0', '@daily': '0 0 * * *', '@midnight': '0 0 * * *', '@hourly': '0 * * * *'}

function readField(name: FieldName, source: string): Field {
  const text = source.toLowerCase(), [low, high] = limits[name], list = names[name]
  if (/[lw#]/.test(text.replace(/[a-z]{3}/g, '')) && (name === 'day' || name === 'weekday')) throw new CronError('quartz', name, source)
  const value = (item: string) => {
    const named = list?.indexOf(item) ?? -1
    if (named >= 0) return named + (name === 'month' ? 1 : 0)
    if (!/^\d{1,4}$/.test(item)) throw new CronError('value', name, item || source)
    const number = Number(item)
    if (number < low || number > high) throw new CronError('range', name, item)
    return number
  }
  const parts = text.split(',').map((item): Part => {
    if (!item) throw new CronError('empty', name, source)
    const [range, stepText, extra] = item.split('/')
    if (extra !== undefined || stepText !== undefined && !/^\d{1,4}$/.test(stepText) || stepText !== undefined && Number(stepText) < 1) throw new CronError('step', name, item)
    const step = stepText === undefined ? 1 : Number(stepText)
    if (range === '*' || range === '?') {
      if (range === '?' && name !== 'day' && name !== 'weekday') throw new CronError('value', name, item)
      return {from: low, to: name === 'weekday' ? 6 : high, step, all: true}
    }
    const [first, last, third] = range.split('-')
    if (third !== undefined || last === '') throw new CronError('value', name, item)
    const from = value(first)
    if (last === undefined) return {from, to: stepText === undefined ? from : name === 'weekday' ? 6 : high, step, all: false}
    let to = value(last)
    if (name === 'weekday' && to === 0 && from > 0) to = 7
    if (to < from) throw new CronError('order', name, item)
    return {from, to, step, all: false}
  })
  const found = new Set<number>()
  for (const {from, to, step} of parts) for (let current = from; current <= to; current += step) found.add(name === 'weekday' ? current % 7 : current)
  const values = [...found].sort((a, b) => a - b), size = name === 'weekday' ? 7 : high - low + 1
  return {name, text, parts, values, any: values.length === size, star: /^[*?]/.test(text)}
}

export function readCron(source: string): Cron {
  const text = source.trim().replace(/\s+/g, ' ')
  if (!text) throw new CronError('blank')
  if (/^@reboot$/i.test(text)) return {fields: readCron('* * * * *').fields, seconds: false, reboot: true}
  if (text.startsWith('@')) {
    const macro = macros[text.toLowerCase()]
    if (!macro) throw new CronError('macro', '', text)
    return readCron(macro)
  }
  const items = text.split(' ')
  if (items.length < 5 || items.length > 6) throw new CronError(items.length === 7 ? 'year' : 'count', '', String(items.length))
  const seconds = items.length === 6, all = seconds ? items : ['0', ...items]
  return {fields: Object.fromEntries(fieldNames.map((name, index) => [name, readField(name, all[index])])) as Record<FieldName, Field>, seconds, reboot: false}
}

export function dayMatches({fields: {day, weekday}}: Cron, date: number, week: number): boolean {
  const byDay = day.values.includes(date), byWeek = weekday.values.includes(week)
  return day.star || weekday.star ? byDay && byWeek : byDay || byWeek
}

export interface Run {time: number, note?: 'repeat'}
export interface Runs {runs: Run[], skipped: number[], ended: boolean}

export function nextRuns(cron: Cron, after: number, zone: string, count = 10): Runs {
  const {second, minute, hour, month} = cron.fields
  const result: Runs = {runs: [], skipped: [], ended: false}
  if (cron.reboot) return result
  const start = new Date(after + offsetAt(after, zone)), firstDay = wallTime(start.getUTCFullYear(), start.getUTCMonth() + 1, start.getUTCDate())
  const often = hour.star
  for (let index = 0; index < 366 * 60; ++index) {
    const day = firstDay + index * 86400000, date = new Date(day)
    if (!month.values.includes(date.getUTCMonth() + 1)) {
      index += Math.max(0, new Date(Date.UTC(date.getUTCFullYear(), date.getUTCMonth() + 1, 0)).getUTCDate() - date.getUTCDate())
      continue
    }
    if (!dayMatches(cron, date.getUTCDate(), date.getUTCDay())) continue
    const change = offsetAt(day - 50400000, zone) !== offsetAt(day + 136800000, zone)
    const fixed = change ? 0 : offsetAt(day + 43200000, zone)
    const today: Run[] = []
    let blocked = 0
    hours: for (const hours of hour.values) {
      if (day + (hours + 1) * 3600000 - (change ? offsetAt(day - 50400000, zone) - 7200000 : fixed) <= after) continue
      for (const minutes of minute.values) for (const seconds of second.values) {
        const wall = day + ((hours * 60 + minutes) * 60 + seconds) * 1000
        const found = change ? instants(wall, zone) : [wall - fixed]
        if (!found.length) {
          if (!often && afterGap(wall, zone) > after && blocked < 3) { ++blocked; result.skipped.push(wall) }
          continue
        }
        for (const [position, time] of found.entries()) if (time > after && (!position || often)) today.push(position ? {time, note: 'repeat'} : {time})
        if (!change && result.runs.length + today.length >= count) break hours
      }
      if (result.runs.length + today.length >= count) break
    }
    result.runs.push(...today.sort((a, b) => a.time - b.time))
    if (result.runs.length >= count) {
      result.runs.length = count
      const last = result.runs[count - 1].time
      result.skipped = result.skipped.filter(wall => afterGap(wall, zone) < last)
      return result
    }
  }
  result.ended = true
  return result
}

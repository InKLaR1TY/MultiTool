import {parts, nameOf} from './filenames'
import type {FileItem} from './rename'

export type DateMode = 'set' | 'shift' | 'taken' | 'name'
export const kinds = ['modified', 'created', 'accessed'] as const
export type DateKind = typeof kinds[number]
export interface Found {date: [number, number, number], time?: [number, number, number]}
export interface NewDates {times: Partial<Record<DateKind, number>>, problem: '' | 'nodate' | 'range'}
const earliest = Date.UTC(1601, 0, 2), latest = Date.UTC(9999, 0, 1)

const valid = ([year, month, day]: number[]) => {
  const date = new Date(year, month - 1, day)
  return year >= 1900 && year <= 2200 && date.getMonth() === month - 1 && date.getDate() === day
}

export function nameDate(name: string): Found | undefined {
  const {stem} = parts(name)
  const time = '(?:[ _T.,-]*(?:at |в )?([01]\\d|2[0-3])([-_.:h]?)([0-5]\\d)(?:\\N([0-5]\\d))?(?!\\d))?'
  for (const [pattern, order, mark] of [
    ['(?<!\\d)(\\d{4})([-_. ]?)(\\d{2})\\2(\\d{2})(?:(?!\\d)|(?=[01]\\d{5}(?!\\d)|2[0-3]\\d{4}(?!\\d)))', [1, 3, 4], 6], ['(?<!\\d)(\\d{2})([-_.])(\\d{2})\\2(\\d{4})(?!\\d)', [4, 3, 1], 6]
  ] as [string, number[], number][]) {
    for (const found of stem.matchAll(new RegExp(pattern + time.replace('\\N', '\\' + mark), 'g'))) {
      const date = order.map(index => Number(found[index])) as Found['date']
      if (valid(date)) return {date, time: found[5] === undefined ? undefined : [Number(found[5]), Number(found[7]), Number(found[8] ?? 0)]}
    }
  }
  return undefined
}

export function newDates(item: FileItem, mode: DateMode, chosen: DateKind[], value: {set?: number, shift: {days: number, hours: number, minutes: number}}): NewDates {
  const times: NewDates['times'] = {}
  const found = mode === 'name' ? nameDate(nameOf(item.path)) : undefined
  for (const kind of chosen) {
    let next: number | undefined
    if (mode === 'set') next = value.set
    else if (mode === 'taken') next = item.taken ? new Date(item.taken).getTime() : undefined
    else if (mode === 'shift') {
      const date = new Date(item[kind])
      date.setDate(date.getDate() + value.shift.days)
      next = date.getTime() + (value.shift.hours * 60 + value.shift.minutes) * 60000
    } else if (found) {
      const old = new Date(item[kind]), [year, month, day] = found.date
      const [hour, minute, second] = found.time ?? [old.getHours(), old.getMinutes(), old.getSeconds()]
      next = new Date(year, month - 1, day, hour, minute, second).getTime()
    }
    if (next === undefined) return {times: {}, problem: 'nodate'}
    if (!(next > earliest && next < latest)) return {times: {}, problem: 'range'}
    if (next !== item[kind]) times[kind] = next
  }
  return {times, problem: ''}
}

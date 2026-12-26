export interface Day {year: number, month: number, day: number}
export interface Span {years: number, months: number, days: number}
export interface Local extends Day {hour: number, minute: number}

const length = 86400000
const utc = (year: number, month: number, day: number) => { const date = new Date(0); date.setUTCFullYear(year, month - 1, day); return date }

export const serial = ({year, month, day}: Day) => Math.round(utc(year, month, day).getTime() / length)
export function fromSerial(value: number): Day {
  const date = new Date(value * length)
  return {year: date.getUTCFullYear(), month: date.getUTCMonth() + 1, day: date.getUTCDate()}
}
export const monthLength = (year: number, month: number) => utc(year, month + 1, 0).getUTCDate()
export const weekday = (day: Day) => ((serial(day) + 3) % 7 + 7) % 7
export const write = ({year, month, day}: Day) => `${String(year).padStart(4, '0')}-${String(month).padStart(2, '0')}-${String(day).padStart(2, '0')}`

export function read(text: string): Day | undefined {
  const found = /^(\d{4})-(\d{2})-(\d{2})$/.exec(text)
  if (!found) return undefined
  const [year, month, day] = found.slice(1).map(Number)
  return year >= 1 && month >= 1 && month <= 12 && day >= 1 && day <= monthLength(year, month) ? {year, month, day} : undefined
}

export function addMonths(day: Day, months: number): Day {
  const total = day.year * 12 + day.month - 1 + months
  const year = Math.floor(total / 12), month = total - year * 12 + 1
  return {year, month, day: Math.min(day.day, monthLength(year, month))}
}

export function span(from: Day, to: Day): Span {
  let months = (to.year - from.year) * 12 + to.month - from.month
  if (serial(addMonths(from, months)) > serial(to)) --months
  return {years: Math.floor(months / 12), months: months % 12, days: serial(to) - serial(addMonths(from, months))}
}

export function workingDays(from: Day, to: Day): number {
  const start = serial(from), days = serial(to) - start
  if (days <= 0) return 0
  const first = weekday(from), rest = days % 7
  let count = Math.floor(days / 7) * 5
  for (let i = 0; i < rest; ++i) if ((first + i) % 7 < 5) ++count
  return count
}

export function addWorkingDays(from: Day, count: number): Day {
  const step = Math.sign(count)
  const weeks = Math.floor(Math.max(0, Math.abs(count) - 5) / 5)
  let place = serial(from), left = Math.abs(count)
  if (weekday(from) < 5) { place += step * weeks * 7; left -= weeks * 5 }
  while (left) {
    place += step
    if (weekday(fromSerial(place)) < 5) --left
  }
  return fromSerial(place)
}

export function shift(from: Day, by: {years?: number, months?: number, weeks?: number, days?: number, working?: number}): Day | undefined {
  const moved = addMonths(from, (by.years ?? 0) * 12 + (by.months ?? 0))
  if (moved.year < 1 || moved.year > 9999) return undefined
  const result = addWorkingDays(fromSerial(serial(moved) + (by.weeks ?? 0) * 7 + (by.days ?? 0)), by.working ?? 0)
  return result.year >= 1 && result.year <= 9999 ? result : undefined
}

export function week(day: Day): {year: number, week: number} {
  const thursday = fromSerial(serial(day) - weekday(day) + 3)
  return {year: thursday.year, week: Math.floor((serial(thursday) - serial({year: thursday.year, month: 1, day: 1})) / 7) + 1}
}

export const dayOfYear = (day: Day) => serial(day) - serial({year: day.year, month: 1, day: 1}) + 1

export function nextBirthday(birth: Day, today: Day): Day {
  const here = addMonths(birth, (today.year - birth.year) * 12)
  return serial(here) >= serial(today) ? here : addMonths(birth, (today.year - birth.year + 1) * 12)
}

const formats = new Map<string, Intl.DateTimeFormat>()
export function zoneTime(time: number, zone: string): Local {
  let format = formats.get(zone)
  if (!format) formats.set(zone, format = new Intl.DateTimeFormat('en-US', {timeZone: zone, hourCycle: 'h23', year: 'numeric', month: 'numeric', day: 'numeric', hour: 'numeric', minute: 'numeric'}))
  const parts = Object.fromEntries(format.formatToParts(time).map(part => [part.type, Number(part.value)]))
  return {year: parts.year, month: parts.month, day: parts.day, hour: parts.hour, minute: parts.minute}
}

const minutes = (local: Local) => serial(local) * 1440 + local.hour * 60 + local.minute
export const offset = (time: number, zone: string) => minutes(zoneTime(time, zone)) - Math.floor(time / 60000)

export function zoneMoment(local: Local, zone: string): number {
  const wanted = minutes(local)
  const guess = (shift: number) => (wanted - shift) * 60000
  const before = offset(guess(0) - length, zone), after = offset(guess(0) + length, zone)
  if (offset(guess(before), zone) === before) return guess(before)
  if (offset(guess(after), zone) === after) return guess(after)
  return guess(before)
}

export function offsetText(value: number): string {
  const size = Math.abs(value)
  return `UTC${value < 0 ? '−' : '+'}${Math.floor(size / 60)}${size % 60 ? ':' + String(size % 60).padStart(2, '0') : ''}`
}

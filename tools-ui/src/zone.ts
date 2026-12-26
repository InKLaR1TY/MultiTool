const formats = new Map<string, Intl.DateTimeFormat>()

export const localZone = () => Intl.DateTimeFormat().resolvedOptions().timeZone
export const zones = () => [...new Set([localZone(), 'UTC', ...Intl.supportedValuesOf('timeZone')])]

export function knownZone(zone: string): boolean {
  try {
    new Intl.DateTimeFormat('en', {timeZone: zone})
    return true
  } catch {
    return false
  }
}

export function wallTime(year: number, month = 1, day = 1, hour = 0, minute = 0, second = 0): number {
  const date = new Date(0)
  date.setUTCFullYear(year, month - 1, day)
  date.setUTCHours(hour, minute, second, 0)
  return date.getTime()
}

export function offsetAt(time: number, zone: string): number {
  if (zone === 'UTC') return 0
  let format = formats.get(zone)
  if (!format) formats.set(zone, format = new Intl.DateTimeFormat('en-US-u-ca-iso8601-nu-latn', {
    timeZone: zone, hourCycle: 'h23', era: 'short', year: 'numeric', month: 'numeric', day: 'numeric', hour: 'numeric', minute: 'numeric', second: 'numeric'
  }))
  const parts: Record<string, string> = {}
  for (const {type, value} of format.formatToParts(time)) parts[type] = value
  const year = /^b/i.test(parts.era ?? '') ? 1 - Number(parts.year) : Number(parts.year)
  return wallTime(year, Number(parts.month), Number(parts.day), Number(parts.hour), Number(parts.minute), Number(parts.second)) - Math.floor(time / 1000) * 1000
}

export function instants(wall: number, zone: string): number[] {
  const day = 86400000
  const offsets = new Set([offsetAt(wall - day, zone), offsetAt(wall + day, zone), offsetAt(wall, zone)])
  return [...offsets].map(offset => wall - offset).filter(time => offsetAt(time, zone) === wall - time).sort((a, b) => a - b)
}

export function afterGap(wall: number, zone: string): number {
  return wall - offsetAt(wall - 86400000, zone)
}

export function offsetText(offset: number): string {
  const total = Math.abs(Math.round(offset / 1000)), pad = (value: number) => String(value).padStart(2, '0')
  const seconds = total % 60
  return `${offset < 0 ? '-' : '+'}${pad(Math.floor(total / 3600))}:${pad(Math.floor(total / 60) % 60)}${seconds ? ':' + pad(seconds) : ''}`
}

export function zoneChoices(): [string, string][] {
  const local = localZone()
  return zones().map(zone => [zone, zone === local ? local.startsWith('Etc/GMT') ? 'UTC' + offsetText(offsetAt(Date.now(), zone)) : `${zone} (${offsetText(offsetAt(Date.now(), zone))})` : zone])
}

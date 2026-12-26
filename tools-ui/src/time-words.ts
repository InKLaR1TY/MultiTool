import {currentLanguage} from '../../studio-ui/src/i18n'

const units: [Intl.RelativeTimeFormatUnit, number][] = [['year', 31556952000], ['month', 2629746000], ['week', 604800000], ['day', 86400000], ['hour', 3600000], ['minute', 60000], ['second', 1000]]

export function relative(time: number, now: number): string {
  const distance = time - now, size = Math.abs(distance)
  const format = new Intl.RelativeTimeFormat(currentLanguage(), {numeric: 'auto'})
  const [unit, length] = units.find(([name, amount]) => name !== 'week' && size >= amount) ?? units.at(-1)!
  return format.format(Math.trunc(distance / length), unit)
}

const parts = ['day', 'hour', 'minute', 'second'] as const
const lengths = {day: 86400, hour: 3600, minute: 60, second: 1}

export function duration(milliseconds: number, most = 4): string {
  let rest = Math.floor(Math.abs(milliseconds) / 1000)
  const out: string[] = []
  for (const unit of parts) {
    const count = Math.floor(rest / lengths[unit])
    rest -= count * lengths[unit]
    if (count || unit === 'second' && !out.length) out.push(new Intl.NumberFormat(currentLanguage(), {style: 'unit', unit, unitDisplay: 'long'}).format(count))
  }
  return out.slice(0, most).join(' ')
}

export const moment = (time: number, zone?: string) => new Intl.DateTimeFormat(currentLanguage() === 'ru' ? 'ru-RU' : 'en-GB',
  {weekday: 'long', year: 'numeric', month: 'long', day: 'numeric', hour: '2-digit', minute: '2-digit', second: '2-digit', timeZone: zone}).format(time)

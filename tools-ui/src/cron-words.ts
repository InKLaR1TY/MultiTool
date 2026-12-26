import type {Cron, Field, FieldName} from './dev-cron'

type Language = 'ru' | 'en'
const pad = (value: number) => String(value).padStart(2, '0')
const monthsIn = ['январе', 'феврале', 'марте', 'апреле', 'мае', 'июне', 'июле', 'августе', 'сентябре', 'октябре', 'ноябре', 'декабре']
const monthsOf = ['января', 'февраля', 'марта', 'апреля', 'мая', 'июня', 'июля', 'августа', 'сентября', 'октября', 'ноября', 'декабря']
const monthsTo = ['январь', 'февраль', 'март', 'апрель', 'май', 'июнь', 'июль', 'август', 'сентябрь', 'октябрь', 'ноябрь', 'декабрь']
const daysOn = ['воскресеньям', 'понедельникам', 'вторникам', 'средам', 'четвергам', 'пятницам', 'субботам']
const daysFrom = ['воскресенья', 'понедельника', 'вторника', 'среды', 'четверга', 'пятницы', 'субботы']
const daysTo = ['воскресенье', 'понедельник', 'вторник', 'среду', 'четверг', 'пятницу', 'субботу']
const daysIs = ['воскресенье', 'понедельник', 'вторник', 'среда', 'четверг', 'пятница', 'суббота']
const daysNames = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday']
const monthNames = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December']
const units: Record<string, [string, string, string]> = {second: ['секунду', 'секунды', 'секунд'], minute: ['минуту', 'минуты', 'минут'], hour: ['час', 'часа', 'часов']}
const sizes: Partial<Record<FieldName, number>> = {second: 60, minute: 60, hour: 24}

const form = (count: number, words: readonly string[]) => words[{one: 0, few: 1}[new Intl.PluralRules('ru').select(count) as string] ?? 2]

function join(items: (string | number)[], language: Language, or = false): string {
  const list = items.map(String)
  if (list.length > 12) return `${list.slice(0, 3).join(', ')}, …, ${list.at(-1)}`
  if (list.length < 2) return list[0] ?? ''
  return `${list.slice(0, -1).join(', ')} ${language === 'ru' ? or ? 'или' : 'и' : or ? 'or' : 'and'} ${list.at(-1)}`
}

const whole = (field: Field) => {
  const [part] = field.parts, size = sizes[field.name]
  return field.any || field.parts.length > 1 || !part.all || !size || size % part.step ? 0 : part.step
}
const span = (field: Field) => {
  const [part] = field.parts
  return field.parts.length === 1 && !part.all && part.step === 1 && part.to > part.from ? part : undefined
}

function frequency(field: Field, language: Language): string | undefined {
  const step = field.any ? 1 : whole(field), name = field.name
  if (step > 1 && field.values.length > 1) return language === 'ru' ? `${form(step, ['каждую', 'каждые', 'каждые']).replace('каждую', name === 'hour' ? 'каждый' : 'каждую')} ${step} ${form(step, units[name])}` : `every ${step} ${name}s`
  if (step === 1) return language === 'ru' ? `${name === 'hour' ? 'каждый' : 'каждую'} ${units[name][0]}` : `every ${name}`
  return undefined
}

function points(field: Field, language: Language, whose: string): string {
  const range = span(field), {name, values} = field
  if (range) return language === 'ru' ? `каждую ${units[name][0]} с ${range.from}-й по ${range.to}-ю` : `every ${name} from ${range.from} to ${range.to}`
  if (language === 'ru' && name === 'second') return `${values.length === 1 ? `на ${values[0]}-й секунде` : `на секундах ${join(values, 'ru')}`}${whose}`
  if (language === 'ru') return `в ${join(values, 'ru')} ${form(values.at(-1)!, units[name])}${whose}`
  return `at ${name}${values.length > 1 ? 's' : ''} ${join(values, 'en')}${whose}`
}

function hours(field: Field, language: Language): string {
  if (field.any) return ''
  const range = span(field)
  if (range) return language === 'ru' ? `с ${pad(range.from)}:00 до ${pad(range.to)}:59` : `from ${pad(range.from)}:00 to ${pad(range.to)}:59`
  if (field.values.length === 1) return language === 'ru' ? `с ${pad(field.values[0])}:00 до ${pad(field.values[0])}:59` : `from ${pad(field.values[0])}:00 to ${pad(field.values[0])}:59`
  return language === 'ru' ? `в часы ${join(field.values, 'ru')}` : `during hours ${join(field.values, 'en')}`
}

function weekdays(field: Field, language: Language): string {
  const range = span(field)
  if (range && range.to - range.from > 1) return language === 'ru' ? `${range.from === 2 ? 'со' : 'с'} ${daysFrom[range.from % 7]} по ${daysTo[range.to % 7]}` : `${daysNames[range.from % 7]} to ${daysNames[range.to % 7]}`
  const days = [...field.values].sort((a, b) => (a || 7) - (b || 7))
  return language === 'ru' ? `по ${join(days.map(day => daysOn[day]), 'ru')}` : `on ${join(days.map(day => daysNames[day] + 's'), 'en')}`
}

function months(field: Field, language: Language): string {
  const range = span(field)
  if (range && range.to - range.from > 1) return language === 'ru' ? `с ${monthsOf[range.from - 1]} по ${monthsTo[range.to - 1]}` : `from ${monthNames[range.from - 1]} to ${monthNames[range.to - 1]}`
  return language === 'ru' ? `в ${join(field.values.map(month => monthsIn[month - 1]), 'ru')}` : `in ${join(field.values.map(month => monthNames[month - 1]), 'en')}`
}

function dates(field: Field, language: Language, every: boolean): string {
  const range = span(field), tail = every ? language === 'ru' ? ' каждого месяца' : ' of every month' : ''
  if (range) return language === 'ru' ? `${range.from === 2 ? 'со' : 'с'} ${range.from}-го по ${range.to}-е число${tail}` : `on days ${range.from} to ${range.to}${tail || ' of the month'}`
  if (language === 'en') return `on day${field.values.length > 1 ? 's' : ''} ${join(field.values, 'en')}${tail || ' of the month'}`
  return field.values.length > 6 ? `по числам ${join(field.values, 'ru')}${tail}` : `${join(field.values.map(value => value + '-го'), 'ru')} числа${tail}`
}

export function cronWords(cron: Cron, language: Language): string {
  const ru = language === 'ru', {second, minute, hour, day, month, weekday} = cron.fields
  if (cron.reboot) return ru ? 'Один раз при запуске системы' : 'Once when the system starts'
  const either = !day.star && !weekday.star
  const everyDay = either ? day.any || weekday.any : day.any && weekday.any
  let when = '', monthly = month.any ? '' : months(month, language)
  if (!everyDay) {
    if (day.any) when = weekdays(weekday, language)
    else if (weekday.any) {
      if (!month.any && day.values.length * month.values.length <= 4) {
        when = (ru ? '' : 'on ') + join(month.values.flatMap(item => day.values.map(date => `${date} ${(ru ? monthsOf : monthNames)[item - 1]}`)), language)
        monthly = ''
      } else when = dates(day, language, month.any)
    } else if (either) when = `${dates(day, language, month.any)}${ru ? ', а также ' : ' and also '}${weekdays(weekday, language)}`
    else when = `${dates(day, language, month.any)}${ru ? ', только если это ' : ', only if it is '}${join(weekday.values.map(item => (ru ? daysIs : daysNames)[item]), language, true)}`
  }
  const spread = (field: Field) => field.any || !!whole(field) && field.values.length > 1 || !!span(field)
  const calm = second.values.length === 1
  let words: string[]
  if (calm && !spread(minute) && !spread(hour) && minute.values.length * hour.values.length <= 6) {
    const seconds = second.values[0] ? ':' + pad(second.values[0]) : ''
    const times = join(hour.values.flatMap(item => minute.values.map(at => `${pad(item)}:${pad(at)}${seconds}`)), language)
    words = [`${when || (ru ? 'каждый день' : 'every day')} ${ru ? 'в' : 'at'} ${times}`]
  } else {
    const head: string[] = [], simple = calm && !second.values[0]
    if (!simple) head.push(frequency(second, language) ?? points(second, language, minute.any ? ru ? ' каждой минуты' : ' of every minute' : ''))
    const often = frequency(minute, language)
    const steps = !hour.any && frequency(hour, language)
    if (often && simple) head.push(often, hours(hour, language))
    else if (minute.any) head.push(hours(hour, language))
    else {
      const start = simple && minute.values.length === 1 && !minute.values[0]
      if (hour.any) head.push(start ? ru ? 'в начале каждого часа' : 'at the start of every hour' : points(minute, language, ru ? ' каждого часа' : ' of every hour'))
      else if (steps) head.push(steps, start ? ru ? 'в начале часа' : 'at the start of the hour' : points(minute, language, ''))
      else head.push(start ? ru ? 'в начале часа' : 'at the start of the hour' : points(minute, language, ''), hours(hour, language))
    }
    words = [...head, when]
  }
  const text = [...words, monthly].filter(Boolean).join(', ')
  return text[0].toUpperCase() + text.slice(1)
}

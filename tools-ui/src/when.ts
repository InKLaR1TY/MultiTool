export type Repeat = 'none' | 'daily' | 'weekdays' | 'weekly' | 'monthly' | 'yearly'
export interface When {date: Date, text: string, repeat: Repeat}

const start = '(?<![\\p{L}\\d.,:])', end = '(?![\\p{L}\\d]|[.:]\\d)'
const rule = (source: string) => new RegExp(start + '(?:' + source + ')' + end, 'iu')
const amounts: Record<string, number> = {
  'полтора': 1.5, 'полторы': 1.5, 'пару': 2, 'один': 1, 'одну': 1, 'два': 2, 'две': 2, 'три': 3, 'четыре': 4, 'пять': 5, 'десять': 10, 'пятнадцать': 15, 'двадцать': 20, 'тридцать': 30,
  a: 1, an: 1, one: 1, two: 2, three: 3, four: 4, five: 5, ten: 10, fifteen: 15, twenty: 20, thirty: 30
}
const amount = `(?:\\d+(?:[.,]\\d+)?|${Object.keys(amounts).sort((a, b) => b.length - a.length).join('|')})`
const units = '(?:секунд[уы]?|сек|seconds?|sec|минут[уы]?|мин|minutes?|mins?|час(?:а|ов)?|ч|hours?|hrs?|h|день|дня|дней|days?|недел[юиь]|недель|weeks?|месяц(?:а|ев)?|months?|год(?:а)?|лет|years?)'
const measured = '(?!\\s*(?:%|(?:л|литр\\p{L}*|мл|кг|г|грамм\\p{L}*|килограмм\\p{L}*|тонн\\p{L}*|км|м|см|мм|метр\\p{L}*|километр\\p{L}*|руб\\p{L}*|р|тыс\\p{L}*|млн|млрд|процент\\p{L}*|раза?|шт\\p{L}*|доллар\\p{L}*|евро|градус\\p{L}*|балл\\p{L}*|l|lit(?:er|re)s?|ml|kg|g|grams?|km|m|cm|mm|met(?:er|re)s?|miles?|pounds?|lbs?|oz|dollars?|euros?|percent|times|points?)(?!\\p{L})))'
const shortDate = rule(`(?:(?:к|by|on)\\s+)?(?:(?<!(?<!\\p{L})(?:в|at)\\s+)(0?[1-9]|[12]\\d|3[01])|(2[4-9]|3[01]))\\.(0[1-9]|1[0-2])${measured}`)
const relative = rule(`(?:через|спустя|in|after)\\s+(?:(полчаса|half an hour)|((?:${amount}\\s*)?${units}(?:\\s*(?:и|and)?\\s*${amount}\\s*${units})*))`)
const pair = new RegExp(`(?:(${amount})\\s*)?(${units})(?!\\p{L})`, 'giu')

const months = [/^(янв|jan)/i, /^(фев|feb)/i, /^(мар|mar)/i, /^(апр|apr)/i, /^(ма[йя]|may)/i, /^(июн|jun)/i, /^(июл|jul)/i, /^(авг|aug)/i, /^(сен|sep)/i, /^(окт|oct)/i, /^(ноя|nov)/i, /^(дек|dec)/i]
const month = '(?:январ[ья]|феврал[ья]|марта?|апрел[ья]|ма[йя]|июн[ья]|июл[ья]|августа?|сентябр[ья]|октябр[ья]|ноябр[ья]|декабр[ья]|january|february|march|april|may|june|july|august|september|october|november|december|jan|feb|mar|apr|jun|jul|aug|sept?|oct|nov|dec)'
const weekdays = [/^(воскр|sun)/i, /^(понед|mon)/i, /^(втор|tue)/i, /^(сред|wed)/i, /^(четв|thu)/i, /^(пятн|fri)/i, /^(субб|sat)/i]
const weekday = '(?:понедельник(?:ам)?|вторник(?:ам)?|сред[уа]м?|четверг(?:ам)?|пятниц[уа]м?|суббот[уа]м?|воскресень[ея]м?|mondays?|tuesdays?|wednesdays?|thursdays?|fridays?|saturdays?|sundays?)'

const repeats: [RegExp, Repeat][] = [
  [rule('кажд(?:ый|ые) будн(?:ий|ие) (?:день|дни)|по будням|по будним дням|(?:every|on) weekdays?|weekdays'), 'weekdays'],
  [rule('каждый день|ежедневно|every day|daily'), 'daily'],
  [rule('каждую неделю|еженедельно|every week|weekly'), 'weekly'],
  [rule('каждый месяц|ежемесячно|every month|monthly'), 'monthly'],
  [rule('каждый год|ежегодно|every year|yearly|annually'), 'yearly']
]

const valid = (year: number, month: number, day: number) => {
  const date = new Date(year, month, day)
  return date.getFullYear() === year && date.getMonth() === month && date.getDate() === day ? date : undefined
}

function addUnits(from: Date, count: number, word: string): Date {
  const date = new Date(from)
  if (/^(с|s)/i.test(word)) date.setTime(date.getTime() + count * 1000)
  else if (/^(мин|min)/i.test(word)) date.setTime(date.getTime() + count * 60000)
  else if (/^(ч|h)/i.test(word)) date.setTime(date.getTime() + count * 3600000)
  else if (/^(д|day)/i.test(word)) date.setDate(date.getDate() + Math.round(count))
  else if (/^(нед|week)/i.test(word)) date.setDate(date.getDate() + Math.round(count * 7))
  else {
    const day = date.getDate()
    date.setDate(1)
    date.setMonth(date.getMonth() + Math.round(count * (/^(мес|month)/i.test(word) ? 1 : 12)))
    date.setDate(Math.min(day, new Date(date.getFullYear(), date.getMonth() + 1, 0).getDate()))
  }
  return date
}

export function parseWhen(source: string, now: Date): When | undefined {
  let rest = source.trim()
  const take = (pattern: RegExp) => {
    const found = pattern.exec(rest)
    if (found) rest = rest.slice(0, found.index) + ' ' + rest.slice(found.index + found[0].length)
    return found
  }
  let repeat: Repeat = 'none'
  let moment: Date | undefined, day: Date | undefined, wanted: number | undefined
  let exact = false, dated = false

  const each = take(rule(`(?:(?:кажд(?:ый|ую|ое)|every)\\s+|по\\s+)(${weekday})`))
  if (each) {
    wanted = weekdays.findIndex(pattern => pattern.test(each[1]))
    repeat = 'weekly'
  } else for (const [pattern, value] of repeats) if (take(pattern)) { repeat = value; break }

  const shift = take(relative)
  if (shift) {
    moment = new Date(now)
    if (shift[1]) moment = addUnits(moment, 30, 'min')
    else for (const [, count, word] of shift[2].matchAll(pair)) {
      moment = addUnits(moment, count ? amounts[count.toLowerCase()] ?? Number(count.replace(',', '.')) : 1, word)
      if (/^(с|s|мин|min|ч|h)/i.test(word)) exact = true
    }
    exact ||= !!shift[1]
    if (!exact) { day = moment; dated = true }
  }

  if (!day && !moment) {
    let found = take(rule('(\\d{4})-(\\d{1,2})-(\\d{1,2})'))
    let parts = found && [Number(found[1]), Number(found[2]) - 1, Number(found[3])]
    if (!parts && (found = take(rule('(\\d{1,2})\\.(\\d{1,2})\\.(\\d{4}|\\d{2})')))) parts = [Number(found[3].padStart(4, '20')), Number(found[2]) - 1, Number(found[1])]
    if (!parts && (found = take(shortDate))) parts = [-1, Number(found[3]) - 1, Number(found[1] ?? found[2])]
    if (!parts && (found = take(rule(`(?:on\\s+)?(?:the\\s+)?(\\d{1,2})(?:st|nd|rd|th)?\\s+(?:of\\s+)?(${month})(?:\\s+(\\d{4}))?(?:\\s+года)?`)))) parts = [found[3] ? Number(found[3]) : -1, months.findIndex(item => item.test(found![2])), Number(found[1])]
    if (!parts && (found = take(rule(`(?:on\\s+)?(${month})\\s+(\\d{1,2})(?:st|nd|rd|th)?(?:,?\\s+(\\d{4}))?`)))) parts = [found[3] ? Number(found[3]) : -1, months.findIndex(item => item.test(found![1])), Number(found[2])]
    if (parts) {
      const [year, index, number] = parts
      day = valid(year < 0 ? now.getFullYear() : year, index, number)
      if (year < 0 && (!day || day < new Date(now.getFullYear(), now.getMonth(), now.getDate()))) day = valid(now.getFullYear() + 1, index, number)
      if (!day) return undefined
      dated = true
    } else {
      const words: [RegExp, number][] = [[rule('послезавтра|(?:the )?day after tomorrow'), 2], [rule('завтра|tomorrow'), 1], [rule('сегодня|today'), 0]]
      for (const [pattern, offset] of words) if (take(pattern)) {
        day = new Date(now.getFullYear(), now.getMonth(), now.getDate() + offset)
        dated = true
        break
      }
      if (!day && wanted === undefined) {
        const named = take(rule(`(?:(?:во?|on|next)\\s+)?(?:следующ(?:ий|ую|ее)\\s+)?(${weekday})`))
        if (named) wanted = weekdays.findIndex(pattern => pattern.test(named[1]))
      }
    }
  }

  let minutes: number | undefined
  if (!exact) {
    const part = '(утра|дня|вечера|ночи|a\\.?m\\.?|p\\.?m\\.?)'
    const time = take(rule(`(?:(?:в|к|at|by)\\s+)?(\\d{1,2}):(\\d{2})(?:\\s*${part})?`)) ??
      take(rule(`(?:(?:в|к|at|by)\\s+)?([01]?\\d|2[0-3])\\.([0-5]\\d)${measured}(?:\\s*${part})?`)) ??
      take(rule(`(?:(?:в|к|at|by)\\s+)?(\\d{1,2})()(?:\\s*(?:час(?:а|ов)?))?\\s*${part}`)) ??
      take(rule('(?:в|к|at|by)\\s+(\\d{1,2})()(?:\\s*(?:час(?:а|ов)?|o\'clock))?'))
    if (time) {
      let hours = Number(time[1])
      const half = time[3]?.toLowerCase().replaceAll('.', '')
      if (half && hours > 12 && (half === 'am' || half === 'pm')) return undefined
      if ((half === 'дня' || half === 'вечера' || half === 'pm') && hours < 12) hours += 12
      if ((half === 'ночи' || half === 'утра' || half === 'am') && hours === 12) hours = 0
      minutes = hours * 60 + Number(time[2] || 0)
      if (hours > 23 || Number(time[2] || 0) > 59) return undefined
    } else {
      const words: [RegExp, number][] = [[rule('(?:в )?полдень|(?:at )?noon'), 720], [rule('(?:в )?полночь|(?:at )?midnight'), 0],
        [rule('утром|(?:in the )?morning'), 540], [rule('дн[её]м|(?:in the )?afternoon'), 840], [rule('вечером|(?:in the )?evening|tonight'), 1140]]
      for (const [pattern, value] of words) if (take(pattern)) { minutes = value; break }
    }
  }
  if (!exact) {
    if (!dated && wanted === undefined && minutes === undefined && repeat === 'none') return undefined
    const keep = shift && minutes === undefined
    const base = day ?? now
    moment = new Date(base.getFullYear(), base.getMonth(), base.getDate())
    if (keep) moment.setHours(now.getHours(), now.getMinutes(), now.getSeconds())
    else moment.setHours(0, minutes ?? 540)
    if (wanted !== undefined) {
      moment.setDate(moment.getDate() + (wanted - moment.getDay() + 7) % 7)
      if (moment <= now) moment.setDate(moment.getDate() + 7)
    } else if (!dated) {
      if (moment <= now) moment.setDate(moment.getDate() + 1)
      if (repeat === 'weekdays') while (moment.getDay() % 6 === 0) moment.setDate(moment.getDate() + 1)
    }
  }
  const text = rest.replace(/\s+/g, ' ').trim().replace(/^(?:пожалуйста,?\s*)?(?:напомни(?:ть|те)?(?:\s+мне)?|remind me(?:\s+to)?)(?!\p{L})[\s,:]*/iu, '')
    .replace(/^[\s,.:;–—-]+|[\s,:;–—-]+$/g, '')
  return {date: moment!, text, repeat}
}

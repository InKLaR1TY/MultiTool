import {describe, expect, it} from 'vitest'
import {cronWords} from '../src/cron-words'
import {CronError, nextRuns, readCron} from '../src/dev-cron'

const failure = (text: string) => {
  try { readCron(text) } catch (error) { if (error instanceof CronError) return [error.code, error.field] }
  return undefined
}
const at = (text: string) => Date.parse(text)
const runs = (text: string, after: string, zone = 'UTC', count = 3) => nextRuns(readCron(text), at(after), zone, count).runs.map(run => new Date(run.time).toISOString().replace('.000Z', 'Z'))

describe('cron', () => {
  it.each([
    ['* * * * *', 'Каждую минуту', 'Every minute'],
    ['*/5 * * * *', 'Каждые 5 минут', 'Every 5 minutes'],
    ['*/2 * * * *', 'Каждые 2 минуты', 'Every 2 minutes'],
    ['0 * * * *', 'В начале каждого часа', 'At the start of every hour'],
    ['1 * * * *', 'В 1 минуту каждого часа', 'At minute 1 of every hour'],
    ['5,33 * * * *', 'В 5 и 33 минуты каждого часа', 'At minutes 5 and 33 of every hour'],
    ['*/7 * * * *', 'В 0, 7, 14, 21, 28, 35, 42, 49 и 56 минут каждого часа', 'At minutes 0, 7, 14, 21, 28, 35, 42, 49 and 56 of every hour'],
    ['10-20 * * * *', 'Каждую минуту с 10-й по 20-ю', 'Every minute from 10 to 20'],
    ['0 */2 * * *', 'Каждые 2 часа, в начале часа', 'Every 2 hours, at the start of the hour'],
    ['30 */6 * * *', 'Каждые 6 часов, в 30 минут', 'Every 6 hours, at minute 30'],
    ['*/15 9-17 * * 1-5', 'Каждые 15 минут, с 09:00 до 17:59, с понедельника по пятницу', 'Every 15 minutes, from 09:00 to 17:59, Monday to Friday'],
    ['0 0 * * *', 'Каждый день в 00:00', 'Every day at 00:00'],
    ['0,30 9 * * mon,wed', 'По понедельникам и средам в 09:00 и 09:30', 'On Mondays and Wednesdays at 09:00 and 09:30'],
    ['0 9 * * 0', 'По воскресеньям в 09:00', 'On Sundays at 09:00'],
    ['0 9 * * 2-6', 'Со вторника по субботу в 09:00', 'Tuesday to Saturday at 09:00'],
    ['0 9 1,15 * *', '1-го и 15-го числа каждого месяца в 09:00', 'On days 1 and 15 of every month at 09:00'],
    ['0 0 1 jan *', '1 января в 00:00', 'On 1 January at 00:00'],
    ['0 0 13 * 5', '13-го числа каждого месяца, а также по пятницам в 00:00', 'On day 13 of every month and also on Fridays at 00:00'],
    ['0 9 * 6-8 1', 'По понедельникам в 09:00, с июня по август', 'On Mondays at 09:00, from June to August'],
    ['*/10 * * * * *', 'Каждые 10 секунд', 'Every 10 seconds'],
    ['5 * * * * *', 'На 5-й секунде каждой минуты', 'At second 5 of every minute'],
    ['15 30 8 * * *', 'Каждый день в 08:30:15', 'Every day at 08:30:15'],
    ['@daily', 'Каждый день в 00:00', 'Every day at 00:00'], ['@reboot', 'Один раз при запуске системы', 'Once when the system starts']
  ])('explains %s', (text, russian, english) => {
    expect(cronWords(readCron(text), 'ru')).toBe(russian)
    expect(cronWords(readCron(text), 'en')).toBe(english)
  })

  it('never leaves holes in the explanation', () => {
    const minute = ['*', '5', '*/20', '1-9', '7,8'], hour = ['*', '4', '*/3', '*/5', '1-3', '1,5'], day = ['*', '2', '*/2', '3-9'], month = ['*', '2', '1,5', '3-6'], week = ['*', '1', '1-5', '*/2', '6,0'], second = ['', '0 ', '*/5 ', '7 ', '1,2 ', '* ']
    const bad: string[] = []
    for (const s of second) for (const a of minute) for (const b of hour) for (const c of day) for (const d of month) for (const e of week) for (const language of ['ru', 'en'] as const) {
      const text = cronWords(readCron(`${s}${a} ${b} ${c} ${d} ${e}`), language)
      if (/undefined|NaN| {2}|, ,|,$|^,/.test(text)) bad.push(text)
    }
    expect(bad).toEqual([])
  })

  it.each([
    ['', 'blank', ''], ['* * * *', 'count', ''], ['* * * * * * *', 'year', ''], ['60 * * * *', 'range', 'minute'], ['* 24 * * *', 'range', 'hour'], ['* * 0 * *', 'range', 'day'], ['* * * foo *', 'value', 'month'],
    ['5-1 * * * *', 'order', 'minute'], ['*/0 * * * *', 'step', 'minute'], ['1, * * * *', 'empty', 'minute'], ['0 0 L * *', 'quartz', 'day'], ['0 0 * * 5#2', 'quartz', 'weekday'], ['@never', 'macro', '']
  ])('refuses %s', (text, code, field) => expect(failure(text)).toEqual([code, field]))

  it('finds the next runs', () => {
    expect(runs('*/20 9 * * 1-5', '2024-03-01T09:30:00Z')).toEqual(['2024-03-01T09:40:00Z', '2024-03-04T09:00:00Z', '2024-03-04T09:20:00Z'])
    expect(runs('0 0 13 * fri', '2024-09-01T00:00:00Z')).toEqual(['2024-09-06T00:00:00Z', '2024-09-13T00:00:00Z', '2024-09-20T00:00:00Z'])
    expect(runs('0 0 */10 * mon', '2024-01-01T00:00:00Z')).toEqual(['2024-03-11T00:00:00Z', '2024-04-01T00:00:00Z', '2024-07-01T00:00:00Z'])
    expect(runs('0 0 * * 7', '2024-01-01T00:00:00Z', 'UTC', 1)).toEqual(runs('0 0 * * sun', '2024-01-01T00:00:00Z', 'UTC', 1))
    expect(runs('0 0 29 2 *', '2024-03-01T00:00:00Z')).toEqual(['2028-02-29T00:00:00Z', '2032-02-29T00:00:00Z', '2036-02-29T00:00:00Z'])
    expect(runs('* * * * * *', '2024-01-01T23:59:58.500Z')).toEqual(['2024-01-01T23:59:59Z', '2024-01-02T00:00:00Z', '2024-01-02T00:00:01Z'])
    expect(runs('0 9 * * *', '2024-01-01T05:00:00Z', 'Asia/Vladivostok', 1)).toEqual(['2024-01-01T23:00:00Z'])
  })

  it('says that an impossible date never comes', () => {
    expect(nextRuns(readCron('0 0 30 2 *'), 0, 'UTC')).toEqual({runs: [], skipped: [], ended: true})
    expect(nextRuns(readCron('0 0 31 4,6 *'), 0, 'UTC').runs).toEqual([])
  })

  it('goes through clock changes', () => {
    const zone = 'Europe/Berlin'
    const spring = nextRuns(readCron('30 2 * * *'), at('2024-03-30T00:00:00Z'), zone, 3)
    expect(spring.runs.map(run => new Date(run.time).toISOString())).toEqual(['2024-03-30T01:30:00.000Z', '2024-04-01T00:30:00.000Z', '2024-04-02T00:30:00.000Z'])
    expect(spring.skipped).toEqual([Date.UTC(2024, 2, 31, 2, 30)])
    expect(runs('30 2 * * *', '2024-10-26T12:00:00Z', zone, 2)).toEqual(['2024-10-27T00:30:00Z', '2024-10-28T01:30:00Z'])
    const autumn = nextRuns(readCron('30 * * * *'), at('2024-10-26T23:45:00Z'), zone, 4)
    expect(autumn.runs.map(run => [new Date(run.time).toISOString().slice(11, 16), run.note])).toEqual([['00:30', undefined], ['01:30', 'repeat'], ['02:30', undefined], ['03:30', undefined]])
    expect(runs('*/30 * * * *', '2024-03-31T00:15:00Z', zone, 3)).toEqual(['2024-03-31T00:30:00Z', '2024-03-31T01:00:00Z', '2024-03-31T01:30:00Z'])
  })
})

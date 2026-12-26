import {describe, expect, it} from 'vitest'
import {inUnit, isoText, mailText, readTime, TimeError, weekOf, type Unit} from '../src/dev-time'
import {instants, offsetAt, wallTime} from '../src/zone'

const iso = (text: string, zone = 'UTC', unit: Unit = 'auto') => isoText(readTime(text, zone, unit).nanos, 'UTC')
const code = (text: string) => {
  try { readTime(text, 'UTC') } catch (error) { if (error instanceof TimeError) return error.code }
  return undefined
}

describe('time', () => {
  it.each([
    ['1700000000', '2023-11-14T22:13:20Z', 's'], ['1700000000123', '2023-11-14T22:13:20.123Z', 'ms'], ['1700000000123456', '2023-11-14T22:13:20.123456Z', 'us'], ['1700000000123456789', '2023-11-14T22:13:20.123456789Z', 'ns'],
    ['1700000000.5', '2023-11-14T22:13:20.500Z', 's'], ['-1', '1969-12-31T23:59:59Z', 's'], ['0', '1970-01-01T00:00:00Z', 's'], ['-0.001', '1969-12-31T23:59:59.999Z', 's'],
    ['2024-02-29T10:00:00+03:00', '2024-02-29T07:00:00Z', 'iso'], ['20240229T100000Z', '2024-02-29T10:00:00Z', 'iso'], ['2024-02-29 10:00:00,123456 +0530', '2024-02-29T04:30:00.123456Z', 'iso'],
    ['Thu, 29 Feb 2024 10:00:00 +0300', '2024-02-29T07:00:00Z', 'mail'], ['29.02.2024 10:00', '2024-02-29T10:00:00Z', 'wall'], ['2024-02-29', '2024-02-29T00:00:00Z', 'date'], ['0001-01-01', '0001-01-01T00:00:00Z', 'date']
  ])('reads %s', (text, expected, form) => {
    expect(iso(text)).toBe(expected)
    expect(readTime(text, 'UTC').form).toBe(form)
  })

  it('obeys the chosen unit', () => {
    expect(iso('1700', 'UTC', 'ms')).toBe('1970-01-01T00:00:01.700Z')
    expect(iso('1700000000123', 'UTC', 's')).toContain('+055840')
  })

  it.each([['2023-02-29', 'date'], ['31.04.2024', 'date'], ['2024-01-01T25:00', 'clock'], ['05/03/2024', 'slash'], ['hello', 'unknown'], ['99999999999999999999999', 'range'], ['', 'unknown'], ['2024-01-01T10:00+99:00', 'offset']])('refuses %s', (text, expected) =>
    expect(code(text)).toBe(expected))

  it('knows clock changes', () => {
    expect(readTime('2024-03-31 02:30', 'Europe/Berlin')).toMatchObject({note: 'gap'})
    expect(iso('2024-03-31 02:30', 'Europe/Berlin')).toBe('2024-03-31T01:30:00Z')
    expect(readTime('2024-10-27 02:30', 'Europe/Berlin')).toMatchObject({note: 'overlap'})
    expect(instants(wallTime(2024, 10, 27, 2, 30), 'Europe/Berlin').map(time => new Date(time).toISOString())).toEqual(['2024-10-27T00:30:00.000Z', '2024-10-27T01:30:00.000Z'])
    expect(offsetAt(0, 'Europe/Moscow')).toBe(3 * 3600000)
    expect(iso('2024-01-01 00:00', 'Asia/Kathmandu')).toBe('2023-12-31T18:15:00Z')
  })

  it('writes other forms', () => {
    const {nanos} = readTime('1700000000123456', 'UTC')
    expect([inUnit(nanos, 's'), inUnit(nanos, 'ms'), inUnit(nanos, 'us')]).toEqual(['1700000000', '1700000000123', '1700000000123456'])
    expect(inUnit(readTime('-0.5', 'UTC').nanos, 's')).toBe('-1')
    expect(isoText(nanos, 'Asia/Kolkata')).toBe('2023-11-15T03:43:20.123456+05:30')
    expect(mailText(nanos, 'Europe/Moscow')).toBe('Wed, 15 Nov 2023 01:13:20 +0300')
    expect(weekOf(readTime('2021-01-03', 'UTC').nanos, 'UTC')).toEqual({year: 2020, week: 53, day: 3})
    expect(weekOf(readTime('2024-12-31', 'UTC').nanos, 'UTC')).toEqual({year: 2025, week: 1, day: 366})
  })
})

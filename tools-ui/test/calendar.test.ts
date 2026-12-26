import {describe, expect, it} from 'vitest'
import {addMonths, addWorkingDays, dayOfYear, fromSerial, nextBirthday, offset, offsetText, read, serial, shift, span, week, weekday, workingDays, write, zoneMoment, zoneTime} from '../src/calendar'

const day = (text: string) => read(text)!

describe('dates', () => {
  it('reads only real dates', () => {
    for (const text of ['2026-02-29', '2026-13-01', '2026-00-10', '26-01-01', '', '2026-1-1', '0000-01-01']) expect(read(text)).toBeUndefined()
    expect(write(day('2028-02-29'))).toBe('2028-02-29')
    expect(write(day('0099-03-01'))).toBe('0099-03-01')
    expect(weekday(day('2026-12-25'))).toBe(4)
    expect(weekday(day('1950-01-01'))).toBe(6)
  })

  it.each([
    ['2026-01-31', '2026-03-01', 0, 1, 1], ['2024-02-29', '2025-02-28', 1, 0, 0], ['2000-12-25', '2026-12-24', 25, 11, 29], ['2026-12-25', '2026-12-25', 0, 0, 0], ['2025-12-31', '2026-01-01', 0, 0, 1]
  ])('%s to %s', (from, to, years, months, days) => expect(span(day(from), day(to))).toEqual({years, months, days}))

  it('counts working days like a calendar does', () => {
    for (let start = serial(day('2026-12-01')); start < serial(day('2026-12-10')); ++start) for (let count = 0; count < 30; ++count) {
      let slow = 0
      for (let i = 0; i < count; ++i) if (weekday(fromSerial(start + i)) < 5) ++slow
      expect(workingDays(fromSerial(start), fromSerial(start + count))).toBe(slow)
    }
    for (let start = serial(day('2026-12-01')); start < serial(day('2026-12-10')); ++start) for (let count = -30; count <= 30; ++count) {
      let slow = start
      for (let left = Math.abs(count); left;) { slow += Math.sign(count); if (weekday(fromSerial(slow)) < 5) --left }
      expect(write(addWorkingDays(fromSerial(start), count))).toBe(write(fromSerial(slow)))
    }
  })

  it('moves dates', () => {
    expect(write(addMonths(day('2026-01-31'), 1))).toBe('2026-02-28')
    expect(write(addMonths(day('2026-01-31'), -2))).toBe('2025-11-30')
    expect(write(shift(day('2026-12-25'), {years: 1, months: 2, weeks: 1, days: 3})!)).toBe('2028-03-06')
    expect(shift(day('2026-12-25'), {years: 9000})).toBeUndefined()
  })

  it.each([['2026-12-31', 2026, 53], ['2027-01-01', 2026, 53], ['2027-01-04', 2027, 1], ['2024-12-30', 2025, 1], ['2026-01-01', 2026, 1]])('week of %s', (text, year, number) => expect(week(day(text))).toEqual({year, week: number}))

  it('knows the day of the year and the next birthday', () => {
    expect(dayOfYear(day('2028-12-31'))).toBe(366)
    expect(write(nextBirthday(day('2000-02-29'), day('2026-12-25')))).toBe('2027-02-28')
    expect(write(nextBirthday(day('2000-12-25'), day('2026-12-25')))).toBe('2026-12-25')
  })

  it('follows zones through summer time', () => {
    const summer = zoneMoment({...day('2026-07-01'), hour: 10, minute: 0}, 'America/New_York')
    expect(new Date(summer).toISOString()).toBe('2026-07-01T14:00:00.000Z')
    expect(zoneTime(summer, 'Asia/Kolkata')).toEqual({year: 2026, month: 7, day: 1, hour: 19, minute: 30})
    expect(offset(Date.UTC(2026, 0, 1), 'America/New_York')).toBe(-300)
    expect(new Date(zoneMoment({...day('2026-03-08'), hour: 2, minute: 30}, 'America/New_York')).toISOString()).toBe('2026-03-08T07:30:00.000Z')
    expect(new Date(zoneMoment({...day('2026-11-01'), hour: 1, minute: 30}, 'America/New_York')).toISOString()).toBe('2026-11-01T05:30:00.000Z')
    expect([offsetText(330), offsetText(-300), offsetText(0)]).toEqual(['UTC+5:30', 'UTC−5', 'UTC+0'])
  })
})

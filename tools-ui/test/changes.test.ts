import {describe, expect, it} from 'vitest'
import {nameDate, newDates} from '../src/dates'
import {asCsv, asHtml, asJson, asText, type Line, type ListOptions} from '../src/listing'
import {formed, type Place} from '../src/pathforms'
import type {FileItem} from '../src/rename'
import {maskFits, matched, plainRule, readRules, ruleFits, ruleProblem} from '../src/rules'
import {baseOf, fileKind, subfolder} from '../src/sort'

const at = (...parts: [number, number, number, number, number, number]) => new Date(...parts).getTime()
const item = (path: string, more: Partial<FileItem> = {}): FileItem => ({path, directory: false, size: 10, created: at(2024, 0, 2, 3, 4, 5), modified: at(2025, 10, 9, 8, 7, 6), accessed: at(2025, 10, 9, 8, 7, 6), ...more})

describe('dates', () => {
  it('reads a date from the name', () => {
    expect(nameDate('IMG_20240506_123456.jpg')).toEqual({date: [2024, 5, 6], time: [12, 34, 56]})
    expect(nameDate('20240506123456.jpg')).toEqual({date: [2024, 5, 6], time: [12, 34, 56]})
    expect(nameDate('Скан 2024-05-06 12-34.pdf')).toEqual({date: [2024, 5, 6], time: [12, 34, 0]})
    expect(nameDate('Screenshot 2024-05-06 at 12.34.56.png')).toEqual({date: [2024, 5, 6], time: [12, 34, 56]})
    expect(nameDate('акт 06.05.2024.docx')).toEqual({date: [2024, 5, 6], time: undefined})
    for (const name of ['20241350.jpg', '2024-02-30.txt', '123456789012.txt', 'a.20240506', 'IMG_1234.jpg']) expect(nameDate(name)).toBeUndefined()
  })

  it('counts new dates', () => {
    const shift = {days: 1, hours: -2, minutes: 30}
    expect(newDates(item('D:\\a'), 'shift', ['modified'], {shift})).toEqual({times: {modified: at(2025, 10, 10, 6, 37, 6)}, problem: ''})
    expect(newDates(item('D:\\06.05.2024.txt'), 'name', ['modified', 'created'], {shift}).times).toEqual({modified: at(2024, 4, 6, 8, 7, 6), created: at(2024, 4, 6, 3, 4, 5)})
    expect(newDates(item('D:\\a'), 'taken', ['modified'], {shift}).problem).toBe('nodate')
    expect(newDates(item('D:\\a'), 'shift', ['modified'], {shift: {...shift, days: -999999}}).problem).toBe('range')
    expect(newDates(item('D:\\a'), 'set', ['modified'], {shift, set: at(2025, 10, 9, 8, 7, 6)}).times).toEqual({})
  })
})

describe('sorting', () => {
  it('names the folder', () => {
    const options = {by: 'type', date: 'taken', format: 'YYYY\\MM', names: {pictures: 'П', other: 'Д'}, none: 'Без'} as const
    expect([fileKind('a.JPG'), fileKind('a.tar.gz'), fileKind('a')]).toEqual(['pictures', 'archives', 'other'])
    expect(subfolder(item('D:\\a.jpg'), options)).toBe('П')
    expect(subfolder(item('D:\\a.jpg'), {...options, by: 'extension'})).toBe('JPG')
    expect(subfolder(item('D:\\a'), {...options, by: 'extension'})).toBe('Без')
    expect(subfolder(item('D:\\a.jpg', {taken: '2023-04-05T01:02:03'}), {...options, by: 'date'})).toBe('2023\\04')
    expect(subfolder(item('D:\\a.jpg'), {...options, by: 'date'})).toBe('2025\\11')
  })

  it('finds the chosen folder', () => {
    expect(baseOf('D:\\a\\b\\c.txt', ['d:\\A', 'D:\\x'])).toBe('d:\\A')
    expect(baseOf('D:\\ab\\c.txt', ['D:\\a', 'D:\\ab\\c.txt'])).toBe('D:\\ab')
    expect(baseOf('D:\\c.txt', ['D:\\'])).toBe('D:\\')
  })
})

describe('rules', () => {
  const now = at(2025, 11, 9, 8, 7, 6)
  it('matches masks', () => {
    expect([maskFits('Отчёт 1.PDF', '*.pdf'), maskFits('a.pdf', 'a?pdf'), maskFits('a.pdf', '*.pd'), maskFits('a[1].txt', 'a[1].*'), maskFits('', '*')]).toEqual([true, true, false, true, true])
    expect(maskFits('a'.repeat(200), '*a*a*a*a*a*a*b')).toBe(false)
  })

  it('checks every condition', () => {
    const rule = {...plainRule(), masks: '*.txt; *.log', older: 29, larger: 1}
    expect(ruleFits(rule, item('D:\\a.log', {size: 2 * 1024 ** 2}), now)).toBe(true)
    expect(ruleFits(rule, item('D:\\a.log'), now)).toBe(false)
    expect(ruleFits(rule, item('D:\\a.log', {size: 2 * 1024 ** 2, created: now}), now)).toBe(false)
    expect(ruleFits(plainRule(), item('D:\\a', {hidden: true}), now)).toBe(false)
  })

  it('takes the first rule and leaves files already in the target', () => {
    const first = {...plainRule(), folder: 'D:\\a', target: 'D:\\a\\to', masks: '*.txt'}, second = {...plainRule(), folder: 'D:\\a', action: 'recycle' as const, older: 1}
    const list = [item('D:\\a\\1.txt'), item('D:\\a\\2.log'), item('D:\\a\\to\\3.txt')]
    expect(matched([first, second], [list, list], now).map(({rule, item}) => rule + item.path)).toEqual(['0D:\\a\\1.txt', '1D:\\a\\2.log', '1D:\\a\\to\\3.txt'])
  })

  it('names what is missing and reads saved rules', () => {
    const rule = {...plainRule(), folder: 'D:\\a', target: 'd:\\A\\'}
    expect([ruleProblem(plainRule()), ruleProblem(rule), ruleProblem({...rule, target: ''}), ruleProblem({...rule, action: 'recycle'}), ruleProblem({...rule, action: 'recycle', masks: ' ; '}), ruleProblem({...rule, target: 'D:\\b'})])
      .toEqual(['folder', 'same', 'target', 'condition', 'condition', ''])
    expect(readRules([{folder: 'D:\\a', action: 'format', older: -3}, 5, null])).toEqual([{...plainRule(), folder: 'D:\\a'}])
    expect(readRules('x')).toEqual([])
  })
})

describe('paths', () => {
  const place = (path: string): Place => ({path, directory: false, exists: true, unc: '', short: ''})
  it('writes every form', () => {
    const file = place('C:\\Мои файлы\\a#1.tar.gz')
    expect([formed(file, 'quoted'), formed(file, 'escaped'), formed(file, 'unix'), formed(file, 'wsl'), formed(file, 'stem'), formed(file, 'folder')])
      .toEqual(['"C:\\Мои файлы\\a#1.tar.gz"', '"C:\\\\Мои файлы\\\\a#1.tar.gz"', '/c/Мои файлы/a#1.tar.gz', '/mnt/c/Мои файлы/a#1.tar.gz', 'a#1.tar', 'C:\\Мои файлы'])
    expect(formed(place('C:\\a b\\#1'), 'url')).toBe('file:///C:/a%20b/%231')
    expect(formed(place('\\\\nas\\фото\\a'), 'url')).toBe('file://nas/%D1%84%D0%BE%D1%82%D0%BE/a')
    expect(formed(place('\\\\wsl.localhost\\Ubuntu\\home\\me'), 'wsl')).toBe('/home/me')
    expect(formed(place('\\\\nas\\a'), 'wsl')).toBe('')
  })
})

describe('listing', () => {
  const lines: Line[] = [{name: 'a', level: 0, directory: true, size: 5, files: 1, modified: 0, created: 0}, {name: 'a\\=1;"<b>', level: 1, directory: false, size: 5, files: 0, modified: 0, created: 0}, {name: '=1', level: 0, directory: false, size: 0, files: 0, modified: 0, created: 0}]
  const options: ListOptions = {columns: ['size', 'files'], titles: {name: 'Имя', type: 'Вид', folder: 'папка', file: 'файл', size: 'Размер', modified: '', created: '', files: 'Файлов'}, size: value => value + ' Б', comma: false, heading: 'D:\\x'}
  it('writes four formats', () => {
    expect(asText(lines, options)).toBe('D:\\x\r\n  a\\  (5 Б, 1)\r\n    =1;"<b>  (5 Б)\r\n  =1  (0 Б)\r\n')
    expect(asCsv(lines, options)).toBe('Имя;Вид;Размер;Файлов\r\na;папка;5;1\r\n"a\\=1;""<b>";файл;5;\r\n\'=1;файл;0;\r\n')
    expect(JSON.parse(asJson(lines, options)).items[0]).toEqual({path: 'a', directory: true, size: 5, files: 1})
    expect(asHtml(lines, options)).toContain('=1;&quot;&lt;b&gt;')
  })
})

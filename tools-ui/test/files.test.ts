import {describe, expect, it} from 'vitest'
import {chooseCopies, keepOne, removal, without, type Group} from '../src/duplicates'
import {latin, parts} from '../src/filenames'
import {partCount, partSize} from '../src/split'
import {pastedSum} from '../src/sums'
import {ordered, plainOptions, renamed, type FileItem, type RenameOptions} from '../src/rename'

const item = (name: string, more: Partial<FileItem> = {}): FileItem => ({
  path: 'D:\\Фото\\' + name, directory: false, size: 1, created: new Date(2024, 0, 2, 3, 4, 5).getTime(), modified: new Date(2025, 10, 9, 8, 7, 6).getTime(), accessed: 0, ...more
})
const names = (list: (string | FileItem)[], options: Partial<RenameOptions>) =>
  renamed(list.map(entry => typeof entry === 'string' ? item(entry) : entry), {...plainOptions(), ...options}).map(entry => entry.name)

describe('renaming', () => {
  it('changes nothing by default', () => {
    const list = ['a.tar.gz', '.gitignore', 'без расширения', 'точка.', 'A.JPG']
    expect(names(list, {})).toEqual(list)
  })

  it('takes the found text literally unless it is an expression', () => {
    expect(names(['a.b (1).txt', 'aXb.txt'], {find: 'A.B', replace: '$&$1'})).toEqual(['$&$1 (1).txt', 'aXb.txt'])
    expect(names(['IMG_2024.jpg'], {find: '(\\w+)_(\\d+)', replace: '$2-$1', regex: true})).toEqual(['2024-IMG.jpg'])
    expect(names(['a a.txt', 'A.txt'], {find: 'a', replace: 'b', matchCase: true})).toEqual(['b b.txt', 'A.txt'])
    expect(names(['a.jpeg'], {find: 'jpeg', replace: 'jpg', withExtension: true})).toEqual(['a.jpg'])
    expect(names(['a.jpeg'], {find: 'jpeg', replace: 'jpg'})).toEqual(['a.jpeg'])
    expect(() => names(['a'], {find: '(', regex: true})).toThrow()
  })

  it('fills the template', () => {
    expect(names(['a.txt', 'b.txt'], {template: '{folder} {n}_{name}', start: 9, step: 2, digits: 3})).toEqual(['Фото 009_a.txt', 'Фото 011_b.txt'])
    expect(names(['a.txt'], {template: '{date} {date:HH-mm-ss}'})).toEqual(['2025-11-09 08-07-06.txt'])
    expect(names(['a.txt'], {template: '{date:DD.MM.YY}', date: 'created'})).toEqual(['02.01.24.txt'])
    expect(names([item('a.jpg', {taken: '2023-05-06T07:08:09'})], {template: '{date:YYYYMMDD_HHmmss}', date: 'taken'})).toEqual(['20230506_070809.jpg'])
    expect(renamed([item('a.jpg')], {...plainOptions(), template: '{date}', date: 'taken'})[0].problem).toBe('nodate')
    expect(names(['{n}.txt'], {template: '{name}-{n:2}'})).toEqual(['{n}-01.txt'])
  })

  it('restarts numbers in every folder', () => {
    const list = [item('a.txt'), item('x\\b.txt'), item('c.txt')]
    expect(names(list, {template: '{n}', perFolder: true})).toEqual(['1.txt', '1.txt', '2.txt'])
    expect(names(list, {template: '{n}'})).toEqual(['1.txt', '2.txt', '3.txt'])
  })

  it('changes letters, spaces, ends and extension', () => {
    expect(names(['ОТЧЁТ ЗА год.PDF'], {letters: 'title', extension: 'lower'})).toEqual(['Отчёт За Год.pdf'])
    expect(names(['ОТЧЁТ ЗА год.PDF'], {letters: 'sentence'})).toEqual(['Отчёт за год.PDF'])
    expect(names([' a__b   c .txt'], {spaces: true})).toEqual(['a b c.txt'])
    expect(names(['12345.txt'], {cutStart: 1, cutEnd: 2})).toEqual(['23.txt'])
    expect(names(['a.txt', 'b'], {extension: 'replace', newExtension: '.md'})).toEqual(['a.md', 'b.md'])
    expect(names(['a.txt'], {extension: 'remove'})).toEqual(['a'])
    expect(names([item('v1.2', {directory: true})], {extension: 'replace', newExtension: 'x', template: '{name}!'})).toEqual(['v1.2!'])
  })

  it('writes cyrillic in latin letters', () => {
    expect(latin('Щука, Юля и ЮЛЯ')).toBe('Shchuka, Yulya i YULYA')
    expect(latin('Подъезд №5')).toBe('Podezd №5')
    expect(latin('Я')).toBe('Ya')
  })

  it('orders by number inside names and by date', () => {
    const list = [item('a10', {size: 1}), item('a2', {size: 3}), item('a1', {size: 2, taken: '2020-01-01T00:00:00'})]
    const order = (by: Parameters<typeof ordered>[1]) => ordered(list, by).map(entry => entry.size).join('')
    expect([order('given'), order('name'), order('size'), order('taken')]).toEqual(['132', '231', '123', '231'])
  })

  it('splits names', () => {
    expect(parts('.env')).toEqual({stem: '.env', extension: ''})
    expect(parts('a.b.c')).toEqual({stem: 'a.b', extension: 'c'})
  })
})

describe('copies', () => {
  const group = (size: number, ...files: [string, number][]): Group => ({size, files: files.map(([path, modified]) => ({path, modified, created: 0}))})
  const groups = [group(5, ['C:\\long\\a', 3], ['C:\\b', 1], ['C:\\in\\c', 2]), group(7, ['C:\\x', 1], ['C:\\y', 1])]

  it('keeps one file by the rule', () => {
    expect([...chooseCopies(groups, 'newest')]).toEqual(['C:\\b', 'C:\\in\\c', 'C:\\y'])
    expect([...chooseCopies(groups, 'oldest')]).toEqual(['C:\\long\\a', 'C:\\in\\c', 'C:\\y'])
    expect([...chooseCopies(groups, 'shortest')]).toEqual(['C:\\long\\a', 'C:\\in\\c', 'C:\\y'])
  })

  it('never lets a whole group go', () => {
    const chosen = new Set(groups.flatMap(item => item.files.map(file => file.path)))
    expect(keepOne(groups, chosen)).toBe(2)
    expect(removal(groups, chosen).map(item => [item.keep.length, item.remove.length])).toEqual([[1, 2], [1, 1]])
    expect(keepOne(groups, chosen)).toBe(0)
  })

  it('forgets groups with one file left', () => {
    expect(without(groups, ['C:\\x', 'C:\\b']).map(item => item.files.length)).toEqual([2])
  })
})

describe('sums and parts', () => {
  const md5 = '900150983cd24fb0d6963f7d28e17f72'
  it('finds a sum in pasted text', () => {
    expect(pastedSum(`  ${md5.toUpperCase()}\n`)).toEqual({algorithm: 'md5', sum: md5})
    expect(pastedSum(`SHA1: a9993e364706816aba3e25717850c26c9cd0d89d  setup.exe`)?.algorithm).toBe('sha1')
    expect(pastedSum(md5.match(/../g)!.join(':'))?.sum).toBe(md5)
    expect(pastedSum('abc')).toBeUndefined()
    expect(pastedSum(md5 + '0')).toBeUndefined()
  })

  it('counts parts', () => {
    expect(partSize('1,5', 'KB')).toBe(1536)
    expect([partSize('0', 'MB'), partSize('-1', 'MB'), partSize('x', 'MB'), partSize('', 'MB')]).toEqual([0, 0, 0, 0])
    expect([partCount(10, 3), partCount(9, 3), partCount(0, 3), partCount(5, 0)]).toEqual([4, 3, 0, 0])
  })
})

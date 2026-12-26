import {dateParts, folderOf, latin, nameOf, parts} from './filenames'

export interface FileItem {path: string, directory: boolean, size: number, created: number, modified: number, accessed: number, cloud?: boolean, hidden?: boolean, taken?: string}
export type LetterCase = 'keep' | 'lower' | 'upper' | 'title' | 'sentence'
export type DateSource = 'modified' | 'created' | 'taken'

export interface RenameOptions {
  find: string
  replace: string
  regex: boolean
  matchCase: boolean
  withExtension: boolean
  template: string
  start: number
  step: number
  digits: number
  perFolder: boolean
  date: DateSource
  letters: LetterCase
  latin: boolean
  spaces: boolean
  cutStart: number
  cutEnd: number
  extension: 'keep' | 'lower' | 'upper' | 'replace' | 'remove'
  newExtension: string
}

export const plainOptions = (): RenameOptions => ({
  find: '', replace: '', regex: false, matchCase: false, withExtension: false, template: '{name}', start: 1, step: 1, digits: 1, perFolder: false,
  date: 'modified', letters: 'keep', latin: false, spaces: false, cutStart: 0, cutEnd: 0, extension: 'keep', newExtension: ''
})

export interface Renamed {name: string, problem?: 'nodate'}

export function pattern(options: RenameOptions): RegExp | undefined {
  if (!options.find) return undefined
  const source = options.regex ? options.find : options.find.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')
  const flags = options.matchCase ? 'g' : 'gi'
  try {
    return new RegExp(source, flags + 'u')
  } catch {
    return new RegExp(source, flags)
  }
}

export function lettered(text: string, mode: LetterCase) {
  if (mode === 'lower' || mode === 'upper') return mode === 'lower' ? text.toLocaleLowerCase() : text.toLocaleUpperCase()
  if (mode === 'title') return text.toLocaleLowerCase().replace(/(^|[^\p{L}\p{N}'’])(\p{L})/gu, (_, before: string, letter: string) => before + letter.toLocaleUpperCase())
  if (mode === 'sentence') return text.toLocaleLowerCase().replace(/\p{L}/u, letter => letter.toLocaleUpperCase())
  return text
}

const moment = (item: FileItem, source: DateSource) => source === 'taken' ? item.taken ? new Date(item.taken) : undefined : new Date(item[source])

export function renamed(items: FileItem[], options: RenameOptions): Renamed[] {
  const search = pattern(options)
  const counters = new Map<string, number>()
  const swap = (text: string) => !search ? text : options.regex ? text.replace(search, options.replace) : text.replace(search, () => options.replace)
  return items.map(item => {
    const folder = folderOf(item.path)
    const place = options.perFolder ? folder.toUpperCase() : ''
    const index = counters.get(place) ?? 0
    counters.set(place, index + 1)
    let full = nameOf(item.path)
    if (options.withExtension) full = swap(full)
    let {stem, extension} = item.directory ? {stem: full, extension: ''} : parts(full)
    if (!options.withExtension) stem = swap(stem)
    let marks = [...stem]
    if (options.cutStart) marks = marks.slice(options.cutStart)
    if (options.cutEnd) marks = marks.slice(0, Math.max(0, marks.length - options.cutEnd))
    stem = marks.join('')
    if (options.spaces) stem = stem.replace(/[\s_]+/g, ' ').trim()
    if (options.latin) stem = latin(stem)
    stem = lettered(stem, options.letters)
    let problem: Renamed['problem']
    const number = options.start + index * options.step
    stem = options.template.replace(/\{(name|n|ext|folder|date)(?::([^{}]*))?\}/g, (_, token: string, detail?: string) => {
      if (token === 'name') return stem
      if (token === 'ext') return extension
      if (token === 'folder') return nameOf(folder).replace(/[:\\]/g, '')
      if (token === 'n') return (number < 0 ? '-' : '') + String(Math.abs(number)).padStart(Math.min(20, Number(detail) || options.digits), '0')
      const time = moment(item, options.date)
      if (!time || Number.isNaN(time.getTime())) { problem = 'nodate'; return '' }
      return dateParts(time, detail || 'YYYY-MM-DD')
    })
    if (!item.directory) {
      if (options.extension === 'lower') extension = extension.toLowerCase()
      else if (options.extension === 'upper') extension = extension.toUpperCase()
      else if (options.extension === 'remove') extension = ''
      else if (options.extension === 'replace') extension = options.newExtension.trim().replace(/^\.+/, '')
    }
    return {name: extension ? `${stem}.${extension}` : stem, problem}
  })
}

export type Order = 'given' | 'name' | 'modified' | 'created' | 'taken' | 'size'
const natural = new Intl.Collator(undefined, {numeric: true, sensitivity: 'base'})

export function ordered(items: FileItem[], order: Order) {
  if (order === 'given') return items
  const value = (item: FileItem) => order === 'taken' ? item.taken ? new Date(item.taken).getTime() : Infinity : order === 'name' ? 0 : item[order]
  return [...items].sort((a, b) => {
    const left = value(a), right = value(b)
    return left < right ? -1 : left > right ? 1 : natural.compare(a.path, b.path)
  })
}

import strings from './i18n/file.lockers.json'
import {fileCount, type Failure} from './files'
import {nameOf} from './filenames'
import {currentLanguage, number, size, texts} from './kit'
import {CallError} from './tool'

export const tr = texts(strings)

export interface Program {
  id: number, started: string, since: number, name: string, exe: string, program: string, window: string, windows: number, titles: string[], memory: number
  files: string[], held: number, services: string[], closable: boolean, protection: string
}
export interface Reason {path: string, keys: string[]}
export interface Blocker extends Failure {name?: string, id?: number}
export interface Change {path: string, kind: 'new' | 'changed' | 'replaced' | 'gone'}
export interface Plan {
  id: string, roots: string[], files: number, folders: number, size: number, many: boolean, partial: boolean
  programs: Program[], watching: Program[], blockers: Blocker[], changes: Change[]
}
export type Outcome = 'done' | 'waiting' | 'cancelled' | 'blocked' | 'new' | 'changed' | 'force'
export interface Freed {state: Outcome, closed: string[], waiting: Program[], removed: string[], failed: Failure[], plan?: Plan}
export interface Finished {items: {id: number, closed: boolean, key: string}[], cancelled: boolean}

export const mostPrograms = 20
export const keyOf = (item: Program) => `${item.id}:${item.started}`
export const stateOf = (item: Program) => item.protection ? 'protected' : item.closable ? 'closable' : 'forced'

const aliases: Record<string, string> = {javaw: 'java', pythonw: 'python', pwsh: 'powershell', windowsterminal: 'conhost', openconsole: 'conhost', searchfilterhost: 'searchprotocolhost'}

export function hint(exe: string) {
  const stem = exe.toLowerCase().replace(/\.exe$/, ''), key = `hint.${aliases[stem] ?? stem}`
  return key in strings[currentLanguage()] ? tr(key) : ''
}

export const protectionText = (item: Program) => item.protection ? tr('file.lockers.error.' + item.protection) : ''
export const isConsole = (item: Program) => /^(conhost|openconsole|windowsterminal)\.exe$/i.test(item.exe)
const some = (list: string[], total: number, most: number, separator: string) => list.slice(0, most).join(separator) + (total > most ? ` ${tr('free.more', {n: number(total - most)})}` : '')

export function names(list: string[]) {
  const all = [...new Set(list)]
  return some(all, all.length, 6, ', ')
}

export function windowsText(item: Program) {
  if (!item.windows) return ''
  const shown = item.titles.slice(0, 5)
  return [tr.plural('windows', item.windows), shown.length > 0 && some(shown, item.windows, shown.length, '; ')].filter(Boolean).join(': ')
}

export const consentText = (item: Program) => [tr('free.windowless.one', {name: `${item.name} (${item.exe}, ${item.id})`}), isConsole(item) && tr('console')].filter(Boolean).join('. ')
export const changeText = (item: Change) => tr('change.' + item.kind, {path: nameOf(item.path) || item.path})
const labelOf = (item: Program) => item.window ? `${item.name}: ${item.window}` : item.name

export const contentKey = (items: Program[]) => JSON.stringify(items.map(item => ({...item, memory: 0})))

export function describeProgram(item: Program, time: (value: number) => string) {
  const facts = [item.exe, tr('detail.id', {id: item.id}), item.since > 0 && tr('detail.since', {time: time(item.since)}), item.window && tr('detail.window', {title: item.window}),
    item.services.length > 0 && tr('detail.services', {names: names(item.services)})]
  return {facts: facts.filter(Boolean).join(' · '), notes: [hint(item.exe), item.protection ? protectionText(item) : item.closable ? '' : tr('detail.forced')].filter(Boolean)}
}

export const planSummary = (plan: Plan) =>
  tr('free.what', {files: [fileCount(plan.files), plan.folders > 0 && tr('free.folders', {n: number(plan.folders)})].filter(Boolean).join(', '), size: size(plan.size)})

export const blockerText = (item: Blocker) =>
  [item.name ? `${item.name} (${item.id})` : nameOf(item.path), tr.error(new CallError(item.key))].filter(Boolean).join(': ')

export function outcomeText(result: Freed): {text: string, bad: boolean} {
  const closed = names(result.closed)
  if (result.state === 'done') {
    const done = result.removed.length ? tr('free.done', {n: number(result.removed.length)}) + '.' : ''
    const failed = !result.failed.length ? '' : tr(closed ? 'free.failed.closed' : 'free.failed', {n: number(result.failed.length), names: closed})
    return {text: [done, failed].filter(Boolean).join(' '), bad: result.failed.length > 0}
  }
  const main = result.state === 'waiting' ? tr('free.waiting', {names: names(result.waiting.map(labelOf))}) : result.state === 'force' ? tr('free.force.again') : result.state === 'blocked' ? '' : tr('free.' + result.state)
  return {text: [main, closed && tr('free.closed', {names: closed})].filter(Boolean).join(' '), bad: true}
}

import {button, confirmDialog, dropZone, field, h, icon, iconButton, number, size, style, table, type Column, type ToolContext} from './kit'
import {currentLanguage, t} from '../../studio-ui/src/i18n'
import {folderOf, nameOf, unique} from './filenames'
import {common} from './texts'
import {CallError} from './tool'
import type {Data} from '../../studio-ui/src/model'

export interface Failure {path: string, key: string, detail: string}
export interface SkippedPlaces {total: number, items: {path: string, reason: string}[]}
export interface Listed<T> {items: T[], skipped: SkippedPlaces}

const css = `
.tool-page.files > * { flex: none; }
.tool-page.files > .grid, .tool-page.files > .areas { flex: 1 0 200px; }
.file-source { display: flex; }
.file-source .drop-zone { flex: 1; min-width: 0; }
.file-source.chosen .drop-zone { min-height: 0; padding: 6px 10px; flex-direction: row; flex-wrap: wrap; justify-content: flex-start; }
.file-source.chosen .drop-zone > .icon { display: none; }
.file-source.chosen .drop-zone > span:not(.notice, .buttons) { flex: 1 1 160px; min-width: 0; color: var(--text); overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.tool-page.files > .file-source.empty-choice, .tool-page.files > .file-top:has(> .empty-choice) { flex: 1 0 auto; }
.file-source.empty-choice .drop-zone { min-height: 180px; }
.file-source.chosen .button { height: 28px; padding: 0 10px; }
.file-top { display: flex; flex-wrap: wrap; align-items: stretch; gap: 8px; }
.file-top > .file-source { flex: 1 1 380px; min-width: 0; }
.file-top > .select { align-self: center; }
.file-report:empty { display: none; }
.file-options { display: flex; flex-wrap: wrap; align-items: flex-end; gap: 10px 14px; }
.file-options .tool-field > .field, .file-options .tool-field > .select { max-width: 100%; }
.file-check { display: inline-flex; align-items: center; gap: 6px; min-height: var(--v-32); }
.file-tick { accent-color: var(--accentFill); width: 16px; height: 16px; margin: 0; flex: none; }
.grid-cell .file-tick { display: block; }
.file-path { display: block; direction: rtl; text-align: left; overflow: hidden; text-overflow: ellipsis; }
.file-problem { display: inline-block; vertical-align: -2px; }
.file-target { display: flex; align-items: center; gap: 8px; min-height: var(--v-32); }
.file-place { min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.file-password { width: 220px; max-width: 100%; }
.file-foot { display: flex; flex-wrap: wrap; align-items: center; gap: 8px 12px; }
.file-foot .file-state { flex: 1 1 200px; min-width: 0; overflow-wrap: anywhere; }
.file-options > .notice { min-height: var(--v-32); }
.file-undo { display: flex; align-items: center; gap: 8px; min-height: 28px; }
.file-undo > span { min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.file-details summary { cursor: pointer; width: max-content; max-width: 100%; }
.file-details ul { margin: 6px 0 0; padding: 0; list-style: none; max-height: 120px; overflow-y: auto; font-size: var(--type-12); }
.file-details li { overflow-wrap: anywhere; user-select: text; padding: 2px 0; }
`

export const filePage = (...children: Parameters<typeof h>[2][]) => {
  style(css)
  return h('div', {class: 'tool-page files'}, ...children)
}

export const plural = (key: string, count: number) => common.plural(key, count)
export const fileCount = (count: number) => plural('files.count', count)
export const time = (value: number) => new Intl.DateTimeFormat(currentLanguage(), {dateStyle: 'short', timeStyle: 'short'}).format(value)
export const day = (value: number) => new Intl.DateTimeFormat(currentLanguage(), {dateStyle: 'short'}).format(value)
export const options = (...children: Parameters<typeof h>[2][]) => h('div', {class: 'file-options'}, ...children)
export const top = (...children: Parameters<typeof h>[2][]) => h('div', {class: 'file-top'}, ...children)
export const foot = (...children: Parameters<typeof h>[2][]) => h('div', {class: 'file-foot'}, ...children)
export const state = () => h('span', {class: 'small muted file-state', role: 'status'})

export function checkbox(label: string, value: boolean, change: (value: boolean) => void) {
  const input = h('input', {type: 'checkbox', class: 'file-tick', checked: value, onchange: () => change(input.checked)})
  return Object.assign(h('label', {class: 'file-check'}, input, label), {set: (next: boolean) => { input.checked = next }})
}

export function tick(label: string, value: boolean, change: (value: boolean) => void, disabled = false) {
  const input = h('input', {type: 'checkbox', class: 'file-tick', 'aria-label': label, checked: value, disabled, tabindex: -1, onchange: () => change(input.checked)})
  return input
}

export function source(context: ToolContext, settings: {folder?: boolean, both?: boolean, many?: boolean, types?: {title: string, patterns: string[]}[], label?: string, change(paths: string[]): void}) {
  const {folder = false, both = false, many = true} = settings
  let paths = many ? unique(context.files) : context.files.slice(0, 1)
  const element = h('div', {class: 'file-source'})
  const set = (next: string[]) => {
    paths = many ? unique(next) : next.slice(0, 1)
    draw()
    settings.change(paths)
  }
  const add = (files: string[]) => set(many ? [...paths, ...files] : files)
  const draw = () => {
    const chosen = paths.length > 0
    element.className = `file-source ${chosen ? 'chosen' : 'empty-choice'}`
    const label = !chosen ? settings.label ?? t(both ? 'files.drop_any' : folder ? 'tools.drop.folder' : 'tools.drop')
      : paths.length === 1 ? paths[0] : `${plural('files.chosen', paths.length)}: ${folderOf(paths[0])}`
    const zone = dropZone(context, {label, choose: {folder, many, types: folder ? undefined : settings.types}, onFiles: add})
    zone.title = chosen ? paths.slice(0, 20).join('\n') : ''
    if (both) {
      const first = zone.querySelector('.button')!
      const group = h('span', {class: 'buttons'})
      first.replaceWith(group)
      group.append(first, button(t('files.add_folder'), () => void context.chooseFiles({folder: true}).then(add).catch(() => {})))
    }
    if (chosen) zone.append(iconButton('ui.close', t('files.clear'), () => set([])))
    element.replaceChildren(zone)
  }
  draw()
  return {element, paths: () => paths, set, replace: (next: string[]) => { paths = next; draw() }}
}

export function details() {
  const element = h('div', {class: 'file-report'})
  const block = (title: string, lines: string[], total: number, kind = '') => h('details', {class: 'file-details small ' + kind, open: kind === 'danger'}, h('summary', {}, title),
    h('ul', {tabindex: 0}, ...lines.slice(0, 500).map(line => h('li', {}, line)), total > Math.min(500, lines.length) && h('li', {}, t('files.more', {n: number(total - Math.min(500, lines.length))}))))
  return {
    element,
    clear: () => element.replaceChildren(),
    show(skipped?: SkippedPlaces, failed: Failure[] = [], translate = common) {
      element.replaceChildren(...[
        failed.length > 0 && block(plural('files.failed', failed.length), failed.map(item => `${item.path}: ${translate.error(new CallError(item.key, item.detail))}`), failed.length, 'danger'),
        skipped && skipped.total > 0 && block(plural('files.skipped', skipped.total), skipped.items.map(item => `${item.path}: ${t('files.skipped.' + item.reason)}`), skipped.total, 'muted')
      ].filter((item): item is HTMLDetailsElement => !!item))
    }
  }
}

interface UndoInfo {id?: string, time: number, count: number, folder: string}
export interface UndoResult {done: number, failed: Failure[], cancelled: boolean}

export function undoLine(context: ToolContext, run: <T>(work: (signal: AbortSignal) => Promise<T>) => Promise<T>, done: (result: UndoResult) => void, fail: (error: unknown) => void) {
  const text = h('span', {class: 'small muted'})
  let info: UndoInfo | undefined
  const undo = button(t('files.undo'), async () => {
    if (!info?.id) return
    undo.disabled = true
    try {
      done(await run(signal => context.call<UndoResult>('undo', {id: info!.id!}, undefined, signal)))
    } catch (error) {
      fail(error)
    }
    undo.disabled = false
    await refresh()
  }, {small: true, icon: 'ui.reset'})
  const forget = iconButton('ui.close', t('files.undo.forget'), async () => {
    if (info?.id) await context.call('forget', {id: info.id}).catch(fail)
    await refresh()
  }, 14)
  const element = h('div', {class: 'file-undo', hidden: true}, text, undo, forget)
  const refresh = async () => {
    try {
      info = await context.call<UndoInfo>('undo_info')
    } catch {
      info = undefined
    }
    element.hidden = !info?.id
    if (!info?.id) return
    text.textContent = t('files.undo.last', {count: fileCount(info.count), time: time(info.time), folder: info.folder})
    text.title = text.textContent
  }
  void refresh()
  return {element, refresh}
}

export interface Progress extends Data {done: number, total: number, path: string}

export const progressText = (data: Data, bytes = false) => {
  const {done, total, path} = data as Progress
  const shown = bytes ? t('files.progress', {done: size(done), total: size(total)}) : total ? t('files.progress', {done: number(done), total: number(total)}) : fileCount(done)
  return path ? `${shown} · ${nameOf(path)}` : shown
}
export const fraction = (data: Data) => (data as Progress).total ? (data as Progress).done / (data as Progress).total : undefined

export interface Sized {path: string, size: number, modified: number}
export const fileColumns = {
  name: <R extends {path: string}>(): Column<R> => ({id: 'name', title: t('files.name'), text: row => nameOf(row.path), width: 'minmax(0, 3fr)'}),
  folder: <R extends {path: string}>(): Column<R> => ({id: 'folder', title: t('files.folder'), text: row => folderOf(row.path), width: 'minmax(0, 3fr)', cell: row => h('span', {class: 'file-path'}, h('bdi', {}, folderOf(row.path)))}),
  size: <R extends {size: number}>(): Column<R> => ({id: 'size', title: t('files.size'), text: row => size(row.size), width: '84px', align: 'right', compare: (a, b) => a.size - b.size}),
  modified: <R extends {modified: number}>(): Column<R> => ({id: 'modified', title: t('files.modified'), text: row => time(row.modified), cell: row => day(row.modified), width: '80px', align: 'right', compare: (a, b) => a.modified - b.modified})
}

export const ticked = <R extends {path: string}>(chosen: Set<string>, changed: () => void, allowed: (row: R) => boolean = () => true): Column<R> => ({
  id: 'tick', title: '', width: '20px', text: () => '', compare: (a, b) => Number(chosen.has(b.path)) - Number(chosen.has(a.path)),
  cell: row => tick(nameOf(row.path), chosen.has(row.path), value => { value ? chosen.add(row.path) : chosen.delete(row.path); changed() }, !allowed(row))
})

export function spaceTicks<R extends {path: string}>(view: ReturnType<typeof table<R>>, chosen: Set<string>, changed: () => void, allowed: (row: R) => boolean = () => true) {
  view.element.addEventListener('keydown', event => {
    if (event.key !== ' ' || event.target !== view.element) return
    event.preventDefault()
    event.stopImmediatePropagation()
    const rows = view.selected().filter(allowed)
    const on = rows.some(row => !chosen.has(row.path))
    for (const row of rows) on ? chosen.add(row.path) : chosen.delete(row.path)
    changed()
    view.refresh()
  }, {capture: true})
}

export const askRecycle = (count: number, bytes: number) => confirmDialog({
  title: t('files.to_recycle', {count: fileCount(count)}), text: t('files.to_recycle.text', {size: size(bytes)}), confirm: t('files.recycle')
})

export const problemCell = (text: string, problem: string) => h('span', {class: 'danger', title: problem}, icon('ui.error', 14, {class: 'icon file-problem'}), ' ', text)

export function target(context: ToolContext, fail: (error: unknown) => void, options: {title?: string, near?: string, change?: () => void} = {}) {
  let folder = ''
  const text = h('span', {class: 'file-place'}), reset = iconButton('ui.close', options.near ?? t('files.target.reset'), () => { set(''); options.change?.() })
  const set = (next: string) => {
    folder = next
    text.textContent = text.title = folder || (options.near ?? t('files.target.near'))
    reset.hidden = !folder
  }
  const choose = button(t('files.target.other'), () => void context.chooseFiles({folder: true}).then(list => { if (list.length) { set(list[0]); options.change?.() } }).catch(fail), {small: true})
  const element = field(options.title ?? t('files.target'), h('span', {class: 'file-target'}, text, choose, reset))
  set('')
  return {element, folder: () => folder}
}

export function passwordInput(label: string, change: () => void, fresh = false) {
  const input = h('input', {type: 'password', class: 'field file-password', 'aria-label': label, autocomplete: fresh ? 'new-password' : 'off', spellcheck: 'false', oninput: () => change()})
  return input
}

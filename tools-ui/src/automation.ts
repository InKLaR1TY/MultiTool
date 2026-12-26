import strings from './automation-texts.json'
import {button, confirmDialog, errorLine, h, iconButton, page, segmented, style, table, texts, textInput, toolbar, type Column, type Data, type Texts, type ToolContext} from './kit'

export const shared = texts(strings)
export const plain = (value: object) => value as Data
export interface Item {id?: string, title: string, accepts?: string}
export interface PageHands<T> {chosen(): T | undefined, reload(): Promise<void>, redraw(): void, attempt(work: () => Promise<void>): Promise<boolean>}
export interface PageExtra<T> {buttons: HTMLElement[], notes: HTMLElement[], update(item: T | undefined): void, refresh?(): Promise<void>, stop?(): void}
export interface EditorView<T> {element: HTMLElement, value(): T, focus(): void, stop?(): void}
export interface EditorHost {changed(): void, fail(error: unknown): void, save(): Promise<string | undefined>}
interface Removed<T> {item: T | null, index: number, triggers: string[]}

const css = `
.auto-head { flex: none; display: flex; align-items: center; gap: 8px; }
.auto-head h2 { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.auto-form { flex: 1; min-height: 0; overflow-y: auto; display: flex; flex-direction: column; gap: 14px; padding-right: 8px; }
.auto-form > * { flex: none; }
.auto-form .segmented { align-self: flex-start; }
.auto-form h3 { margin: 0; }
.auto-undo { flex: none; display: flex; align-items: center; gap: 12px; }
.auto-foot { flex: none; display: flex; align-items: center; gap: 8px; }
.auto-foot .state { flex: 1; min-width: 0; display: block; }
.auto-try { display: flex; flex-direction: column; gap: 8px; padding-top: 14px; border-top: var(--line) solid var(--border); }
.auto-try .field.area { flex: none; min-height: 72px; }
`

export const copyTitle = (title: string, taken: string[], word: string) => {
  const base = `${title} (${word})`
  for (let n = 1; ; ++n) {
    const next = n === 1 ? base : `${title} (${word} ${n})`
    if (!taken.includes(next)) return next
  }
}
export const fileName = (title: string) => (title.replace(/[\\/:*?"<>|\x00-\x1f]/g, ' ').trim().slice(0, 60) || 'action') + '.json'
export const acceptsName = (value: string) => shared(['files', 'text'].includes(value) ? 'accepts.' + value : 'accepts.none')

export function itemPage<T extends Item>(root: HTMLElement, context: ToolContext, options: {
  tr: Texts, columns: Column<T>[], blank(): T, editor(item: T, host: EditorHost): EditorView<T>, own?(hands: PageHands<T>): PageExtra<T>, deleted?: string
}) {
  const {tr} = options
  style(css)
  const problem = errorLine(shared)
  const undo = h('div', {class: 'small auto-undo', role: 'status', hidden: true})
  let items: T[] = [], close: (() => void) | undefined
  const attempt = async (work: () => Promise<void>) => {
    try {
      problem.hide()
      await work()
      return true
    } catch (error) {
      problem.show(error)
      return false
    }
  }
  const load = async () => {
    items = (await context.call<{items: T[]}>('list')).items
    await extra?.refresh?.()
    list.update(items)
    buttons()
  }
  const chosen = () => list.selected()[0]
  const list = table<T>({
    label: tr('list'), select: 'one', empty: tr('none'), onSelect: () => buttons(), onOpen: item => open(item),
    columns: [{id: 'title', title: shared('title'), text: item => item.title, width: 'minmax(140px, 1fr)'},
      ...options.own ? [] : [{id: 'accepts', title: shared('accepts'), text: (item: T) => acceptsName(item.accepts ?? ''), width: '110px'}], ...options.columns]
  })
  const change = button(shared('change'), () => open(chosen()), {icon: 'ui.edit'})
  const copy = button(shared('copy'), () => {
    const item = structuredClone(chosen())
    delete item.id
    item.title = copyTitle(item.title, items.map(other => other.title), shared('copy.word'))
    open(item, true)
  })
  const share = button(shared('export'), () => void attempt(async () => {
    const item = chosen()
    const path = await context.chooseSave({name: fileName(item.title), types: [{title: shared('file.type'), patterns: ['*.json']}]})
    if (path) await context.call('export', {item: plain(item), path})
  }))
  const remove = async () => {
    const item = chosen()
    if (!item) return
    await attempt(async () => {
      const gone = await context.call<Removed<T>>('remove', {id: item.id!})
      await load()
      if (!gone.item) return
      const {triggers} = gone
      undo.replaceChildren(h('span', {}, (options.deleted ?? shared('deleted')).replace('{title}', () => item.title) + (triggers.length ? ' ' + shared('deleted.triggers', {n: triggers.length}) : '')),
        button(shared('undo'), () => void attempt(async () => {
          await context.call('restore', {item: plain(gone.item!), index: gone.index})
          undo.hidden = true
          await load()
        }), {small: true}))
      undo.hidden = false
    })
  }
  const discard = button(shared('delete'), () => void remove(), {icon: 'ui.trash'})
  list.element.addEventListener('keydown', event => { if (event.key === 'Delete') void remove() })
  const buttons = () => {
    change.disabled = copy.disabled = share.disabled = discard.disabled = !chosen()
    extra?.update(chosen())
  }
  const redraw = () => {
    const id = chosen()?.id
    list.update(items)
    const same = list.rows().find(row => row.id === id)
    if (same) list.choose([same])
    buttons()
  }
  const extra = options.own?.({chosen, reload: load, redraw, attempt})
  const bring = () => attempt(async () => {
    const [path] = await context.chooseFiles({types: [{title: shared('file.type'), patterns: ['*.json']}]})
    if (path) open(await context.call<T>('import', {path}), true)
  })
  const main = page(toolbar(button(tr('new'), () => open(options.blank(), true), {kind: 'primary', icon: 'ui.plus'}), ...extra ? [] : [button(shared('import'), () => void bring())]),
    problem.element, list.element, undo, ...extra?.notes ?? [], toolbar(...extra?.buttons ?? [], change, copy, ...extra ? [] : [share], discard), h('p', {class: 'small muted'}, tr('note')))

  const open = (source: T, fresh = false) => {
    if (!source) return
    undo.hidden = true
    let item = structuredClone(source), dirty = false
    const trouble = errorLine(shared), state = h('span', {class: 'small muted state', role: 'status'})
    const mark = (flag: boolean) => {
      dirty = flag
      if (flag) state.textContent = ''
      save.disabled = !flag && !!item.id
      context.unsaved(flag, store)
    }
    let storing: Promise<string | undefined> | undefined
    const store = () => storing ??= send().finally(() => { storing = undefined })
    const send = async (): Promise<string | undefined> => {
      if (!dirty && item.id) return item.id
      save.disabled = true
      trouble.hide()
      try {
        const sent = {...view.value(), ...item.id && {id: item.id}}
        const saved = await context.call<T>('save', {item: plain(sent), change: !!item.id})
        item = saved
        const {id: _, ...now} = {...view.value(), id: saved.id}, {id: __, ...then} = sent
        mark(JSON.stringify(now) !== JSON.stringify(then))
        if (!dirty) state.textContent = shared('saved')
        title.textContent = saved.title
        return saved.id
      } catch (error) {
        trouble.show(error)
        save.disabled = false
        return undefined
      }
    }
    const save = button(shared('save'), () => void store(), {kind: 'primary'})
    const leave = async () => {
      if (dirty && !await confirmDialog({title: shared('leave.title'), text: shared('leave.text'), confirm: shared('leave.confirm'), danger: true})) return
      done()
      root.replaceChildren(main)
      await attempt(load)
      const same = list.rows().find(row => row.id === item.id)
      if (same) list.choose([same])
      list.element.focus()
    }
    const done = () => {
      view.stop?.()
      context.unsaved(false)
      close = undefined
    }
    const title = h('h2', {}, item.title || tr('new'))
    const view = options.editor(item, {changed: () => mark(true), fail: trouble.show, save: store})
    const sheet = page(h('div', {class: 'auto-head'}, iconButton('ui.back', shared('back'), () => void leave()), title), trouble.element, view.element,
      h('div', {class: 'auto-foot'}, state, button(shared('close'), () => void leave()), save))
    sheet.addEventListener('keydown', event => {
      if (event.code === 'KeyS' && event.ctrlKey) { event.preventDefault(); void store() }
      else if (event.key === 'Escape' && !event.defaultPrevented && !document.querySelector('dialog[open], .popover')) { event.preventDefault(); void leave() }
    })
    close = done
    root.replaceChildren(sheet)
    if (fresh) mark(true)
    else save.disabled = true
    view.focus()
  }
  root.append(main)
  buttons()
  void attempt(load).then(() => list.element.focus())
  return () => { extra?.stop?.(); close?.() }
}

export const nameField = (value: string, change: (value: string) => void) => textInput(shared('title'), value, change, {limit: 80, width: 360, placeholder: shared('title.hint')}) as HTMLInputElement
export const acceptsField = (choices: string[], value: string, change: (value: string) => void) =>
  segmented(shared('accepts'), choices.map(id => [id, acceptsName(id)] as [string, string]), value, change)

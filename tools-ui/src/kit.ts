import {button, iconButton} from '../../studio-ui/src/controls'
import {h, icon, uid, type Child} from '../../studio-ui/src/dom'
import {t} from '../../studio-ui/src/i18n'
import {common, type Texts} from './texts'
import type {ChooseOptions, ToolContext} from './tool'
import {range, visibleRows} from './window'

export * from '../../studio-ui/src/controls'
export {h, svg, icon, uid, type Child} from '../../studio-ui/src/dom'
export type {Data, Value} from '../../studio-ui/src/model'
export {currentLanguage, t} from '../../studio-ui/src/i18n'
export {texts, number, size, type Strings, type Texts} from './texts'
export * from './tool'

export const toolbar = (...children: Child[]) => h('div', {class: 'toolbar'}, ...children)
export const page = (...children: Child[]) => h('div', {class: 'tool-page'}, ...children)
export const field = (label: string, control: Child) => h('div', {class: 'tool-field'}, h('span', {class: 'small muted'}, label), control)

export function style(css: string) {
  const element = h('style', {}, css)
  document.head.append(element)
  return () => element.remove()
}

export function copyButton(context: ToolContext, value: () => string, options: {label?: string, small?: boolean, secret?: boolean} = {}) {
  const label = options.label ?? t('tools.copy')
  let timer: ReturnType<typeof setTimeout> | undefined
  const element: HTMLButtonElement = button(label, async () => {
    const show = (text: string, failed: boolean) => {
      element.lastChild!.textContent = text
      element.classList.toggle('danger', failed)
      clearTimeout(timer)
      timer = setTimeout(() => {
        element.lastChild!.textContent = label
        element.classList.remove('danger')
      }, 1600)
    }
    try {
      await context.copy(value(), options.secret)
      show(t('tools.copied'), false)
    } catch (error) {
      show(common.error(error), true)
    }
  }, {icon: 'ui.copy', small: options.small})
  return element
}

export interface Column<R> {
  id: string
  title: string
  text(row: R): string
  width?: string
  align?: 'right'
  mono?: boolean
  cell?(row: R): Child
  compare?(a: R, b: R): number
}

export interface TableOptions<R> {
  label: string
  columns: Column<R>[]
  rows?: R[]
  select?: 'one' | 'many'
  empty?: string
  onSelect?(rows: R[]): void
  onOpen?(row: R): void
}

export function table<R>(options: TableOptions<R>) {
  const {columns} = options
  const order = new Intl.Collator(undefined, {numeric: true, sensitivity: 'base'})
  let source = options.rows ?? [], rows = source
  let sorted: {column: Column<R>, down: boolean} | undefined
  let active = 0, anchor = 0, frame = 0
  let chosen = new Set<R>()
  const name = uid()
  const template = columns.map(column => column.width ?? 'minmax(0, 1fr)').join(' ')
  const body = h('div', {class: 'grid-rows', role: 'rowgroup'})
  const space = h('div', {class: 'grid-space', role: 'presentation'}, body)
  const head = h('div', {class: 'grid-head', role: 'row'})
  const view = h('div', {class: 'grid-view', role: 'presentation'}, space)
  const blank = h('div', {class: 'empty'}, options.empty ?? t('tools.empty'))
  const element = h('div', {
    class: 'grid', role: 'grid', tabindex: 0, 'aria-label': options.label, 'aria-colcount': columns.length,
    'aria-multiselectable': options.select === 'many' ? 'true' : undefined
  }, head, view, blank)
  element.style.setProperty('--columns', template)
  const height = () => parseFloat(getComputedStyle(element).getPropertyValue('--v-32')) || 32

  const draw = () => {
    frame = 0
    const line = height()
    const {first, last} = visibleRows(view.scrollTop, view.clientHeight, line, rows.length)
    space.style.height = rows.length * line + 'px'
    body.style.transform = `translateY(${first * line}px)`
    body.replaceChildren(...rows.slice(first, last).map((row, offset) => {
      const index = first + offset
      return h('div', {
        class: `grid-row${index === active ? ' active' : ''}`, role: 'row', id: `${name}-${index}`, 'data-index': index, 'aria-rowindex': index + 2,
        'aria-selected': options.select ? String(chosen.has(row)) : undefined
      }, ...columns.map(column => h('span', {
        class: `grid-cell${column.align ? ' right' : ''}${column.mono ? ' mono' : ''}`, role: 'gridcell', title: column.text(row)
      }, column.cell ? column.cell(row) : column.text(row))))
    }))
    if (rows.length && active >= first && active < last) element.setAttribute('aria-activedescendant', `${name}-${active}`)
    else element.removeAttribute('aria-activedescendant')
  }
  const later = () => { frame ||= requestAnimationFrame(draw) }
  const drawHead = () => head.replaceChildren(...columns.map(column => {
    const mine = sorted?.column === column
    return h('button', {
      type: 'button', role: 'columnheader', class: `grid-title${column.align ? ' right' : ''}`, tabindex: -1,
      'aria-sort': mine ? sorted!.down ? 'descending' : 'ascending' : 'none', onclick: () => sort(column, mine ? !sorted!.down : false)
    }, column.title, mine && icon('ui.chevron_down', 14, {class: `icon${sorted!.down ? '' : ' up'}`}))
  }))
  const arrange = () => {
    if (!sorted) { rows = source; return }
    const {column, down} = sorted
    const compare = column.compare ?? ((a: R, b: R) => order.compare(column.text(a), column.text(b)))
    rows = [...source].sort((a, b) => down ? compare(b, a) : compare(a, b))
  }
  const sort = (column: Column<R>, down: boolean) => {
    sorted = {column, down}
    arrange()
    drawHead()
    draw()
  }
  const announce = () => {
    draw()
    options.onSelect?.(rows.filter(row => chosen.has(row)))
  }
  const reveal = () => {
    const line = height(), top = active * line
    if (top < view.scrollTop) view.scrollTop = top
    else if (top + line > view.scrollTop + view.clientHeight) view.scrollTop = top + line - view.clientHeight
  }
  const pick = (index: number, keys: {shift: boolean, toggle: boolean, keep?: boolean}) => {
    if (!rows.length) return
    active = Math.max(0, Math.min(rows.length - 1, index))
    reveal()
    if (!options.select || keys.keep) { draw(); return }
    const many = options.select === 'many'
    if (many && keys.shift) chosen = new Set(range(rows, anchor, active))
    else if (many && keys.toggle) {
      chosen.has(rows[active]) ? chosen.delete(rows[active]) : chosen.add(rows[active])
      anchor = active
    } else {
      chosen = new Set([rows[active]])
      anchor = active
    }
    announce()
  }
  const indexOf = (event: Event) => {
    const row = (event.target as Element).closest<HTMLElement>('.grid-row')
    return row ? Number(row.dataset.index) : -1
  }
  view.addEventListener('scroll', later)
  view.addEventListener('click', event => {
    const index = indexOf(event)
    if (index >= 0 && !(event.target as Element).closest('button, input, select, a')) pick(index, {shift: event.shiftKey, toggle: event.ctrlKey})
  })
  view.addEventListener('dblclick', event => {
    const index = indexOf(event)
    if (index >= 0) options.onOpen?.(rows[index])
  })
  element.addEventListener('keydown', event => {
    if (event.target !== element) return
    const step = Math.max(1, Math.floor(view.clientHeight / height()) - 1)
    const moves: Record<string, number> = {ArrowDown: active + 1, ArrowUp: active - 1, PageDown: active + step, PageUp: active - step, Home: 0, End: rows.length - 1}
    if (event.key in moves) pick(moves[event.key], {shift: event.shiftKey, toggle: false, keep: event.ctrlKey})
    else if (event.key === ' ') pick(active, {shift: false, toggle: true})
    else if (event.key === 'Enter' && rows[active]) options.onOpen?.(rows[active])
    else if (event.code === 'KeyA' && event.ctrlKey && options.select === 'many') { chosen = new Set(rows); announce() }
    else return
    event.preventDefault()
  })
  new ResizeObserver(later).observe(view)

  const show = () => {
    blank.hidden = rows.length > 0
    view.hidden = head.hidden = !rows.length
    element.setAttribute('aria-rowcount', String(rows.length + 1))
  }
  const update = (next: R[]) => {
    source = next
    arrange()
    const kept = new Set(rows)
    const before = chosen.size
    chosen = new Set([...chosen].filter(row => kept.has(row)))
    active = Math.max(0, Math.min(active, rows.length - 1))
    anchor = Math.min(anchor, active)
    show()
    later()
    if (chosen.size !== before) options.onSelect?.(rows.filter(row => chosen.has(row)))
  }
  drawHead()
  show()
  later()
  return {
    element, update, refresh: later, sort: (id: string, down = false) => sort(columns.find(column => column.id === id)!, down),
    rows: () => rows, selected: () => rows.filter(row => chosen.has(row)),
    choose: (next: Iterable<R>) => { chosen = new Set(next); announce() }
  }
}

export interface PairOptions {
  value?: string
  input?: string
  output?: string
  placeholder?: string
  onInput(value: string): void
}

export function textPair(context: ToolContext, options: PairOptions) {
  const area = (label: string, readonly: boolean) => h('textarea', {
    class: 'field area', 'aria-label': label, readonly, spellcheck: 'false', autocomplete: 'off', placeholder: readonly ? undefined : options.placeholder
  })
  const from = options.input ?? t('tools.input'), to = options.output ?? t('tools.output')
  const input = area(from, false), output = area(to, true)
  const problem = h('div', {class: 'notice danger', role: 'alert', hidden: true})
  input.value = options.value ?? ''
  input.addEventListener('input', () => options.onInput(input.value))
  const copy = copyButton(context, () => output.value, {small: true})
  const clear = button(t('tools.clear'), () => { input.value = ''; input.focus(); options.onInput('') }, {small: true, kind: 'ghost'})
  const side = (label: string, action: HTMLElement, box: HTMLElement, note?: HTMLElement) =>
    h('section', {class: 'area-side'}, h('div', {class: 'area-head'}, h('h2', {}, label), action), box, note)
  const element = h('div', {class: 'areas'}, side(from, clear, input), side(to, copy, output, problem))
  return {
    element, input, output,
    show: (value: string) => { output.value = value; problem.hidden = true },
    fail: (message: string) => { problem.replaceChildren(icon('ui.error', 14), message); problem.hidden = false }
  }
}

export function dropZone(context: ToolContext, options: {onFiles(files: string[]): void, choose?: ChooseOptions, label?: string}) {
  const folder = options.choose?.folder ?? false
  const problem = h('span', {class: 'notice danger', role: 'alert', hidden: true})
  const give = async (files: Promise<string[]>) => {
    problem.hidden = true
    try {
      const list = await files
      if (list.length) options.onFiles(list)
    } catch (error) {
      problem.textContent = common.error(error)
      problem.hidden = false
    }
  }
  const element = h('div', {class: 'drop-zone'}, icon('ui.folder', 24), h('span', {}, options.label ?? t(folder ? 'tools.drop.folder' : 'tools.drop')),
    button(t(folder ? 'tools.choose_folder' : 'tools.choose_files'), () => void give(context.chooseFiles({many: !folder, ...options.choose}))), problem)
  let depth = 0
  const mark = (value: number) => {
    depth = Math.max(0, value)
    element.classList.toggle('over', depth > 0)
  }
  element.addEventListener('dragenter', event => { event.preventDefault(); mark(depth + 1) })
  element.addEventListener('dragover', event => {
    event.preventDefault()
    if (event.dataTransfer) event.dataTransfer.dropEffect = 'copy'
  })
  element.addEventListener('dragleave', () => mark(depth - 1))
  element.addEventListener('drop', event => {
    event.preventDefault()
    mark(0)
    if (event.dataTransfer?.files.length) void give(context.dropped(event.dataTransfer.files))
  })
  return element
}

export function progressLine() {
  const bar = h('div', {class: 'progress-bar'})
  const track = h('div', {class: 'progress-track', role: 'progressbar', 'aria-valuemin': 0, 'aria-valuemax': 100}, bar)
  const label = h('span', {class: 'small muted progress-label', role: 'status'})
  let controller: AbortController | undefined
  const stop = button(t('tools.cancel'), () => { stop.disabled = true; controller?.abort() }, {small: true})
  const element = h('div', {class: 'progress', hidden: true}, label, track, stop)
  const show = (text: string, fraction?: number) => {
    label.textContent = text
    track.classList.toggle('unknown', fraction === undefined)
    if (fraction === undefined) { track.removeAttribute('aria-valuenow'); bar.style.width = ''; return }
    const percent = Math.round(Math.max(0, Math.min(1, fraction)) * 100)
    track.setAttribute('aria-valuenow', String(percent))
    bar.style.width = percent + '%'
  }
  return {
    element, show,
    busy: () => !!controller,
    cancel: () => controller?.abort(),
    async run<T>(work: (signal: AbortSignal) => Promise<T>, text = t('tools.working')): Promise<T> {
      controller?.abort()
      const mine = controller = new AbortController()
      stop.disabled = false
      element.hidden = false
      show(text)
      try {
        return await work(mine.signal)
      } finally {
        if (controller === mine) {
          controller = undefined
          element.hidden = true
        }
      }
    }
  }
}

export const emptyState = (text = t('tools.empty'), ...actions: Child[]) => h('div', {class: 'empty state'}, h('p', {}, text), ...actions)

export function errorState(error: unknown, options: {texts?: Texts, retry?: () => void} = {}) {
  return h('div', {class: 'empty state', role: 'alert'}, h('p', {class: 'notice danger'}, icon('ui.error'), (options.texts ?? common).error(error)),
    options.retry && button(t('tools.retry'), options.retry))
}

export function errorLine(translate: Texts = common) {
  const text = h('span', {})
  const element = h('div', {class: 'notice danger error-line', role: 'alert', hidden: true}, icon('ui.error', 14), text,
    iconButton('ui.close', t('tools.close'), () => { element.hidden = true }, 14))
  return {
    element,
    show(error: unknown) {
      if (error instanceof Object && 'cancelled' in error && error.cancelled) return
      text.textContent = translate.error(error)
      element.hidden = false
    },
    hide: () => { element.hidden = true }
  }
}

export function confirmDialog(options: {title: string, text?: string, details?: Child, confirm: string, danger?: boolean, gates?: HTMLInputElement[]}): Promise<boolean> {
  return new Promise(resolve => {
    const title = uid()
    const finish = (answer: boolean) => { dialog.close(); dialog.remove(); before?.focus(); resolve(answer) }
    const before = document.activeElement as HTMLElement | null
    const cancel = button(t('tools.cancel'), () => finish(false))
    const confirm = button(options.confirm, () => finish(true), {kind: options.danger ? 'danger-fill' : 'primary'})
    const dialog = h('dialog', {class: 'dialog', 'aria-labelledby': title}, h('h2', {id: title}, options.title), options.text && h('p', {}, options.text), options.details,
      h('div', {class: 'dialog-buttons'}, confirm, cancel))
    const check = () => { confirm.disabled = !!options.gates?.some(gate => !gate.checked) }
    for (const gate of options.gates ?? []) gate.addEventListener('change', check)
    check()
    dialog.addEventListener('cancel', event => { event.preventDefault(); finish(false) })
    document.body.append(dialog)
    dialog.showModal()
    cancel.focus()
  })
}

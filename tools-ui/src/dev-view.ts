import {button, errorLine, h, icon, iconButton, page, textPair, toolbar, type Child, type Texts, type ToolContext} from './kit'
import {place, PlaceError} from './dev-json'
import {t} from '../../studio-ui/src/i18n'
import {CallError} from './tool'

export const fileLimit = 20 * 1024 * 1024

export function readBytes(bytes: Uint8Array): string {
  if (bytes[0] === 0xFF && bytes[1] === 0xFE) return new TextDecoder('utf-16le').decode(bytes)
  if (bytes[0] === 0xFE && bytes[1] === 0xFF) return new TextDecoder('utf-16be').decode(bytes)
  try {
    return new TextDecoder('utf-8', {fatal: true}).decode(bytes)
  } catch {
    return new TextDecoder('windows-1251').decode(bytes)
  }
}

export function fileSource(target: HTMLElement, onFile: (file: File) => void | Promise<void>, onError: (error: unknown) => void, limit = fileLimit) {
  const take = async (file?: File) => {
    if (!file) return
    try {
      if (file.size > limit) throw new CallError('tools.error.too_large', file.name)
      await onFile(file)
    } catch (error) {
      onError(error instanceof CallError ? error : new CallError('tools.error.io', file.name))
    }
  }
  const input = h('input', {type: 'file', hidden: true, onchange: () => { void take(input.files?.[0]); input.value = '' }})
  target.addEventListener('dragover', event => {
    if (!event.dataTransfer?.types.includes('Files')) return
    event.preventDefault()
    event.dataTransfer.dropEffect = 'copy'
  })
  target.addEventListener('drop', event => {
    if (!event.dataTransfer?.files.length) return
    event.preventDefault()
    void take(event.dataTransfer.files[0])
  })
  return h('span', {}, input, button(t('tools.open_file'), () => input.click(), {icon: 'ui.folder'}))
}

export const textSource = (target: HTMLElement, onText: (text: string) => void, onError: (error: unknown) => void) =>
  fileSource(target, async file => onText(readBytes(new Uint8Array(await file.arrayBuffer()))), onError)

export function lazy(work: () => void, size: () => number) {
  let timer: ReturnType<typeof setTimeout> | undefined
  const now = () => { clearTimeout(timer); timer = undefined; work() }
  return Object.assign(() => {
    const amount = size()
    if (amount < 20000) return now()
    clearTimeout(timer)
    timer = setTimeout(now, amount < 500000 ? 200 : 700)
  }, {now, stop: () => clearTimeout(timer)})
}

export function showPlace(area: HTMLTextAreaElement, offset: number) {
  const end = Math.min(area.value.length, offset + 1)
  area.focus()
  area.setSelectionRange(offset, offset)
  area.blur()
  area.focus()
  area.setSelectionRange(offset, end)
}

export function fields(...children: Child[]) {
  const element = toolbar(...children)
  element.classList.add('fields')
  return element
}

export interface ValueRow {label: string, value: string, plain?: boolean, before?: Child}

export function valueRows(context: ToolContext, label: string, onError: (error: unknown) => void) {
  const element = h('div', {class: 'value-rows', role: 'group', 'aria-label': label})
  let shown = '', cells: HTMLElement[] = []
  return {
    element,
    show(rows: ValueRow[]) {
      const next = JSON.stringify(rows.map(row => [row.label, row.plain]))
      if (next === shown && !rows.some(row => row.before)) {
        rows.forEach((row, index) => { if (cells[index].textContent !== row.value) cells[index].textContent = row.value })
        return
      }
      shown = next
      cells = rows.map(row => h('span', {class: `value${row.plain ? ' plain' : ''}`}, row.before, row.value))
      element.replaceChildren(...rows.flatMap((row, index) => {
        const copy = iconButton('ui.copy', `${t('tools.copy')}: ${row.label}`, async () => {
          try {
            await context.copy(cells[index].textContent ?? '')
            copy.replaceChildren(icon('ui.check'))
            setTimeout(() => copy.replaceChildren(icon('ui.copy')), 1200)
          } catch (error) {
            onError(error)
          }
        })
        return [h('span', {class: 'small muted'}, row.label), cells[index], h('span', {}, copy)]
      }))
    }
  }
}

export function redraw(container: HTMLElement, ...children: Child[]) {
  const active = container.contains(document.activeElement) ? document.activeElement! : undefined
  const label = active && (active.closest('.segmented') ?? active).getAttribute('aria-label')
  container.replaceChildren(...children.filter((child): child is Element | Text | string => !!child))
  if (!label) return
  const next = [...container.querySelectorAll<HTMLElement>('[aria-label]')].find(item => item.getAttribute('aria-label') === label)
  const target = next?.matches('.segmented') ? next.querySelector<HTMLElement>('[aria-checked=true]') : next
  target?.focus()
}

export const line = (...children: Child[]) => h('div', {class: 'tool-line'}, ...children)

export interface FormatterOptions {
  tr: Texts
  source: string
  placeholder: string
  controls: Child[]
  convert(text: string): {output: string, status: string}
}

export function formatter(root: HTMLElement, context: ToolContext, options: FormatterOptions) {
  const {tr} = options
  const problem = errorLine(tr)
  let offset = 0
  const pair = textPair(context, {value: context.text, input: options.source, placeholder: options.placeholder, onInput: () => update()})
  const status = h('div', {class: 'small muted', role: 'status'})
  const locate = button(tr('show'), () => showPlace(pair.input, offset), {small: true})
  const convert = () => {
    const text = pair.input.value
    locate.hidden = true
    status.textContent = ''
    pair.show('')
    if (!text.trim()) return
    try {
      const result = options.convert(text)
      pair.show(result.output)
      status.textContent = result.status
    } catch (error) {
      if (!(error instanceof PlaceError)) return pair.fail(tr.error(error))
      offset = error.offset
      locate.hidden = false
      pair.fail(tr('place', {...place(text, offset), text: tr('error.' + error.code, {found: error.found})}))
    }
  }
  const update = lazy(convert, () => pair.input.value.length)
  root.append(page(
    fields(...options.controls, textSource(pair.element, text => { pair.input.value = text; problem.hide(); update.now() }, problem.show)),
    problem.element, pair.element, line(status, locate)
  ))
  update.now()
  pair.input.focus()
  return update
}

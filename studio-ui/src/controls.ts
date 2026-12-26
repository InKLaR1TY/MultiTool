import {h, icon, uid, type Child} from './dom'
import {s} from './i18n'
import {hotkeyText, recordKey} from './model'
import {chooser, popover} from './popover'

type ButtonKind = 'primary' | 'secondary' | 'ghost' | 'danger' | 'danger-fill' | 'ghost danger'

export function button(label: string, onclick: (event: Event) => void, options: {kind?: ButtonKind, icon?: string, disabled?: boolean, small?: boolean} = {}) {
  return h('button', {type: 'button', class: `button ${options.kind ?? 'secondary'}${options.small ? ' small' : ''}`, disabled: options.disabled, onclick},
    options.icon && icon(options.icon), label)
}

export function iconButton(id: string, label: string, onclick: (event: Event) => void, size = 16) {
  return h('button', {type: 'button', class: 'icon-button', 'aria-label': label, title: label, onclick}, icon(id, size))
}

export function toggle(label: string, value: boolean, change: (value: boolean) => void | Promise<boolean>, disabled = false) {
  const control = h('button', {type: 'button', class: 'toggle', role: 'switch', 'aria-label': label, 'aria-checked': String(value), disabled})
  control.addEventListener('click', async () => {
    const next = control.getAttribute('aria-checked') !== 'true'
    control.setAttribute('aria-checked', String(next))
    if (await change(next) === false) control.setAttribute('aria-checked', String(!next))
  })
  return control
}

export function segmented<T extends string>(label: string, options: [T, string][], value: T, change: (value: T) => void) {
  const group = h('div', {class: 'segmented', role: 'radiogroup', 'aria-label': label})
  const pick = (next: T, focus: boolean) => {
    for (const item of group.children as HTMLCollectionOf<HTMLElement>) {
      const chosen = item.dataset.value === next
      item.setAttribute('aria-checked', String(chosen))
      item.tabIndex = chosen ? 0 : -1
      if (chosen && focus) item.focus()
    }
    change(next)
  }
  for (const [id, title] of options) {
    group.append(h('button', {
      type: 'button', role: 'radio', 'data-value': id, 'aria-checked': String(id === value), tabindex: id === value ? 0 : -1,
      onclick: () => pick(id, false)
    }, h('span', {'data-title': title}, title)))
  }
  if (!options.some(([id]) => id === value)) (group.firstElementChild as HTMLElement).tabIndex = 0
  group.addEventListener('keydown', event => {
    const step = {ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1}[event.key]
    if (!step) return
    event.preventDefault()
    const index = options.findIndex(([id]) => id === (event.target as HTMLElement).dataset.value)
    pick(options[(index + step + options.length) % options.length][0], true)
  })
  return group
}

export function select(label: string, options: [string, string][], value: string, change: (value: string) => void, width = 180) {
  const control = h('select', {'aria-label': label, onchange: () => change(control.value)},
    ...options.map(([id, title]) => h('option', {value: id, selected: id === value}, title)))
  const box = h('span', {class: 'select'}, control, icon('ui.chevron_down', 14))
  box.style.width = width + 'px'
  return box
}

export function slider(label: string, value: number, low: number, high: number, unit: string, change: (value: number) => void) {
  const range = h('input', {type: 'range', min: low, max: high, step: 1, value, 'aria-label': label, 'aria-valuetext': `${value} ${unit}`})
  const number = h('input', {type: 'text', inputmode: 'numeric', class: 'bare', value, 'aria-label': `${label}${unit && ', ' + unit}`})
  const show = (next: number) => {
    range.value = String(next)
    range.setAttribute('aria-valuetext', `${next} ${unit}`)
    range.style.setProperty('--fill', (next - low) / (high - low) * 100 + '%')
    number.value = String(next)
  }
  let current = value
  const apply = (next: number) => {
    next = Math.max(low, Math.min(high, Math.round(next)))
    show(next)
    if (next === current) return
    current = next
    change(next)
  }
  range.addEventListener('input', () => apply(range.valueAsNumber))
  range.addEventListener('keydown', event => {
    const step = {PageUp: 10, PageDown: -10}[event.key]
    if (step) { event.preventDefault(); apply(current + step) }
  })
  number.addEventListener('change', () => apply(/^\d+$/.test(number.value.trim()) ? Number(number.value) : current))
  number.addEventListener('keydown', event => {
    const step = {ArrowUp: 1, ArrowDown: -1, PageUp: 10, PageDown: -10}[event.key]
    if (step) { event.preventDefault(); apply(current + step) }
  })
  show(value)
  return h('span', {class: 'slider'}, range, h('label', {class: 'field number'}, number, unit && h('span', {class: 'muted'}, unit)))
}

export function textInput(label: string, value: string, change: (value: string) => void,
  options: {width?: number, placeholder?: string, mono?: boolean, limit?: number, valid?: (value: string) => boolean, message?: string, live?: boolean} = {}) {
  const input = h('input', {
    type: 'text', class: `field${options.mono ? ' mono' : ''}`, value, placeholder: options.placeholder, maxlength: options.limit,
    'aria-label': label, spellcheck: 'false', autocomplete: 'off'
  })
  if (options.width) input.style.width = options.width + 'px'
  const error = options.message ? h('span', {class: 'notice danger', role: 'alert', hidden: true}, icon('ui.error', 14), options.message) : undefined
  const check = () => {
    const valid = options.valid?.(input.value.trim()) ?? true
    input.setAttribute('aria-invalid', String(!valid))
    if (error) error.hidden = valid
    return valid
  }
  let last = value
  const commit = () => {
    const next = input.value.trim()
    if (check() && next !== last) change(last = next)
  }
  input.addEventListener(options.live === false ? 'change' : 'input', commit)
  return error ? h('span', {class: 'stack'}, input, error) : input
}

export function confirmButton(label: string, question: string, confirm: string, action: () => void, kind: ButtonKind = 'danger') {
  const box = h('span', {class: 'confirm'})
  const rest = (focus = false) => {
    const start = button(label, ask, {kind})
    box.replaceChildren(start)
    if (focus) start.focus()
  }
  const ask = () => {
    const cancel = button(s('cancel'), () => rest(true), {kind: 'ghost'})
    box.replaceChildren(h('span', {class: 'small muted'}, question),
      button(confirm, () => { rest(true); action() }, {kind: 'danger-fill'}), cancel)
    cancel.focus()
  }
  box.addEventListener('keydown', event => { if (event.key === 'Escape' && box.childElementCount > 1) { event.stopPropagation(); rest(true) } })
  rest()
  return box
}

export const processName = (text: string): string => {
  if (!text || /[/\\:*?"><|\x00-\x1f]/.test(text)) return ''
  const name = /\.exe$/i.test(text) ? text : text + '.exe'
  return name.length > 4 && new TextEncoder().encode(name).length <= 260 ? name : ''
}

export function chooseProcess(anchor: HTMLElement, label: string, processes: string[], pick: (name: string) => void) {
  chooser(anchor, label, processes.map(id => ({id, title: id})), pick,
    {width: 280, height: 320, placeholder: s('process.placeholder'), empty: s('process.empty'), custom: processName})
}

export function chips(label: string, values: string[], processes: string[], change: (values: string[]) => void) {
  const box = h('span', {class: 'chips', role: 'group', 'aria-label': label})
  const update = (next: string[]) => {
    values = next
    change(next)
    render()
    box.querySelector<HTMLElement>('.add')!.focus()
  }
  const render = () => {
    const add = button(s('add'), () => {
      const used = values.map(name => name.toLowerCase())
      chooseProcess(add, label, processes.filter(name => !used.includes(name.toLowerCase())),
        name => { if (!used.includes(name.toLowerCase())) update([...values, name]) })
    }, {kind: 'ghost', icon: 'ui.plus', small: true})
    add.classList.add('add')
    box.replaceChildren(...values.map(name => h('span', {class: 'chip'}, name,
      h('button', {type: 'button', 'aria-label': s('remove_name', {name}), onclick: () => update(values.filter(value => value !== name))}, icon('ui.close', 14)))), add)
  }
  render()
  return box
}

export function recorder(label: string, value: string, test: (key: string) => Promise<string>, change: (key: string) => void) {
  const error = h('span', {class: 'notice danger', role: 'alert', id: uid(), hidden: true})
  const keys = h('button', {type: 'button', class: 'keys', 'aria-describedby': error.id})
  const box = h('span', {class: 'recorder'}, keys)
  let recording = false
  const render = () => {
    box.classList.toggle('recording', recording)
    const parts = hotkeyText(value)
    keys.setAttribute('aria-label', `${label}: ${recording ? s('hotkey.press') : parts.join(' + ') || s('hotkey.none')}`)
    keys.replaceChildren(...recording ? [h('span', {class: 'muted'}, s('hotkey.press'))]
      : parts.length ? parts.map(part => h('kbd', {}, part)) : [h('span', {class: 'muted'}, s('hotkey.none'))])
  }
  const stop = () => { recording = false; render() }
  const apply = async (next: string) => {
    stop()
    const message = next === value ? '' : await test(next)
    error.hidden = !message
    box.classList.toggle('invalid', !!message)
    error.replaceChildren(icon('ui.error', 14), message)
    if (message || next === value) return
    value = next
    render()
    change(next)
  }
  keys.addEventListener('click', () => { recording = !recording; render() })
  keys.addEventListener('blur', stop)
  keys.addEventListener('keydown', event => {
    if (!recording || event.key === 'Tab' && !event.ctrlKey && !event.altKey) return
    event.preventDefault()
    event.stopPropagation()
    if (event.repeat) return
    const plain = !event.ctrlKey && !event.altKey && !event.shiftKey && !event.metaKey
    if (plain && event.key === 'Escape') return stop()
    if (plain && event.key === 'Backspace') return void apply('')
    const next = recordKey(event)
    if (next) void apply(next)
  })
  const more = h('button', {type: 'button', class: 'recorder-more', 'aria-label': s('hotkey.more'), 'aria-haspopup': 'menu'}, icon('ui.chevron_down', 14))
  more.addEventListener('click', () => {
    const items = ([['DoubleCtrl', 'Ctrl'], ['DoubleShift', 'Shift'], ['DoubleAlt', 'Alt'], ['', '']] as const).map(([key, name]) =>
      h('button', {type: 'button', role: 'menuitem', class: 'choice', onclick: () => { view.close(true); void apply(key) }},
        name ? s('hotkey.double', {key: name}) : s('hotkey.clear')))
    const menu = h('div', {class: 'choices', role: 'menu'}, ...items)
    menu.addEventListener('keydown', event => {
      const step = {ArrowDown: 1, ArrowUp: -1}[event.key]
      if (!step) return
      event.preventDefault()
      items[(items.indexOf(event.target as HTMLButtonElement) + step + items.length) % items.length].focus()
    })
    const view = popover(box, s('hotkey.more'), menu, {width: 200, align: 'right'})
    items[0].focus()
  })
  box.append(more)
  render()
  return h('span', {class: 'stack'}, box, error)
}

export const muted = (...children: Child[]) => h('span', {class: 'small muted'}, ...children)

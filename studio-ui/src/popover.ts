import {h, icon as iconSlot} from './dom'

let current: {close: () => void} | undefined

export function closePopover() {
  current?.close()
}

export function popover(anchor: HTMLElement, label: string, content: HTMLElement, options: {width: number, height?: number, align?: 'left' | 'right'}) {
  closePopover()
  const panel = h('div', {class: 'popover', role: 'dialog', 'aria-label': label, tabindex: -1}, content)
  panel.style.width = options.width + 'px'
  document.body.append(panel)
  const place = () => {
    const box = anchor.getBoundingClientRect()
    const height = Math.min(options.height ?? panel.scrollHeight + 2, innerHeight - 16)
    if (options.height) panel.style.height = height + 'px'
    const left = options.align === 'right' ? box.right - options.width : box.left
    const below = box.bottom + 4 + height <= innerHeight - 8
    const top = below ? box.bottom + 4 : box.top - 4 - height >= 8 ? box.top - 4 - height : Math.max(8, innerHeight - 8 - height)
    panel.style.left = Math.max(8, Math.min(left, innerWidth - options.width - 8)) + 'px'
    panel.style.top = top + 'px'
  }
  const events = new AbortController()
  const close = (refocus = false) => {
    if (events.signal.aborted) return
    events.abort()
    panel.remove()
    current = undefined
    if (refocus && anchor.isConnected) anchor.focus()
  }
  current = {close}
  const signal = events.signal
  addEventListener('pointerdown', event => {
    if (!panel.contains(event.target as Element) && !anchor.contains(event.target as Element)) close()
  }, {signal, capture: true})
  addEventListener('resize', () => close(), {signal})
  document.querySelector('#content')?.addEventListener('scroll', () => close(), {signal})
  panel.addEventListener('keydown', event => {
    if (event.key === 'Escape') { event.stopPropagation(); close(true) }
  }, {signal})
  panel.addEventListener('focusout', event => {
    const next = event.relatedTarget as Element | null
    if (next && !panel.contains(next)) close()
  }, {signal})
  place()
  return {panel, close, place}
}

export interface Choice {id: string, title: string, icon?: string, detail?: string, group?: string, words?: string}

export function chooser(anchor: HTMLElement, label: string, choices: Choice[], pick: (id: string) => void,
  options: {width?: number, height?: number, placeholder: string, empty: string, custom?: (text: string) => string}) {
  const list = h('div', {class: 'choices', role: 'listbox', id: 'choices', 'aria-label': label})
  const search = h('input', {
    type: 'text', class: 'bare', placeholder: options.placeholder, 'aria-label': options.placeholder,
    role: 'combobox', 'aria-expanded': 'true', 'aria-controls': 'choices', autocomplete: 'off', spellcheck: 'false'
  })
  let rows: HTMLElement[] = []
  let selected = 0
  const select = (index: number) => {
    rows[selected]?.setAttribute('aria-selected', 'false')
    selected = Math.max(0, Math.min(index, rows.length - 1))
    const row = rows[selected]
    if (!row) { search.removeAttribute('aria-activedescendant'); return }
    row.setAttribute('aria-selected', 'true')
    row.scrollIntoView({block: 'nearest'})
    search.setAttribute('aria-activedescendant', row.id)
  }
  const finish = (id: string) => {
    view.close(true)
    pick(id)
  }
  const render = () => {
    const query = search.value.trim().toLocaleLowerCase()
    const found = choices.filter(choice => `${choice.title} ${choice.id} ${choice.words ?? ''}`.toLocaleLowerCase().includes(query))
    const custom = options.custom?.(search.value.trim())
    if (custom && !found.some(choice => choice.id.toLowerCase() === custom.toLowerCase())) found.unshift({id: custom, title: custom})
    rows = []
    selected = 0
    list.replaceChildren()
    let group = ''
    for (const choice of found) {
      if (choice.group && choice.group !== group) list.append(h('div', {class: 'choice-group', role: 'presentation'}, group = choice.group))
      const row = h('div', {class: 'choice', role: 'option', id: 'choice-' + rows.length, 'aria-selected': 'false', onclick: () => finish(choice.id)},
        choice.icon ? iconSlot(choice.icon) : undefined, h('span', {class: 'choice-title'}, choice.title),
        choice.detail && h('span', {class: 'choice-detail'}, choice.detail))
      rows.push(row)
      list.append(row)
    }
    if (!rows.length) list.append(h('div', {class: 'choices-empty'}, options.empty))
    select(0)
  }
  search.addEventListener('input', render)
  search.addEventListener('keydown', event => {
    const step = {ArrowDown: 1, ArrowUp: -1, PageDown: 10, PageUp: -10}[event.key]
    if (step) { event.preventDefault(); select(selected + step) }
    if (event.key === 'Enter') { event.preventDefault(); rows[selected]?.click() }
  })
  const view = popover(anchor, label, h('div', {class: 'chooser'}, h('div', {class: 'chooser-search'}, iconSlot('ui.search'), search), list),
    {width: options.width ?? 360, height: options.height ?? 400})
  render()
  search.focus()
}

import {h, icon, type Child} from './dom'

export interface Row {
  label: string
  help?: string
  icon?: string
  words?: string
  detail?: () => HTMLElement
  control?: () => HTMLElement
  after?: () => HTMLElement
}

export interface Group {
  title?: string
  rows?: Row[]
  kind?: 'table'
  head?: string[]
  words?: string
  before?: () => HTMLElement
  body?: () => HTMLElement
  after?: () => HTMLElement
}

export interface Page {
  id: string
  title: string
  description: string
  header?: () => HTMLElement
  groups: () => Group[]
  body?: () => HTMLElement
}

export function highlight(text: string, query: string): Child[] {
  const at = query ? text.toLocaleLowerCase().indexOf(query) : -1
  if (at < 0) return [text]
  return [text.slice(0, at), h('mark', {}, text.slice(at, at + query.length)), text.slice(at + query.length)]
}

export function renderRow(row: Row, query = ''): HTMLElement {
  return h('div', {class: 'row-block'},
    h('div', {class: 'row'},
      h('div', {class: 'row-text'},
        h('div', {class: 'row-label'}, row.icon && icon(row.icon), h('span', {}, ...highlight(row.label, query))),
        row.help && h('div', {class: 'row-help'}, ...highlight(row.help, query)),
        row.detail?.()),
      row.control && h('div', {class: 'row-control'}, row.control())),
    row.after?.())
}

export function renderGroup(group: Group, query = ''): HTMLElement {
  const rows = group.rows?.length ? h('div', {class: 'rows'},
    group.head && h('div', {class: 'table-head', 'aria-hidden': 'true'}, ...group.head.map(title => h('span', {}, title))),
    ...group.rows.map(row => renderRow(row, query))) : undefined
  return h('section', {class: `group ${group.kind ?? ''}`}, group.title && h('h2', {}, ...highlight(group.title, query)), group.before?.(), group.body?.(), rows, group.after?.())
}

export function matches(row: Row, query: string): boolean {
  return `${row.label}\n${row.help ?? ''}\n${row.words ?? ''}`.toLocaleLowerCase().includes(query)
}

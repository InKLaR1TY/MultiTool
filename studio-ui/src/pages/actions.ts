import {actionIcon, actionTitle, installed, sections, type Action, type Section} from '../catalog'
import {button, select, toggle} from '../controls'
import {h, icon} from '../dom'
import {plural, s} from '../i18n'
import type {Data} from '../model'
import {highlight, renderRow, type Page} from '../rows'
import type {Store} from '../store'
import {hotkeyControl, hotkeyName} from './hotkeys'
import {paramRow} from './params'

type Filter = 'all' | 'off' | Section
const view = {query: '', filter: 'all' as Filter, expanded: ''}
const listed = (store: Store) => installed(store.info.absent).filter(action => !action.menuOnly)

function table(store: Store): HTMLElement {
  const disabled = () => (store.get('disabledActions') as string[]) ?? []
  const enable = (id: string, on: boolean) => {
    const rest = disabled().filter(item => item !== id)
    store.change(['disabledActions'], on ? rest : [...rest, id])
  }
  const body = h('div', {class: 'action-table'})
  const count = h('span', {class: 'small muted', 'aria-live': 'polite'})
  const search = h('input', {type: 'text', class: 'bare', value: view.query, placeholder: s('actions.search'), 'aria-label': s('actions.search'), spellcheck: 'false'})
  search.addEventListener('input', () => { view.query = search.value; draw() })

  const settings = (action: Action) => {
    const saved = store.get('actionParams', action.id) as Data | undefined
    const rows = (action.params ?? []).map(param => paramRow(param, saved?.[param.id], value => store.change(['actionParams', action.id, param.id], value)))
    const reset = action.params && button(s('reset'), () => {
      for (const param of action.params!) store.change(['actionParams', action.id, param.id], param.fallback)
      draw()
    }, {kind: 'ghost'})
    return h('div', {class: 'action-settings'}, ...rows.map(row => renderRow(row)),
      renderRow({label: s('column.hotkey'), control: () => hotkeyControl(store, action.id, true, () => updateKey(action.id))}),
      reset && h('div', {class: 'inset-foot'}, reset))
  }
  const keyText = (id: string) => hotkeyName(String(store.get('hotkeys', id) ?? ''))
  const updateKey = (id: string) => { body.querySelector(`[data-key="${CSS.escape(id)}"]`)!.textContent = keyText(id) }

  const row = (action: Action) => {
    const title = actionTitle(action.id), open = view.expanded === action.id, on = !disabled().includes(action.id)
    const expand = h('button', {type: 'button', class: 'icon-button', 'aria-expanded': String(open), 'aria-label': s('actions.expand', {name: title}), onclick: () => {
      view.expanded = open ? '' : action.id
      draw()
      body.querySelector<HTMLElement>(`[data-row="${CSS.escape(action.id)}"] .icon-button`)?.focus()
    }}, icon(open ? 'ui.chevron_down' : 'ui.chevron_right', 14))
    const line = h('div', {class: `action-row${on ? '' : ' off'}`, 'data-row': action.id},
      toggle(s(action.locked ? 'actions.locked' : 'actions.enable', {name: title}), on, value => {
        enable(action.id, value)
        line.classList.toggle('off', !value)
        if (view.filter === 'off') draw()
      }, action.locked),
      icon(actionIcon(action.id)), h('span', {class: 'action-title'}, ...highlight(title, view.query.trim().toLocaleLowerCase())),
      h('span', {class: 'mono action-id'}, action.id), h('span', {class: 'small muted', 'data-key': action.id}, keyText(action.id)), expand)
    return h('div', {class: 'action-item'}, line, open && settings(action))
  }
  const draw = () => {
    const query = view.query.trim().toLocaleLowerCase()
    const found = listed(store).filter(action => (view.filter === 'all' || (view.filter === 'off' ? disabled().includes(action.id) : action.section === view.filter)) &&
      `${actionTitle(action.id)} ${action.id}`.toLocaleLowerCase().includes(query))
    count.textContent = plural('actions.count', found.length)
    body.replaceChildren(...sections.flatMap(section => {
      const rows = found.filter(action => action.section === section)
      return rows.length ? [h('section', {}, h('h2', {}, s('section.' + section)), ...rows.map(row))] : []
    }))
    if (!found.length) body.append(h('div', {class: 'empty'}, s('nothing')))
  }
  draw()
  return h('div', {class: 'actions-page'}, h('div', {class: 'toolbar'},
    h('label', {class: 'field search'}, icon('ui.search'), search),
    select(s('actions.filter'), [['all', s('actions.all')], ...sections.filter(section => listed(store).some(action => action.section === section))
      .map((section): [string, string] => [section, s('section.' + section)]), ['off', s('actions.off')]], view.filter, value => { view.filter = value as Filter; draw() }, 200), count), body)
}

export function actionsPage(store: Store): Page {
  return {
    id: 'actions', title: s('page.actions'), description: s('page.actions.about'),
    groups: () => [{title: s('actions.enabled'), rows: listed(store).filter(action => !action.locked).map(action => ({
      label: actionTitle(action.id), icon: actionIcon(action.id), words: action.id,
      control: () => toggle(actionTitle(action.id), !((store.get('disabledActions') as string[]) ?? []).includes(action.id), value => {
        const rest = (store.get('disabledActions') as string[]).filter(id => id !== action.id)
        store.change(['disabledActions'], value ? rest : [...rest, action.id])
      })
    }))}],
    body: () => table(store)
  }
}

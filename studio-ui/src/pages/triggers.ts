import {actionIcon, actionTitle, installed} from '../catalog'
import {button, chips, select, slider, toggle} from '../controls'
import {h, icon} from '../dom'
import {s, t} from '../i18n'
import type {Data} from '../model'
import {chooser} from '../popover'
import {renderRow, type Page, type Row} from '../rows'
import type {Store} from '../store'
import {hotkeyControl, hotkeyName, hotkeyTitle} from './hotkeys'

const extra = new Set<string>()

function shell(store: Store) {
  const label = s('triggers.shell')
  if (store.info.shellState !== 'elsewhere') return toggle(label, store.get('shellMenu') === true, value => store.integrate('shellMenu', value))
  return button(s('triggers.shell.take'), async () => { if (await store.integrate('shellMenu', true)) store.onReload() })
}

export function triggersPage(store: Store): Page {
  const list = (path: string[]) => (store.get(...path) as string[]) ?? []
  const programs = (key: string, path: string[]): Row => ({
    label: s(key), help: s(`${key}.help`), words: list(path).join(' '),
    control: () => chips(s(key), list(path), store.info.processes, values => store.change(path, values))
  })
  const hotkeyRow = (action: string): Row => ({
    label: hotkeyTitle(action), icon: action === 'menu' ? 'tray.actions' : action, words: `${action} ${hotkeyName(String(store.get('hotkeys', action) ?? ''))}`,
    control: () => hotkeyControl(store, action)
  })
  const bound = () => {
    const assigned = Object.entries(store.get('hotkeys') as Data).filter(([, key]) => key).map(([action]) => action)
    return [...new Set(['menu', 'text.layout', ...assigned, ...extra])].filter(action => !store.info.absent.includes(action))
  }
  const assign = () => {
    const add = button(s('hotkey.assign'), () => {
      const used = bound()
      chooser(add, s('hotkey.assign'), installed(store.info.absent).filter(action => !action.menuOnly && !used.includes(action.id)).map(action => ({
        id: action.id, title: actionTitle(action.id), icon: actionIcon(action.id), group: s('section.' + action.section)
      })), id => {
        extra.add(id)
        const row = renderRow(hotkeyRow(id))
        add.closest('.group')!.querySelector('.rows')!.append(row)
        const keys = row.querySelector<HTMLElement>('.keys')!
        keys.focus()
        keys.click()
      }, {placeholder: s('actions.search'), empty: s('nothing')})
    }, {kind: 'ghost', icon: 'ui.plus'})
    return h('div', {class: 'group-foot'}, add)
  }
  const number = (key: string, path: string[], low: number, high: number, unit: string, help = true): Row => ({
    label: s('triggers.' + key), help: help ? s(`triggers.${key}.help`) : undefined,
    control: () => slider(s('triggers.' + key), Number(store.get(...path)), low, high, unit, value => store.change(path, value))
  })
  return {
    id: 'triggers', title: s('page.triggers'), description: s('page.triggers.about'),
    groups: () => [
      {title: s('triggers.gesture'), rows: [
        {label: s('triggers.enabled'), help: s('triggers.enabled.help'),
          control: () => toggle(s('triggers.gesture'), store.get('gesture', 'enabled') !== false, value => store.change(['gesture', 'enabled'], value))},
        {label: s('triggers.button'), control: () => select(s('triggers.button'), ['middle', 'x1', 'x2'].map(id => [id, s('triggers.button.' + id)]),
          String(store.get('gesture', 'button')), value => store.change(['gesture', 'button'], value))},
        number('hold', ['gesture', 'holdMs'], 100, 500, s('unit.ms')),
        number('tolerance', ['gesture', 'moveTolerance'], 2, 20, 'px', false),
        programs('triggers.instant', ['gesture', 'instantIn']),
        programs('triggers.exclude', ['gesture', 'exclude'])
      ]},
      {title: s('triggers.double'), rows: [number('interval', ['doubleTapMs'], 200, 500, s('unit.ms'))]},
      {title: s('triggers.hotkeys'), kind: 'table', head: [s('column.action'), s('column.hotkey')], rows: bound().map(hotkeyRow), after: assign},
      {title: s('triggers.explorer'), rows: [
        {label: s('triggers.shell'), help: s('triggers.shell.help'),
          control: () => shell(store), after: () => store.info.shellState === 'elsewhere'
            ? h('div', {class: 'notice warning row-note'}, icon('ui.warning', 14), t('shell.state.elsewhere')) : h('span', {hidden: true})},
        ...(store.info.modernMenu ? [{label: s('triggers.modern'), help: s('triggers.modern.help'),
          control: () => toggle(s('triggers.modern'), store.get('shellMenuModern') === true, value => store.setModern(value), store.modernPending)}] : [])
      ]},
      {title: s('triggers.text'), rows: [programs('triggers.text_exclude', ['text', 'exclude']),
        ...(store.info.absent.includes('text.autolayout') ? [] : [
          {label: s('autolayout.title'), help: s('autolayout.help'),
            control: () => toggle(s('autolayout.title'), store.get('text', 'autoLayout') === true, value => store.change(['text', 'autoLayout'], value))},
          programs('autolayout.exclude', ['text', 'autoExclude'])
        ])
      ]}
    ]
  }
}

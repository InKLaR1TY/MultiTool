import {button, confirmButton, muted, select, toggle} from '../controls'
import {h} from '../dom'
import {s} from '../i18n'
import type {Page} from '../rows'
import type {Store} from '../store'
import {importSettings} from './import'

export const folder = (store: Store, target: string) => () => button(s('open'), () => void store.command('openDataFolder', {target}), {icon: 'ui.folder'})

function homeControl(store: Store) {
  const box = h('span', {class: 'buttons'})
  const rest = () => box.replaceChildren(folder(store, 'home')(), ...store.info.portable ? [] : [button(s('general.home.move'), async () => {
    const reply = await store.command('chooseHome')
    if (!reply.ok || typeof reply.data !== 'string') return
    const place = reply.data
    const yes = button(s('general.home.yes'), async () => {
      if (await store.flush()) await store.command('moveHome', {folder: place})
      rest()
    }, {kind: 'primary'})
    box.replaceChildren(h('span', {class: 'small muted path'}, s('general.home.ask', {folder: place})), yes, button(s('cancel'), rest, {kind: 'ghost'}))
    yes.focus()
  })])
  rest()
  return box
}

export function generalPage(store: Store): Page {
  return {
    id: 'general', title: s('page.general'), description: s('page.general.about'),
    groups: () => [
      {title: s('general.start'), rows: [
        {label: s('general.autostart'), help: s('general.autostart.help'),
          control: () => toggle(s('general.autostart'), store.get('autostart') === true, value => store.integrate('autostart', value))},
        {label: s('general.portable'), control: () => muted(s(store.info.portable ? 'general.portable.on' : 'general.portable.off'))}
      ]},
      {title: s('general.language.group'), rows: [
        {label: s('general.language'), help: s('general.language.help'), words: 'Русский English',
          control: () => select(s('general.language'), [['system', s('general.language.system')], ['ru', 'Русский'], ['en', 'English']], String(store.get('language')), value => {
            store.change(['language'], value)
            store.onReload()
          })}
      ]},
      {title: s('general.data'), rows: [
        {label: s('general.home'), help: s('general.home.help'), detail: () => h('div', {class: 'mono path'}, store.info.homePath), words: store.info.homePath, control: () => homeControl(store)},
        {label: s('general.folder'), detail: () => h('div', {class: 'mono path'}, store.info.dataPath), words: store.info.dataPath, control: folder(store, 'data')},
        {label: s('general.transfer'), help: s('general.transfer.help'), control: () => h('span', {class: 'buttons'},
          button(s('general.export'), () => void store.command('exportAll')), button(s('general.import'), () => void importSettings(store)))},
        {label: s('general.reset'), help: s('general.reset.help'), control: () =>
          confirmButton(s('reset'), s('general.reset.ask'), s('yes_reset'), () => void store.replace('resetSection', {section: 'all'}))}
      ]}
    ]
  }
}

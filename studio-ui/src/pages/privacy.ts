import {button, confirmButton} from '../controls'
import {h} from '../dom'
import {plural, s} from '../i18n'
import type {Page, Row} from '../rows'
import type {Store} from '../store'
import {folder} from './general'

export function privacyPage(store: Store, open: (page: string, label?: string) => void): Page {
  const link = (key: string, path: string[], page = 'triggers'): Row => ({
    label: s(page + '.' + key), help: plural('privacy.programs', (store.get(...path) as string[]).length),
    control: () => button(s('change'), () => open(page, s(page + '.' + key)), {kind: 'ghost', icon: 'ui.chevron_right'})
  })
  return {
    id: 'privacy', title: s('page.privacy'), description: s('page.privacy.about'),
    groups: () => [
      {words: s('privacy.statement'), body: () => h('p', {class: 'statement'}, s('privacy.statement'))},
      {title: s('privacy.clipboard'), rows: [
        {label: s('privacy.temporary'), help: s('privacy.temporary.help'), icon: 'ui.info'},
        {label: s('privacy.history'), help: s('privacy.history.help'),
          control: () => button(s('change'), () => open('clipboard'), {kind: 'ghost', icon: 'ui.chevron_right'})}
      ]},
      {title: s('privacy.network'), rows: [{label: s('privacy.offline'), help: s('privacy.offline.help'), icon: 'ui.network'}]},
      {title: s('privacy.logs'), rows: [
        {label: s('privacy.logs_folder'), detail: () => h('div', {class: 'mono path'}, store.info.logsPath), control: folder(store, 'logs')},
        {label: s('privacy.clear'), control: () => {
          const done = h('span', {class: 'small success', role: 'status'})
          return h('span', {class: 'buttons'}, done, confirmButton(s('clear'), s('privacy.clear.ask'), s('yes_clear'), async () => {
            done.textContent = ''
            const reply = await store.command('openDataFolder', {target: 'clearLogs'})
            if (reply.ok) done.textContent = s('privacy.cleared')
          }))
        }}
      ]},
      {title: s('privacy.exclusions'), rows: [link('exclude', ['gesture', 'exclude']), link('text_exclude', ['text', 'exclude']), link('exclude', ['clipboard', 'exclude'], 'clipboard')]}
    ]
  }
}

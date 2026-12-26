import {chips, confirmButton, slider, toggle} from '../controls'
import {h} from '../dom'
import {s} from '../i18n'
import type {Page, Row} from '../rows'
import type {Store} from '../store'

export function clipboardPage(store: Store): Page {
  const text = (key: string) => s('clipboard.' + key)
  const switchRow = (key: string, help = false): Row => ({
    label: text(key), help: help ? text(key + '.help') : undefined,
    control: () => toggle(text(key), store.get('clipboard', key) === true, value => store.change(['clipboard', key], value))
  })
  const limit = (key: string, low: number, high: number, unit = ''): Row => ({
    label: text(key), control: () => slider(text(key), Number(store.get('clipboard', key)), low, high, unit, value => store.change(['clipboard', key], value))
  })
  const excluded = () => (store.get('clipboard', 'exclude') as string[]) ?? []
  return {
    id: 'clipboard', title: s('page.clipboard'), description: s('page.clipboard.about'),
    groups: () => [
      {rows: [switchRow('enabled', true), switchRow('paused', true), switchRow('images'), switchRow('files', true)]},
      {title: text('keep'), rows: [limit('items', 20, 2000), limit('days', 1, 365), limit('megabytes', 10, 2000, s('unit.mb'))],
        after: () => h('p', {class: 'small muted foot-note'}, text('keep.help'))},
      {title: s('page.privacy'), rows: [
        {label: text('exclude'), help: text('exclude.help'), words: excluded().join(' '),
          control: () => chips(text('exclude'), excluded(), store.info.processes, values => store.change(['clipboard', 'exclude'], values))},
        {label: text('clear'), help: text('windows'), control: () => {
          const done = h('span', {class: 'small success', role: 'status'})
          return h('span', {class: 'buttons'}, done, confirmButton(s('clear'), text('clear.ask'), s('yes_clear'), async () => {
            done.textContent = ''
            const reply = await store.command('openDataFolder', {target: 'clearClipboard'})
            if (reply.ok) done.textContent = text('cleared')
          }))
        }}
      ]}
    ]
  }
}

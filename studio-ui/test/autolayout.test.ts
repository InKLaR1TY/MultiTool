import {expect, test} from 'vitest'
import {selectLanguage, s} from '../src/i18n'
import {mockHost} from '../src/mock'
import {triggersPage} from '../src/pages/triggers'
import {Store} from '../src/store'

test('automatic layout controls are localized and hidden when the module is absent', async () => {
  const store = new Store(mockHost())
  await store.load()
  const rows = () => triggersPage(store).groups().at(-1)?.rows?.map(row => row.label)
  expect(store.get('text', 'autoLayout')).toBe(false)
  for (const language of ['en', 'ru']) {
    selectLanguage(language)
    expect(rows()).toEqual([s('triggers.text_exclude'), s('autolayout.title'), s('autolayout.exclude')])
    expect(s('autolayout.help')).not.toBe('studio.autolayout.help')
    const gesture = triggersPage(store).groups().find(group => group.title === s('triggers.gesture'))
    expect(gesture?.rows?.find(row => row.label === s('triggers.hold'))?.help).toBe(s('triggers.hold.help'))
    expect(gesture?.rows?.find(row => row.label === s('triggers.tolerance'))?.help).toBeUndefined()
  }
  store.info.absent = ['text.autolayout']
  expect(rows()).toEqual([s('triggers.text_exclude')])
})

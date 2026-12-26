import {expect, test} from 'vitest'
import modules from '../../assets/modules.json'
import {titles} from '../src/i18n'
import {difference, sizeText} from '../src/pages/modules'

test('every module has a title in both languages', () => {
  const missing: string[] = []
  for (const language of ['ru', 'en']) for (const group of modules.groups) {
    if (!titles[language]['module.group.' + group.id]) missing.push(language + ' ' + group.id)
    for (const item of group.items) {
      const id = typeof item === 'string' ? item : item.id
      if (!titles[language]['module.' + id] && !titles[language]['action.' + id]) missing.push(language + ' ' + id)
    }
  }
  expect(missing).toEqual([])
})

test('changes are counted in both directions', () => {
  expect(difference(['a', 'b'], ['b', 'c'])).toEqual({added: ['c'], removed: ['a']})
})

test('sizes are short', () => {
  expect(sizeText(88 << 20)).toBe('88 МБ')
  expect(sizeText(1.5 * (1 << 20))).toBe('1,5 МБ')
  expect(sizeText(950 << 10)).toBe('950 КБ')
})

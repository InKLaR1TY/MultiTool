import {expect, test} from 'vitest'
import {defaultTitle} from '../src/catalog'
import {rename} from '../src/menu/edit'
import {children, copy, defaultMenus} from '../src/model'

test('clearing the name of a shipped submenu brings back its own name', () => {
  const node = copy(children(defaultMenus.text).find(item => item.id === 'menu.clean')!)
  expect(defaultTitle(node)).toBe('menu.clean')
  rename(node, 'Mine')
  rename(node, '')
  expect(node.titleKey).toBe('menu.clean')
})

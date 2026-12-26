import {expect, test} from 'vitest'
import {actions, actionTitle, defaultTitle, groupInstalled, installed, installedNodes, nodeIcon, nodeTitle, useOwnActions} from '../src/catalog'
import {iconPaths} from '../src/dom'
import {titles} from '../src/i18n'
import {addAction, addSubmenu, editable, remove, rename} from '../src/menu/edit'
import {canMove, children, contexts, copy, defaultMenus, defaultSettings, diff, hotkeyText, locate, merge, move, moveWithKey, recordKey, type Node, previewContext} from '../src/model'
import {searchTemplate} from '../src/pages/params'

const text = () => copy(children(defaultMenus.text))
const ids = (nodes: Node[]) => nodes.map(node => node.id)
const key = (value: string, code: string, held = '') => recordKey({key: value, code, ctrlKey: held.includes('c'), altKey: held.includes('a'),
  shiftKey: held.includes('s'), metaKey: held.includes('w')})

test('settings diff holds only changed fields and merges back', () => {
  const next = merge(defaultSettings, {theme: {radius: 4, light: {text: '#000000'}}, gesture: {instantIn: []}})
  const patch = diff(defaultSettings, next)
  expect(patch).toEqual({theme: {radius: 4, light: {text: '#000000'}}, gesture: {instantIn: []}})
  expect(merge(defaultSettings, patch)).toEqual(next)
  expect(diff(next, next)).toEqual({})
})

test('merge does not touch prototypes', () => {
  merge({}, JSON.parse('{"__proto__":{"polluted":true}}'))
  expect(({} as Record<string, unknown>).polluted).toBeUndefined()
})

test('moving reorders, nests and un-nests', () => {
  const nodes = text()
  expect(move(nodes, 'menu.misc', 'text.layout', 'before')).toBe(true)
  expect(ids(nodes)[0]).toBe('menu.misc')
  expect(move(nodes, 'text.layout', 'menu.case', 'inside')).toBe(true)
  expect(locate(nodes, 'text.layout')!.path.map(node => node.id)).toEqual(['menu.case', 'text.layout'])
  expect(moveWithKey(nodes, 'text.layout', 'ArrowLeft')).toBe(true)
  expect(ids(nodes).indexOf('text.layout')).toBe(ids(nodes).indexOf('menu.case') + 1)
  expect(moveWithKey(nodes, 'text.layout', 'ArrowRight')).toBe(true)
  expect(moveWithKey(nodes, 'text.layout', 'ArrowUp')).toBe(true)
})

test('a move into itself, into an action or past three levels is refused', () => {
  const nodes = text()
  expect(canMove(nodes, 'menu.case', 'text.upper', 'after')).toBe(false)
  expect(canMove(nodes, 'menu.case', 'text.layout', 'inside')).toBe(false)
  expect(move(nodes, 'menu.lines', 'menu.case', 'inside')).toBe(true)
  const before = copy(nodes)
  expect(move(nodes, 'menu.case', 'menu.clean', 'inside')).toBe(false)
  expect(nodes).toEqual(before)
})

test('added items get unique ids and stay within three levels', () => {
  const nodes = text()
  const first = addAction(nodes, 'text.upper', 'menu.clean')
  expect(first.id).toBe('text.upper-2')
  expect(first.action).toBe('text.upper')
  expect(locate(nodes, first.id)!.path[0].id).toBe('menu.clean')
  let selected = 'text.lower'
  for (let n = 0; n < 5; n++) selected = addSubmenu(nodes, selected).id
  const levels = (list: Node[]): number => list.length ? 1 + Math.max(...list.map(node => levels(node.children ?? []))) : 0
  expect(levels(nodes)).toBeLessThanOrEqual(3)
  const all = (list: Node[]): string[] => list.flatMap(node => [node.id, ...all(node.children ?? [])])
  expect(new Set(all(nodes)).size).toBe(all(nodes).length)
})

test('removing returns the neighbour to select', () => {
  const nodes = text()
  expect(remove(nodes, 'text.kebab')!.next).toBe('text.snake')
  expect(remove(nodes, 'text.layout')!.next).toBe('menu.case')
  expect(remove(nodes, 'missing')).toBeUndefined()
})

test('an empty name restores the default title', () => {
  const node = text()[0]
  expect(rename(node, ' Мой текст ')).toBe(true)
  expect(nodeTitle(node)).toBe('Мой текст')
  expect(rename(node, '')).toBe(true)
  expect(node.titleKey).toBe(defaultTitle(node))
  expect(rename(node, nodeTitle(node))).toBe(false)
})

test('a program menu is copied before it is edited', () => {
  const menus = copy(defaultMenus)
  remove(editable(menus, 'text', 'chrome.exe'), 'text.layout')
  expect(ids(children(menus.text))).toContain('text.layout')
  expect(ids(children(menus.overrides!['chrome.exe'].text!))).not.toContain('text.layout')
})

test('hotkeys are recorded and shown', () => {
  expect(key('л', 'KeyK', 'cs')).toBe('Ctrl+Shift+K')
  expect(key('ArrowUp', 'ArrowUp', 'aw')).toBe('Alt+Win+Up')
  expect(key(' ', 'Space', 'c')).toBe('Ctrl+Space')
  expect(key('F5', 'F5', 's')).toBe('Shift+F5')
  expect(key('K', 'KeyK', 's')).toBe('')
  expect(key('k', 'KeyK')).toBe('')
  expect(key('Control', 'ControlLeft', 'c')).toBe('')
  expect(hotkeyText('Ctrl+Shift+K')).toEqual(['Ctrl', 'Shift', 'K'])
  expect(hotkeyText('DoubleCtrl')).toEqual(['Ctrl × 2'])
  expect(hotkeyText('')).toEqual([])
})

test('every default item has a catalogue entry, an icon and titles', () => {
  const walk = (nodes: Node[]) => {
    for (const node of nodes) {
      if (node.action) expect(actions.map(action => action.id)).toContain(node.action)
      expect(iconPaths).toHaveProperty([node.icon!])
      expect(titles.ru).toHaveProperty([node.titleKey!])
      expect(titles.en).toHaveProperty([node.titleKey!])
      walk(node.children ?? [])
    }
  }
  for (const context of contexts) walk(children(defaultMenus[context]))
  for (const action of actions) {
    expect(iconPaths).toHaveProperty([action.id])
    expect(titles.ru).toHaveProperty([action.menuOnly ? action.id : 'action.' + action.id])
  }
})

test('both languages have the same settings texts', () => {
  const own = (code: string) => Object.keys(titles[code]).filter(name => name.startsWith('studio.')).sort()
  expect(own('en')).toEqual(own('ru'))
})

test('every literal text key used by the pages exists', () => {
  const sources = import.meta.glob<string>('../src/**/*.ts', {eager: true, query: '?raw', import: 'default'})
  for (const [file, source] of Object.entries(sources)) {
    for (const [, name] of source.matchAll(/\bs\('([\w.]+)'(?=[,)])/g)) expect(titles.ru, file).toHaveProperty(['studio.' + name])
  }
})

test('search address needs one placeholder outside the host', () => {
  expect(searchTemplate('https://duckduckgo.com/?q={query}')).toBe(true)
  for (const bad of ['', 'ftp://a.b/{query}', 'https://{query}.com/', 'https://a.b/', 'https://a.b/{query}{query}']) expect(searchTemplate(bad)).toBe(false)
})

test('preview shows the menu that the chosen trigger opens', () => {
  expect(previewContext('files', 'styleHold')).toBe('files')
  expect(previewContext('none', 'styleClick')).toBe('none')
  expect(previewContext('files', 'styleTray')).toBe('tray')
  expect(previewContext('tray', 'styleTray')).toBe('tray')
  expect(previewContext('tray', 'styleHold')).toBe('text')
})

test('actions that are not installed disappear from lists and menus', () => {
  const absent = ['help.stopwatch', 'dev.uuid', 'screen.region']
  expect(installed(absent).length).toBe(actions.length - 3)
  const nodes: Node[] = [{id: 'a', action: 'dev.uuid'}, {id: 'b', children: [{id: 'c', action: 'help.stopwatch'}]}, {id: 'd', children: []},
    {id: 'e', children: [{id: 'f', action: 'screen.region'}, {id: 'g', action: 'dev.json'}]}]
  const left = installedNodes(nodes, absent)
  expect(left.map(node => node.id)).toEqual(['d', 'e'])
  expect(left[1].children!.map(node => node.id)).toEqual(['g'])
  expect(nodes[3].children!.length).toBe(2)
  expect(installedNodes(nodes, [])).toBe(nodes)
  const captures = actions.filter(action => action.id.startsWith('screen.')).map(action => action.id)
  expect(groupInstalled(captures, 'screen.')).toBe(false)
  expect(groupInstalled(captures.slice(1), 'screen.')).toBe(true)
})

test('shows own actions with their names and icons', () => {
  useOwnActions([{id: 'user.0000000a', title: 'For the site', icon: 'auto.chains', accepts: 'files'}])
  expect(installed([]).at(-1)?.id).toBe('user.0000000a')
  expect(actionTitle('user.0000000a')).toBe('For the site')
  expect(nodeIcon({id: 'x', action: 'user.0000000a'})).toBe('auto.chains')
  useOwnActions([])
  expect(installed([]).some(action => action.id.startsWith('user.'))).toBe(false)
  expect(nodeTitle({id: 'x', action: 'user.0000000a', titleKey: 'action.user.0000000a'})).toBe(actionTitle('user.0000000b'))
  expect(actionTitle('user.0000000a')).not.toContain('user.')
})

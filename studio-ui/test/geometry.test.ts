import {expect, test} from 'vitest'
import {ellipsize, fanEnd, fanStart, innerEdge, layoutRadial, metrics, middle, openPathFor, paginate, pathTo, polar, undocked, wrap} from '../src/geometry'
import {dropPlace, flatten} from '../src/menu/tree'
import {children, defaultMenus, defaultSettings, type Node} from '../src/model'
import {contrast, isHex, theme} from '../src/theme'

const m = metrics(defaultSettings)
const items = (count: number, prefix = 'n'): Node[] => Array.from({length: count}, (_, index) => ({id: prefix + index}))

test('radii follow the default sizes', () => {
  expect([innerEdge(m), fanStart(m), fanEnd(m)]).toEqual([122, 126, 202])
})

test('one to eight items cover the ring from twelve o’clock', () => {
  for (let count = 1; count <= 8; count++) {
    const {inner} = layoutRadial(items(count), m, [])
    expect(middle(inner[0])).toBeCloseTo(0)
    expect(inner.reduce((sum, sector) => sum + sector.sweep, 0)).toBeCloseTo(360)
  }
  expect(polar(10, 90).x).toBeCloseTo(10)
  expect(polar(10, 0).y).toBeCloseTo(-10)
})

test('a fan is centred on its parent', () => {
  const nodes = children(defaultMenus.text)
  const {inner, fan} = layoutRadial(nodes, m, [1])
  expect(fan).toHaveLength(8)
  expect(fan[0].sweep).toBe(32)
  expect((fan[0].start + fan[7].start + fan[7].sweep) / 2).toBeCloseTo(middle(inner[1]))
  expect(layoutRadial([{id: 'a', children: items(2)}], m, [0]).fan[0].sweep).toBe(44)
})

test('extra items go to More, also when nested', () => {
  const pages = paginate(items(20), 8)
  expect(pages).toHaveLength(8)
  expect(pages[7].id).toBe('ui.more')
  expect(pathTo(pages, 'n7')).toEqual([7, 0])
  expect(pathTo(pages, 'n19')).toEqual([7, 7, 5])
  expect(paginate(items(8), 8)).toHaveLength(8)
})

test('settings never take a place in the ring', () => {
  const nodes = [...items(8), {id: 'app.settings', action: 'app.settings'}]
  expect(paginate(undocked(nodes), 8).map(node => node.id)).toEqual(items(8).map(node => node.id))
})

test('the preview opens the way to the selected item', () => {
  const tree: Node[] = [{id: 'a', children: [{id: 'b', children: items(3)}]}, {id: 'c'}]
  expect(openPathFor(tree, [1])).toEqual([])
  expect(openPathFor(tree, [0])).toEqual([0])
  expect(openPathFor(tree, [0, 0])).toEqual([0])
  expect(openPathFor(tree, [0, 0, 2])).toEqual([0, 0])
  expect(layoutRadial(tree, m, [0, 0]).inner).toHaveLength(3)
})

test('labels wrap to two lines and then shorten', () => {
  const fits = (text: string) => text.length <= 8
  expect(wrap('Как В Заголовке', 2, fits)).toEqual(['Как В', 'Заголов…'])
  expect(wrap('Коротко', 2, fits)).toEqual(['Коротко'])
  expect(wrap('Типографика', 2, fits)).toEqual(['Типогра…'])
  expect(ellipsize('ab', () => false)).toBe('a…')
})

test('drop zones depend on the row', () => {
  const action = {id: 'a'}, folder = {id: 'f', children: [{id: 'x'}]}
  expect(dropPlace(action, false, .4)).toEqual({id: 'a', where: 'before'})
  expect(dropPlace(action, false, .6)).toEqual({id: 'a', where: 'after'})
  expect(dropPlace(folder, false, .5)).toEqual({id: 'f', where: 'inside'})
  expect(dropPlace(folder, false, .9)).toEqual({id: 'f', where: 'after'})
  expect(dropPlace(folder, true, .9)).toEqual({id: 'x', where: 'before'})
  expect(flatten([folder], new Set(['f'])).map(item => item.level)).toEqual([1, 2])
})

test('theme colours match the native ones', () => {
  expect(theme(defaultSettings, false)).toMatchObject({
    background: 0x15121C, surface: 0x1F1A2B, surfaceHover: 0x2E224D, surfaceSelected: 0x392866, field: 0x15121C, border: 0x3C3747,
    borderControl: 0x716C7C, text: 0xECE8F5, textMuted: 0x9E9AA8, textDisabled: 0x6D6878, accentFill: 0x7C4DFF, accentFillHover: 0x7045E6,
    accentFillPressed: 0x633ECC, onAccent: 0xFFFFFF
  })
  for (const accent of ['#7C4DFF', '#2F8FDB', '#C7871A', '#FFFF00', '#000000']) for (const mode of ['purple-dark', 'purple-light']) {
    const c = theme({theme: {accent, mode}}, false)
    for (const back of [c.background, c.surface, c.surfaceHover, c.surfaceSelected]) {
      expect(contrast(c.accentText, back)).toBeGreaterThanOrEqual(4.5)
      expect(contrast(c.textMuted, back)).toBeGreaterThanOrEqual(4.5)
    }
    expect(contrast(c.onAccent, c.accentFill)).toBeGreaterThanOrEqual(4.5)
  }
  expect(isHex('#12345G')).toBe(false)
})

import {expect, test} from 'vitest'
import {fromHsv, toHsv} from '../src/color'

test('colours survive the way to the picker and back', () => {
  for (const color of ['#15121C', '#7C4DFF', '#FFFFFF', '#000000', '#808080', '#FF0000', '#00FF00', '#0000FF', '#C7871A', '#01FE7F']) {
    expect(fromHsv(toHsv(color))).toBe(color)
  }
  for (let value = 0; value < 0x1000000; value += 65521) {
    const color = '#' + value.toString(16).padStart(6, '0').toUpperCase()
    expect(fromHsv(toHsv(color))).toBe(color)
  }
})

test('the picker corners are white, black and the pure hue', () => {
  expect(fromHsv({h: 210, s: 0, v: 1})).toBe('#FFFFFF')
  expect(fromHsv({h: 210, s: 1, v: 0})).toBe('#000000')
  expect(fromHsv({h: 0, s: 1, v: 1})).toBe('#FF0000')
  expect(fromHsv({h: 359.9, s: 1, v: 1})).toBe('#FF0000')
})

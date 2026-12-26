import {describe, expect, it} from 'vitest'
import {ColorError, contrast, contrastText, formats, harmony, hex, names, nearestName, readable, readColor, shades, toOklch, writeColor} from '../src/dev-color'

const read = (text: string) => readColor(text).color
const code = (text: string) => {
  try { readColor(text) } catch (error) { if (error instanceof ColorError) return error.code }
  return undefined
}

describe('color', () => {
  it.each([
    ['#f80', '#FF8800'], ['FF8800', '#FF8800'], ['#ff880080', '#FF880080'], ['rgb(255, 136, 0)', '#FF8800'], ['rgb(100% 53.33% 0% / 50%)', '#FF880080'], ['255, 136, 0', '#FF8800'], ['rgba(0,0,0,.5)', '#00000080'],
    ['hsl(32 100% 50%)', '#FF8800'], ['hsl(-328deg, 100%, 50%)', '#FF8800'], ['hsv(32, 100%, 100%)', '#FF8800'], ['cmyk(0%, 47%, 100%, 0%)', '#FF8700'], ['RebeccaPurple', '#663399'], ['transparent', '#00000000'], ['oklch(100% 0 0)', '#FFFFFF']
  ])('reads %s', (text, expected) => expect(hex(read(text))).toBe(expected))

  it.each([['', 'blank'], ['#12345', 'unknown'], ['rgb(1,2)', 'count'], ['rgb(a,b,c)', 'number'], ['reddish', 'unknown']])('refuses %s', (text, expected) => expect(code(text)).toBe(expected))

  it('refuses endless input at once', () => {
    const start = Date.now()
    for (const text of ['rgb(' + ' '.repeat(2000000) + 'x)', 'rgb(' + '1'.repeat(2000000) + 'x,1,1)', '1' + ' '.repeat(2000000) + 'x']) expect(code(text)).toBe('unknown')
    expect(Date.now() - start).toBeLessThan(2000)
  })

  it('goes to every form and back', () => {
    for (const value of ['#000000', '#FFFFFF', '#808080', '#FF0000', '#12AB9F', '#010203', '#FEFDFC', '#7C4DFF']) for (const format of formats) {
      const text = writeColor(read(value), format)
      if (format === 'name' && !text) continue
      const back = read(text), first = read(value)
      const slack = format === 'cmyk' ? 4 / 255 : 1.01 / 255
      for (const key of ['r', 'g', 'b'] as const) expect(Math.abs(back[key] - first[key]), `${value} ${text}`).toBeLessThan(slack)
    }
    expect(writeColor(read('#ff000080'), 'rgb')).toBe('rgb(255 0 0 / 0.502)')
    expect(names.size).toBe(148)
  })

  it('knows OKLCH and pulls it into sRGB', () => {
    const [l, c, h] = toOklch(read('#ff0000'))
    expect([l.toFixed(4), c.toFixed(4), h.toFixed(1)]).toEqual(['0.6280', '0.2577', '29.2'])
    expect(readColor('oklch(70% 0.4 150)').clipped).toBe(true)
    expect(readColor('oklch(62.8% 0.2577 29.23)').clipped).toBe(false)
  })

  it('measures contrast without rounding up', () => {
    expect(contrastText(contrast(read('#000'), read('#fff')))).toBe('21.00')
    expect(contrastText(contrast(read('#777'), read('#fff')))).toBe('4.47')
    expect(contrastText(4.4999)).toBe('4.49')
    expect(contrast(read('#00000000'), read('#fff'))).toBeCloseTo(1)
    const better = readable(read('#7C4DFF'), read('#15121C'), 7)!
    expect(contrast(better, read('#15121C'))).toBeGreaterThanOrEqual(7)
    expect(readable(read('#777'), read('#777'), 7)).toBeUndefined()
  })

  it('makes shades and harmonies', () => {
    const list = shades(read('#7C4DFF')).map(color => toOklch(color)[0])
    expect(list).toHaveLength(11)
    expect([...list].sort((a, b) => b - a)).toEqual(list)
    expect(harmony(read('#ff0000'), 'triad').map(hex)).toEqual(['#FF0000', '#00FF00', '#0000FF'])
    expect(nearestName(read('#fe0101'))).toBe('red')
  })
})

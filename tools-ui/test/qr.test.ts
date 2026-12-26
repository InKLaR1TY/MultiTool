import {describe, expect, it} from 'vitest'
import samples from '../../tests/tools_helpers/fixtures/qr.json'
import {codewords, dataCodewords, encodeQr, errorCodewords, penalty, type QrLevel} from '../src/qr'

const hex = (bytes: number[]) => bytes.map(byte => byte.toString(16).padStart(2, '0')).join(' ')
const packed = (rows: boolean[][]) => rows.map(row => {
  const bits = row.map(Number).join('')
  return bits.padEnd(Math.ceil(bits.length / 4) * 4, '0').replace(/.{4}/g, part => parseInt(part, 2).toString(16))
})

describe('qr', () => {
  it('matches the worked examples of the standard', () => {
    const {version, data} = codewords('01234567', 'M')
    expect(version).toBe(1)
    expect(hex(data)).toBe('10 20 0c 56 61 80 ec 11 ec 11 ec 11 ec 11 ec 11')
    expect(hex(errorCodewords(data, 10))).toBe('a5 24 d4 c1 ed 36 c7 87 2c 55')
    const hello = codewords('HELLO WORLD', 'M').data
    expect(hello).toEqual([32, 91, 11, 120, 209, 114, 220, 77, 67, 64, 236, 17, 236, 17, 236, 17])
    expect(errorCodewords(hello, 10)).toEqual([196, 35, 39, 119, 235, 215, 231, 226, 93, 23])
  })

  it('has the capacity of the standard', () => {
    const limits: [QrLevel, number, number, number][] = [['L', 7089, 4296, 2953], ['M', 5596, 3391, 2331], ['Q', 3993, 2420, 1663], ['H', 3057, 1852, 1273]]
    for (const [level, digits, letters, bytes] of limits) for (const [sign, count] of [['7', digits], ['A', letters], ['a', bytes]] as const) {
      expect(codewords(sign.repeat(count), level).version).toBe(40)
      expect(() => codewords(sign.repeat(count + 1), level)).toThrow(RangeError)
    }
    expect([1, 7, 10, 27, 32].map(version => dataCodewords(version, 'L'))).toEqual([19, 156, 274, 1468, 1955])
    expect([1, 7, 10, 27, 32].map(version => dataCodewords(version, 'H'))).toEqual([9, 66, 122, 628, 845])
  })

  it('mixes modes only when it is shorter', () => {
    expect(codewords('https://example.com/' + '1234567890'.repeat(9), 'L').version).toBeLessThan(codewords('https://example.com/' + 'abcdefghij'.repeat(9), 'L').version)
    expect(codewords('a1b2c3', 'L').data[0] >> 4).toBe(4)
  })

  it('draws the fixed parts', () => {
    const grid = encodeQr('x'.repeat(150), 'L')
    const size = grid.length
    expect(size).toBe(45)
    const finder = ['1111111', '1000001', '1011101', '1011101', '1011101', '1000001', '1111111']
    for (const [left, top] of [[0, 0], [size - 7, 0], [0, size - 7]]) finder.forEach((row, y) =>
      expect(grid[top + y].slice(left, left + 7).map(Number).join('')).toBe(row))
    expect(grid[size - 8][8]).toBe(true)
    const code = Array.from({length: 18}, (_, i) => Number(grid[Math.floor(i / 3)][size - 11 + i % 3])).reverse().join('')
    expect(code).toBe('000111110010010100')
  })

  it('counts the penalty', () => {
    const plain = Array.from({length: 21}, () => new Uint8Array(21))
    expect(penalty(plain)).toBe(42 * 19 + 400 * 3 + 100)
  })

  it('gives the pictures that the native reader has read', () => {
    expect(samples.length).toBeGreaterThan(8)
    for (const {text, level, rows} of samples) expect(packed(encodeQr(text, level as QrLevel)), text.slice(0, 40)).toEqual(rows)
  })
})

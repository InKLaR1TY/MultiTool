import {describe, expect, it} from 'vitest'
import {below, letters, makePassword, makePhrase, passwordBits, phraseBits, setNames, sets, strength, type Fill} from '../src/dev-password'
import {englishWords, russianWords} from '../src/words'

const queue = (...values: number[]): Fill => target => { target[0] = values.shift()! }

describe('password', () => {
  it('throws away the uneven tail of the random range', () => {
    expect(below(10, queue(4294967295, 4294967290, 4294967289))).toBe(9)
    expect(below(1, queue(5))).toBe(0)
    expect(below(2 ** 32, queue(4294967295))).toBe(4294967295)
    expect(() => below(0)).toThrow()
  })

  it('spreads evenly', () => {
    const counts = new Array(7).fill(0)
    for (let index = 0; index < 70000; ++index) ++counts[below(7)]
    for (const count of counts) expect(Math.abs(count - 10000)).toBeLessThan(600)
  })

  it('uses every chosen set and nothing else', () => {
    for (let index = 0; index < 300; ++index) {
      const password = makePassword({length: 4, chosen: setNames, distinct: true})
      expect(password).toHaveLength(4)
      expect(password).not.toMatch(/[Il1|O0oB8S5Z2]/)
      for (const group of letters({chosen: setNames, distinct: true})) expect([...password].some(letter => group.includes(letter))).toBe(true)
    }
    expect(makePassword({length: 50, chosen: ['digits'], distinct: false})).toMatch(/^\d{50}$/)
    expect(() => makePassword({length: 8, chosen: [], distinct: false})).toThrow()
  })

  it('reports the true number of variants', () => {
    expect(passwordBits({length: 8, chosen: ['digits'], distinct: false})).toBeCloseTo(8 * Math.log2(10), 10)
    expect(passwordBits({length: 2, chosen: ['lower', 'digits'], distinct: false})).toBeCloseTo(Math.log2(2 * 26 * 10), 10)
    const long = passwordBits({length: 128, chosen: setNames, distinct: false}), all = setNames.reduce((sum, name) => sum + sets[name].length, 0)
    expect(long).toBeCloseTo(128 * Math.log2(all), 6)
    expect(phraseBits(1024, {count: 5, digit: false})).toBe(50)
    expect(phraseBits(1024, {count: 8, digit: true})).toBeCloseTo(80 + Math.log2(80), 10)
  })

  it('has honest word lists', () => {
    for (const [words, form] of [[russianWords, /^[а-я]{3,12}$/], [englishWords, /^[a-z]{3,12}$/]] as const) {
      expect(words.length).toBeGreaterThanOrEqual(512)
      expect(new Set(words).size).toBe(words.length)
      expect(words.filter(word => !form.test(word))).toEqual([])
    }
  })

  it('builds phrases', () => {
    expect(makePhrase(['one', 'two', 'three'], {count: 3, separator: '-', capital: true, digit: true}, queue(0, 1, 2, 1, 7))).toBe('One-Two7-Three')
    expect(strength(30)).toBe('weak')
    expect(strength(128)).toBe('great')
  })
})

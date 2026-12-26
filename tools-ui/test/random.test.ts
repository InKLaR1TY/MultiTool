import {describe, expect, it} from 'vitest'
import {randomizer} from '../src/random'

const real = randomizer()

describe('random', () => {
  it('throws away values that would favour small numbers', () => {
    const given = [3, 7, 6, 5]
    const {below} = randomizer(words => { words[0] = 0xFFFFFFFF; words[1] = given.shift()! })
    expect([below(6), below(6)]).toEqual([3, 5])
  })

  it('covers a range evenly', () => {
    const seen = new Array<number>(6).fill(0)
    for (let i = 0; i < 60000; ++i) ++seen[real.below(6)]
    const spread = seen.reduce((sum, count) => sum + (count - 10000) ** 2 / 10000, 0)
    expect(spread).toBeLessThan(40)
  })

  it('gives numbers without repeats from the whole range', () => {
    expect(real.numbers(-5, 5, 11, true).sort((a, b) => a - b)).toEqual([-5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5])
    expect(new Set(real.numbers(0, 2 ** 52, 5000, true)).size).toBe(5000)
    expect(() => real.numbers(1, 3, 4, true)).toThrow('few')
    expect(real.numbers(7, 7, 3, false)).toEqual([7, 7, 7])
  })

  it('gives every first pick the same chance', () => {
    const seen = new Map<string, number>()
    for (let i = 0; i < 24000; ++i) { const key = real.shuffle(['a', 'b', 'c', 'd']).join(''); seen.set(key, (seen.get(key) ?? 0) + 1) }
    expect(seen.size).toBe(24)
    expect([...seen.values()].reduce((sum, count) => sum + (count - 1000) ** 2 / 1000, 0)).toBeLessThan(70)
  })

  it('splits everyone into even teams', () => {
    const people = Array.from({length: 11}, (_, index) => index)
    const teams = real.teams(people, 3)
    expect(teams.map(team => team.length)).toEqual([4, 4, 3])
    expect(teams.flat().sort((a, b) => a - b)).toEqual(people)
  })

  it('refuses a limit it cannot serve', () => {
    for (const limit of [0, -1, 1.5, NaN, 2 ** 54]) expect(() => real.below(limit)).toThrow('limit')
  })
})

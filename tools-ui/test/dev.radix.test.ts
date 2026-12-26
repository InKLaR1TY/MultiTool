import {describe, expect, it} from 'vitest'
import {exact, fits, floatBits, floatParts, group, RadixError, readFloat, readNumber, signed, smallest, written} from '../src/dev-radix'

const read = (text: string, base: number | 'auto' = 'auto') => readNumber(text, base).value
const code = (work: () => unknown) => {
  try { work() } catch (error) { if (error instanceof RadixError) return error.code }
  return undefined
}

describe('radix', () => {
  it('reads numbers with prefixes, signs and separators', () => {
    expect(read('0xFF')).toBe(255n)
    expect(read('-0b1010')).toBe(-10n)
    expect(read('0o17')).toBe(15n)
    expect(read('#ff')).toBe(255n)
    expect(read('1F')).toBe(31n)
    expect(read('0FFh')).toBe(255n)
    expect(read('1 000_000')).toBe(1000000n)
    expect(read('0b11', 16)).toBe(0xB11n)
    expect(read('zz', 36)).toBe(1295n)
    expect(read('123456789012345678901234567890')).toBe(123456789012345678901234567890n)
    expect(code(() => read('12', 2))).toBe('digit')
    expect(code(() => read('1.5'))).toBe('fraction')
    expect(code(() => read(' - '))).toBe('blank')
  })

  it('writes every base back', () => {
    const value = -98765432109876543210n
    for (let base = 2; base <= 36; ++base) expect(readNumber(written(value, base), base).value).toBe(value)
  })

  it('shows two\'s complement', () => {
    expect(written(-1n, 16, 8)).toBe('FF')
    expect(written(-2n, 2, 8)).toBe('11111110')
    expect(written(5n, 2, 8)).toBe('00000101')
    expect(written(-1n, 10, 64)).toBe('18446744073709551615')
    expect(signed(255n, 8)).toBe(-1n)
    expect(signed(0x8000n, 16)).toBe(-32768n)
    expect([fits(255n, 8), fits(256n, 8), fits(-128n, 8), fits(-129n, 8)]).toEqual([true, false, true, false])
    expect([smallest(-129n), smallest(1n << 64n)]).toEqual([16, undefined])
    expect(group('-1234567', 3)).toBe('-1 234 567')
    expect(group('11110000', 4)).toBe('1111 0000')
  })

  it('takes floats apart', () => {
    expect(floatBits(1, 32).toString(16)).toBe('3f800000')
    expect(floatBits(0.1, 64).toString(16)).toBe('3fb999999999999a')
    expect(floatParts(0x3f800000n, 32)).toMatchObject({value: 1, sign: 0, exponent: 127, power: 0, fraction: 0n, kind: 'normal'})
    expect(floatParts(1n, 32).kind).toBe('subnormal')
    expect(floatParts(0x7fc00000n, 32).kind).toBe('nan')
    expect(floatParts(0xfff0000000000000n, 64)).toMatchObject({kind: 'infinity', sign: 1})
    expect(exact(floatParts(floatBits(0.1, 32), 32), 32)).toBe('0.100000001490116119384765625')
    expect(exact(floatParts(floatBits(0.1, 64), 64), 64)).toBe('0.1000000000000000055511151231257827021181583404541015625')
    expect(exact(floatParts(floatBits(-100, 64), 64), 64)).toBe('-100')
    expect(exact(floatParts(floatBits(1e22, 64), 64), 64)).toBe('10000000000000000000000')
    expect(exact(floatParts(1n << 63n, 64), 64)).toBe('-0')
    expect(Number(exact(floatParts(1n, 64), 64))).toBe(5e-324)
    expect(readFloat('-1,5e3')).toBe(-1500)
    expect(readFloat('-inf')).toBe(-Infinity)
    expect(code(() => readFloat('1.2.3'))).toBe('float')
  })
})

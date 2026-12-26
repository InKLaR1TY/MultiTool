import {describe, expect, it} from 'vitest'
import {CalcError, display, evaluate, inBase, pack, unpack, type Scope} from '../src/calc'
import {approximate, toText} from '../src/rational'

const scope = (more: Partial<Scope> = {}): Scope => ({values: new Map(), degrees: true, ...more})
const count = (text: string, more?: Partial<Scope>) => toText(evaluate(text, scope(more)).value)
const problem = (text: string, more?: Partial<Scope>) => {
  try { evaluate(text, scope(more)) } catch (error) { return error instanceof CalcError ? [error.key, error.at] : String(error) }
  return undefined
}

describe('calculator', () => {
  it.each([
    ['0.1+0.2', '0.3'], ['0,1+0,2', '0.3'], ['1/3*3', '1'], ['2+2*2', '6'], ['(2+2)*2', '8'], ['10-4-3', '3'], ['100/10/5', '2'],
    ['2^3^2', '512'], ['-2^2', '-4'], ['(-2)^2', '4'], ['2^-1', '0.5'], ['2**10', '1024'], ['--5', '5'], ['5 - -3', '8'],
    ['200+10%', '220'], ['200-10%', '180'], ['200*10%', '20'], ['10%', '0.1'], ['50% * 80', '40'], ['100+10%+10%', '121'], ['200/10%', '2000'], ['10%+5', '5.1'],
    ['10 % 3', '1'], ['-7 mod 3', '2'], ['5!', '120'], ['3!!', '720'], ['-3!', '-6'], ['2^3!', '64'], ['0!', '1'],
    ['2pi', '6.28318530717959'], ['2(3+4)', '14'], ['(1+2)(3+4)', '21'], ['3²+4²', '25'], ['√16', '4'], ['√(9)+1', '4'], ['sqrt 2', '1.4142135623731'],
    ['sqrt(1,5)', '1.22474487139159'], ['max(1,2,3)', '3'], ['max(1,5; 2)', '2'], ['round(3,14159; 2)', '3.14'], ['round(3.14159, 2)', '3.14'], ['round(-2.5)', '-3'], ['round(1234, -2)', '1200'],
    ['sin(30)', '0.5'], ['cos 60', '0.5'], ['tan(45)', '1'], ['sin(180)', '0'], ['asin(1)', '90'], ['sin(1e30)', '-0.984807753012208'], ['log(1000)', '3'], ['log(8; 2)', '3'], ['ln(e)', '1'], ['log2(1/8)', '-3'],
    ['0xFF', '255'], ['0b1010 + 0o17', '25'], ['0xF0 and 0x3C', '48'], ['6 xor 3', '5'], ['1 << 10', '1024'], ['not 0', '-1'],
    ['1 000 000 + 1', '1000001'], ['1,234.5', '1234.5'], ['1.234,5', '1234.5'], ['1.5e3', '1500'], ['2e-3', '0.002'], ['2^100', '1267650600228229401496703205376'],
    ['100!/98!', '9900'], ['8^(1/3)', '2'], ['(-8)^(1/3)', '-2'], ['root(27, 3)', '3'], ['ncr(5, 2)', '10'], ['npr(5, 2)', '20'], ['gcd(12, 18)', '6'], ['lcm(4, 6)', '12'], ['avg(1, 2, 6)', '3'],
    ['12×3÷4', '9'], ['12:4', '3'], ['7−2', '5'], ['2+2=', '4'], ['0^0', '1'], ['1/7', '0.142857142857143'], ['10^30', '1000000000000000000000000000000'], ['10^50', '1e+50'], ['1/10^12', '1e-12'], ['log(10^400)', '400'], ['ln(10^400)', '921.034037197618']
  ])('%s = %s', (text, answer) => expect(count(text)).toBe(answer))

  it.each([
    ['sqrt(2)^2', '2'], ['sqrt(2)*sqrt(2)', '2'], ['sqrt(3)^2', '3'], ['(2^0.5)^2', '2'], ['10^(1/2)*10^(1/2)', '10'], ['exp(ln(10))', '10'], ['2^(1/3)*2^(1/3)*2^(1/3)', '2'], ['sqrt(2)^2-2', '0'], ['floor(exp(ln(10)))', '10'], ['cbrt(5)^3', '5'],
    ['100000001^2.5', '100000002500000000000'], ['0.1+0.2-0.3', '0'], ['2^100-2^100+1', '1'], ['1e-20+1', '1.00000000000000000001'], ['asin(0.5)', '30'], ['acos(0)', '90'], ['tan(45)', '1'], ['tan(135)', '-1'], ['atan(1)', '45'],
    ['0.5^39000', '6.76346278513534e-11741'], ['sqrt(10^-5000)', '1e-2500'], ['sqrt(2*10^-5000)', '1.4142135623731e-2500'], ['10^-400', '1e-400'], ['exp(-1000)', '5.07595889754946e-435'], ['exp(1000)', '1.97007111401705e+434'], ['sin(1e-16)', '1.74532925199433e-18'], ['ln(1+1e-20)', '1e-20'], ['10^-400.5', '3.16227766016838e-401'],
    ['1.0000001^1000000000', '2.68810370126492e+43'], ['(1/3)^20000', '3.75755725473803e-9543'], ['1e5000/1e4999', '10'], ['log(10^400, 1.5)', '2271.54943490703']
  ])('%s is about %s', (text, answer) => expect(count(text)).toBe(answer))

  it('tells what is approximate', () => {
    const about = (text: string) => approximate(evaluate(text, scope()).value)
    for (const text of ['1/3', 'sqrt(2)', 'sqrt(2)^2', 'pi', 'sin(10)', '2/7']) expect(about(text), text).toBe(true)
    for (const text of ['0.1+0.2', 'sqrt(16)', 'sin(30)', 'cos(60)', '2^100', '1/8', 'log(1000)', 'round(pi, 2)', '1/3*3', '100!/98!']) expect(about(text), text).toBe(false)
    expect(display(evaluate('1/3', scope()).value, {comma: true, sign: true})).toBe('≈ 0,333333333333333')
    expect(display(evaluate('0.0000000012345', scope()).value, {comma: true, significant: 3})).not.toBe('0')
    const root = evaluate('sqrt(2)', scope()).value
    expect(unpack(pack(root))).toEqual(root)
  })

  it('refuses huge work at once', () => {
    for (const text of ['npr(10^1000,3000)', 'npr(10^3000,3000)', 'ncr(10^3000,3000)', '9^9^9^9', '10^(10^10)', 'exp(10^9)', '(10^3000)^3000', '2.5^(10^12)']) {
      const started = performance.now()
      expect(problem(text)?.[0], text).toBe('large')
      expect(performance.now() - started, text).toBeLessThan(150)
    }
    expect(problem('10^-99999')?.[0]).toBe('small')
    expect(problem('0.5^(10^12)')?.[0]).toBe('small')
    expect(problem('1e-99999')?.[0]).toBe('small')
    expect(problem('sqrt '.repeat(3900) + '4')?.[0]).toBe('deep')
    expect(count('ncr(3000, 1500)').length).toBeGreaterThan(5)
    expect(count('npr(3000, 3000)')).toBe(count('3000!'))
    for (const text of ['(1/3)^20000+(1/7)^10000', '1/3^12000+1/7^12000', '3000!^(1/3)', 'root(3^1200, 64)', 'round(1/3^9000, 100)']) {
      const started = performance.now()
      count(text)
      expect(performance.now() - started, text).toBeLessThan(400)
    }
  })

  it('follows the angle and number habits', () => {
    expect(count('sin(pi/2)', {degrees: false})).toBe('1')
    expect(count('sin(30°)', {degrees: false})).toBe('0.5')
    expect(count('sin(pi)', {degrees: false})).toBe('0')
    expect(count('1,000 + 1', {english: true})).toBe('1001')
    expect(count('1,000 + 1')).toBe('2')
  })

  it('keeps variables', () => {
    const own = scope()
    const {name, value} = evaluate('цена = 1200,50', own)
    own.values.set(name!, value)
    own.values.set('ans', value)
    expect(toText(evaluate('цена*2 + ans', own).value)).toBe('3601.5')
    expect(toText(evaluate('2цена', own).value)).toBe('2401')
  })

  it.each([
    ['', 'empty', 0], ['2+', 'end', 2], ['(2+3', 'unclosed', 0], ['2+3)', 'extra', 3], ['2 3', 'operator', 2], ['1/0', 'divide', 1], ['5 mod 0', 'divide', 2], ['abc+1', 'name', 0], ['2+*3', 'operand', 2],
    ['sqrt(-1)', 'domain', 0], ['ln 0', 'domain', 0], ['tan(90)', 'domain', 0], ['2.5!', 'integer', 3], ['5000!', 'large', 4], ['9^9^9', 'large', 1], ['10^99999999', 'large', 2], ['pi = 3', 'reserved', 0], ['max()', 'arguments', 0],
    ['2 $ 3', 'sign', 2], ['ans+1', 'ans', 0], ['1e999999', 'large', 0], ['constructor', 'name', 0], ['0^-1', 'divide', 1], ['(-1)^0.5', 'domain', 4], ['1.5 and 1', 'integer', 4]
  ])('%s fails with %s', (text, key, at) => expect(problem(text)).toEqual([key, at]))

  it('refuses endless nesting and stays quick', () => {
    expect(problem('('.repeat(5000))![0]).toBe('deep')
    expect(problem('-'.repeat(5000) + '1')![0]).toBe('deep')
    const started = Date.now()
    problem('3000!*3000!*3000!*3000!')
    problem('(1/3)^20000*(1/7)^20000')
    expect(Date.now() - started).toBeLessThan(2000)
  })

  it('writes for people and for programs', () => {
    const value = evaluate('-1234567.891', scope()).value
    expect(display(value, {comma: true, groups: true})).toBe('−1\u00a0234\u00a0567,891')
    expect(display(value, {comma: false})).toBe('-1234567.891')
    expect(inBase(evaluate('255', scope()).value, 16)).toBe('0xFF')
    expect(inBase(evaluate('-5', scope()).value, 2)).toBe('-0b101')
    expect(inBase(value, 16)).toBeUndefined()
    expect(unpack(pack(value))).toEqual(value)
    expect(unpack('1/0')).toBeUndefined()
  })
})

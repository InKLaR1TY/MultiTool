import {add, approximate, bitsOf, compare, divide, floor, fromNumber, gcd, multiply, negate, parseDecimal, powerOfTwo, rational, round, settle, shorten, split, squareRoot, subtract, toNumber, toText, whole, type Rational} from './rational'

export class CalcError extends Error {
  constructor(readonly key: string, readonly at: number, readonly detail = '') { super(key) }
}

export interface Scope {values: Map<string, Rational>, degrees: boolean, english?: boolean}
interface Token {kind: 'number' | 'name' | 'sign' | 'end', text: string, at: number, value?: Rational}
interface Outcome {value: Rational, name?: string}

const sizeLimit = 40000, exactLimit = 6000, exponentLimit = 12000
const constants: Record<string, Rational> = {
  pi: {...parseDecimal('3.14159265358979323846264338327950288'), rough: true}, e: {...parseDecimal('2.71828182845904523536028747135266250'), rough: true},
  phi: {...parseDecimal('1.61803398874989484820458683436563812'), rough: true}
}
constants['π'] = constants['пи'] = constants.pi
constants.tau = multiply(constants.pi, rational(2n))
const aliases: Record<string, string> = {'√': 'sqrt', tg: 'tan', ctg: 'cot', arcsin: 'asin', arccos: 'acos', arctan: 'atan', arctg: 'atan', sh: 'sinh', ch: 'cosh', th: 'tanh', lg: 'log10', 'корень': 'sqrt', mean: 'avg'}
const words = ['mod', 'and', 'or', 'xor', 'not']

type Work = (values: Rational[], scope: Scope, at: number) => Rational
const fail = (key: string, at: number, detail = ''): never => { throw new CalcError(key, at, detail) }
const integer = (value: Rational, at: number) => {
  const settled = settle(value)
  return whole(settled) ? settled.n : fail('integer', at)
}

function real(value: number, at: number): Rational {
  if (Number.isNaN(value)) fail('domain', at)
  if (!Number.isFinite(value)) fail('large', at)
  return value ? fromNumber(value) : rational(0n)
}

function checked(value: Rational, at: number): Rational {
  if (value.d === 0n) fail('divide', at)
  const top = bitsOf(value.n), bottom = bitsOf(value.d)
  if (top - bottom > sizeLimit) fail('large', at)
  if (value.n && bottom - top > sizeLimit) fail('small', at)
  return value.rough ? top > exactLimit || bottom > exactLimit ? shorten(value) : value
    : top > sizeLimit && bottom > 1 || bottom > sizeLimit || Math.min(top, bottom) > exactLimit ? shorten(value) : value
}

function rootOf(value: bigint, degree: bigint): bigint | undefined {
  if (value < 2n) return value
  let low = 1n, high = 1n << BigInt(Math.ceil(value.toString(2).length / Number(degree)) + 1)
  while (low < high) {
    const middle = low + high + 1n >> 1n
    if (middle ** degree <= value) low = middle
    else high = middle - 1n
  }
  return low ** degree === value ? low : undefined
}

function exactRoot(value: Rational, degree: bigint): Rational | undefined {
  if (value.n < 0n) {
    const positive = degree % 2n ? exactRoot(negate(value), degree) : undefined
    return positive && negate(positive)
  }
  if (value.rough || degree < 1n || degree > 64n || value.n.toString(2).length + value.d.toString(2).length > 4000) return undefined
  const top = rootOf(value.n, degree), bottom = rootOf(value.d, degree)
  return top !== undefined && bottom !== undefined ? rational(top, bottom) : undefined
}

function repeated(base: Rational, count: bigint): Rational {
  let result = rational(1n, 1n, true), step = shorten(base)
  for (; count; count >>= 1n) {
    if (count & 1n) result = shorten(multiply(result, step))
    if (count > 1n) step = shorten(multiply(step, step))
  }
  return result
}

function realPower(base: Rational, exponent: Rational, at: number): Rational {
  const {part, twos} = split(base)
  const size = toNumber(exponent) * (twos + (Math.abs(part - 1) < 1e-9 && !twos ? toNumber(subtract(base, rational(1n))) * Math.LOG2E : Math.log2(part)))
  if (size > sizeLimit) fail('large', at)
  if (size < -sizeLimit) fail('small', at)
  const count = floor(exponent), rest = subtract(exponent, rational(count))
  const shift = multiply(rest, rational(BigInt(twos))), steps = floor(shift)
  const tail = multiply(fromNumber(Math.pow(part, toNumber(rest)) * 2 ** toNumber(subtract(shift, rational(steps)))), powerOfTwo(Number(steps)))
  const main = repeated(base, count < 0n ? -count : count)
  return shorten(count < 0n ? divide(tail, main) : multiply(tail, main))
}

function power(base: Rational, given: Rational, at: number): Rational {
  const exponent = settle(given)
  if (base.n === 0n) return exponent.n > 0n ? base : exponent.n === 0n ? rational(1n) : fail('divide', at)
  if (whole(exponent)) {
    const count = exponent.n < 0n ? -exponent.n : exponent.n
    const top = bitsOf(base.n), bottom = bitsOf(base.d)
    if (base.d === 1n && (base.n === 1n || base.n === -1n)) return rational(count % 2n ? base.n : 1n, 1n, base.rough)
    if (count * BigInt(Math.max(top, bottom)) <= BigInt(sizeLimit) && (base.d === 1n || count * BigInt(Math.min(top, bottom)) <= BigInt(exactLimit))) {
      const result = {...base, n: base.n ** count, d: base.d ** count}
      return exponent.n < 0n ? divide(rational(1n), result) : result
    }
    const size = realPower(base.n < 0n ? negate(base) : base, exponent, at)
    return base.n < 0n && count % 2n ? negate(size) : size
  }
  const root = exactRoot(base, exponent.d)
  if (root) return power(root, rational(exponent.n), at)
  if (base.n < 0n) {
    if (exponent.d % 2n === 0n || given.rough) fail('domain', at)
    const size = realPower(negate(base), exponent, at)
    return exponent.n % 2n ? negate(size) : size
  }
  return exponent.d === 2n ? power(squareRoot(base), rational(exponent.n), at) : realPower(base, exponent, at)
}

function factorial(value: Rational, at: number): Rational {
  const count = integer(value, at)
  if (count < 0n) fail('domain', at)
  if (count > 3000n) fail('large', at)
  let result = 1n
  for (let i = 2n; i <= count; ++i) result *= i
  return rational(result)
}

function choose(values: Rational[], at: number, ordered: boolean): Rational {
  const n = integer(values[0], at), k = integer(values[1], at)
  if (n < 0n || k < 0n) fail('domain', at)
  if (k > n) return rational(0n)
  if (k > 3000n && (ordered || n - k > 3000n)) fail('large', at)
  const steps = ordered || k < n - k ? k : n - k
  const each = ordered ? n - steps + 1n : steps ? n / steps : 0n
  if (Number(steps) * (bitsOf(each) - 1) > sizeLimit) fail('large', at)
  let result = 1n
  for (let i = 0n; i < steps; ++i) result = ordered ? result * (n - i) : result * (n - i) / (i + 1n)
  return checked(rational(result), at)
}

const tiny = (value: Rational) => value.n !== 0n && bitsOf(value.d) - bitsOf(value.n) > 30
const plain = (work: (value: number) => number, own = false): Work => ([value], _, at) => own && tiny(value) ? {...value, rough: true} : real(work(toNumber(value)), at)
const halves: Record<string, Rational> = {'0/1': rational(0n), '30/1': rational(1n, 2n), '90/1': rational(1n), '150/1': rational(1n, 2n), '180/1': rational(0n), '210/1': rational(-1n, 2n), '270/1': rational(-1n), '330/1': rational(-1n, 2n)}
const angles: Record<string, bigint> = {'-1/1': -90n, '-1/2': -30n, '0/1': 0n, '1/2': 30n, '1/1': 90n}
const key = ({n, d}: Rational) => `${n}/${d}`
const turned = (value: Rational) => subtract(value, multiply(rational(360n), rational(floor(divide(value, rational(360n))))))
const exactSine = (value: Rational, scope: Scope) => scope.degrees && !value.rough ? halves[key(turned(value))] : undefined
const quarter = (value: Rational) => add(value, rational(90n))
const inRadians = (value: Rational, scope: Scope): Rational => ({...scope.degrees ? multiply(value, divide(constants.pi, rational(180n))) : value, rough: true})
const toAngle = (value: Rational, scope: Scope) => {
  if (!scope.degrees) return toNumber(value)
  return toNumber(turned(value)) * Math.PI / 180
}
const near = (value: number) => Math.abs(value) < 1e-15 ? 0 : value
const sine: Work = ([value], scope, at) => exactSine(value, scope) ?? (tiny(value) ? inRadians(value, scope) : real(near(Math.sin(toAngle(value, scope))), at))
const cosine: Work = ([value], scope, at) => exactSine(quarter(value), scope) ?? real(near(Math.cos(toAngle(value, scope))), at)
const inverse = (work: (value: number) => number, known?: (degrees: bigint) => bigint): Work => ([value], scope, at) => {
  const exact = known && scope.degrees && !value.rough ? angles[key(value)] : undefined
  if (exact !== undefined) return rational(known!(exact))
  if (tiny(value) && work(0) === 0) return {...scope.degrees ? multiply(value, divide(rational(180n), constants.pi)) : value, rough: true}
  return real(work(toNumber(value)) * (scope.degrees ? 180 / Math.PI : 1), at)
}
const ratio = (top: Work, bottom: Work): Work => (values, scope, at) => {
  const high = top(values, scope, at), low = bottom(values, scope, at)
  if (low.n === 0n) return fail('domain', at)
  return high.n === low.n && high.d === low.d ? rational(1n) : high.n === -low.n && high.d === low.d ? rational(-1n) : divide(high, low)
}
const logarithm = (work: (value: number) => number, base?: bigint): Work => ([value], _, at) => {
  if (value.n <= 0n) return fail('domain', at)
  if (base) {
    let steps = 0n, rest = value.d === 1n ? value.n : value.n === 1n ? value.d : 0n
    while (rest > 1n && rest % base === 0n) { rest /= base; ++steps }
    if (rest === 1n) return rational(value.d === 1n ? steps : -steps)
  }
  const extra = bitsOf(value.n) - bitsOf(value.d), over = subtract(value, rational(1n))
  if (over.n === 0n) return over
  if (tiny(over)) return multiply(subtract(over, divide(multiply(over, over), rational(2n))), fromNumber(work(Math.E)))
  if (Math.abs(extra) < 900) return real(work(toNumber(value)), at)
  const shift = 1n << BigInt(Math.abs(extra))
  return real(work(toNumber(extra > 0 ? rational(value.n, value.d * shift) : rational(value.n * shift, value.d))) + extra * work(2), at)
}
const best = (sign: number): Work => values => values.reduce((a, b) => compare(b, a) * sign > 0 ? b : a)
const total = (values: Rational[]) => values.reduce(add)
const rounded = (work: (value: Rational) => bigint): Work => ([value]) => rational(work(settle(value)))
const digitsOf = (value: Rational | undefined, at: number) => {
  const digits = value ? Number(integer(value, at)) : 0
  return Math.abs(digits) <= 100 ? digits : fail('domain', at)
}

export const functions: Record<string, {low: number, high: number, work: Work}> = {
  sqrt: {low: 1, high: 1, work: ([value], _, at) => value.n < 0n ? fail('domain', at) : exactRoot(value, 2n) ?? squareRoot(value)},
  cbrt: {low: 1, high: 1, work: ([value], _, at) => power(value, rational(1n, 3n), at)},
  root: {low: 2, high: 2, work: ([value, degree], _, at) => degree.n ? power(value, divide(rational(1n), degree), at) : fail('domain', at)},
  pow: {low: 2, high: 2, work: ([value, exponent], _, at) => power(value, exponent, at)},
  abs: {low: 1, high: 1, work: ([value]) => value.n < 0n ? negate(value) : value},
  sign: {low: 1, high: 1, work: ([value]) => rational(value.n > 0n ? 1n : value.n < 0n ? -1n : 0n)},
  round: {low: 1, high: 2, work: ([value, digits], _, at) => round(value, digitsOf(digits, at))},
  floor: {low: 1, high: 1, work: rounded(floor)},
  ceil: {low: 1, high: 1, work: rounded(value => -floor(negate(value)))},
  trunc: {low: 1, high: 1, work: rounded(value => value.n / value.d)},
  exp: {low: 1, high: 1, work: ([value], _, at) => power(constants.e, value, at)},
  ln: {low: 1, high: 1, work: logarithm(Math.log)},
  log: {low: 1, high: 2, work: (values, scope, at) => {
    if (values.length === 1) return functions.log10.work(values, scope, at)
    const [value, base] = values
    if (value.n <= 0n || base.n <= 0n || base.n === base.d) return fail('domain', at)
    if (whole(base) && base.n > 1n && (value.d === 1n || value.n === 1n)) return logarithm(size => Math.log(size) / Math.log(toNumber(base)), base.n)([value], scope, at)
    return divide(functions.ln.work([value], scope, at), functions.ln.work([base], scope, at))
  }},
  log10: {low: 1, high: 1, work: logarithm(Math.log10, 10n)},
  log2: {low: 1, high: 1, work: logarithm(Math.log2, 2n)},
  sin: {low: 1, high: 1, work: sine},
  cos: {low: 1, high: 1, work: cosine},
  tan: {low: 1, high: 1, work: ratio(sine, cosine)},
  cot: {low: 1, high: 1, work: ratio(cosine, sine)},
  asin: {low: 1, high: 1, work: inverse(Math.asin, degrees => degrees)},
  acos: {low: 1, high: 1, work: inverse(Math.acos, degrees => 90n - degrees)},
  atan: {low: 1, high: 1, work: inverse(Math.atan)},
  atan2: {low: 2, high: 2, work: ([y, x], scope, at) => real(Math.atan2(toNumber(y), toNumber(x)) * (scope.degrees ? 180 / Math.PI : 1), at)},
  sinh: {low: 1, high: 1, work: plain(Math.sinh, true)},
  cosh: {low: 1, high: 1, work: plain(Math.cosh)},
  tanh: {low: 1, high: 1, work: plain(Math.tanh, true)},
  hypot: {low: 1, high: 99, work: (values, scope, at) => functions.sqrt.work([total(values.map(value => multiply(value, value)))], scope, at)},
  min: {low: 1, high: 99, work: best(-1)},
  max: {low: 1, high: 99, work: best(1)},
  sum: {low: 1, high: 99, work: total},
  avg: {low: 1, high: 99, work: values => divide(total(values), rational(BigInt(values.length)))},
  gcd: {low: 2, high: 99, work: (values, _, at) => rational(values.map(value => integer(value, at)).reduce(gcd))},
  lcm: {low: 2, high: 99, work: (values, _, at) => rational(values.map(value => integer(value, at)).reduce((a, b) => {
    const product = a * b, common = gcd(a, b)
    return common ? (product < 0n ? -product : product) / common : 0n
  }))},
  fact: {low: 1, high: 1, work: ([value], _, at) => factorial(value, at)},
  ncr: {low: 2, high: 2, work: (values, _, at) => choose(values, at, false)},
  npr: {low: 2, high: 2, work: (values, _, at) => choose(values, at, true)}
}

function readNumber(source: string, start: number, options: {separator: boolean, english: boolean}): {text: string, size: number} {
  const rest = source.slice(start)
  const own = (pattern: RegExp) => pattern.exec(rest)?.[0]
  const spaced = own(/^\d{1,3}(?:[ \u00a0\u202f]\d{3})+(?!\d)/)
  const tail = (from: number) => {
    const next = rest.slice(from)
    return /^\.\d+/.exec(next)?.[0] ?? (options.separator ? undefined : /^,\d+/.exec(next)?.[0]) ?? (next[0] === '.' ? '.' : '')
  }
  let text: string, size: number
  const commas = options.separator ? undefined : own(/^\d{1,3}(?:,\d{3})+\.\d+/) ?? own(/^\d{1,3}(?:,\d{3}){2,}(?![\d,])/) ?? (options.english ? own(/^[1-9]\d{0,2},\d{3}(?![\d,.])/) : undefined)
  const points = own(/^\d{1,3}(?:\.\d{3})+,\d+/) ?? own(/^\d{1,3}(?:\.\d{3}){2,}(?![\d.])/)
  if (commas) { size = commas.length; text = commas.replaceAll(',', '') }
  else if (points && !options.separator) { size = points.length; text = points.replaceAll('.', '').replace(',', '.') }
  else {
    const digits = spaced ?? own(/^\d+/) ?? ''
    const fraction = tail(digits.length)
    size = digits.length + fraction.length
    text = digits.replace(/\D/g, '') + fraction.replace(',', '.')
  }
  const exponent = /^[eE][+-]?\d+/.exec(rest.slice(size))?.[0]
  if (exponent) { text += exponent; size += exponent.length }
  return {text, size}
}

function read(source: string, english: boolean): Token[] {
  const tokens: Token[] = [], groups: {many: boolean}[] = []
  for (let at = 0; at < source.length;) {
    const c = source[at]
    if (/\s/.test(c)) { ++at; continue }
    const code = /^0(?:[xX][\da-fA-F]+|[bB][01]+|[oO][0-7]+)(?![\p{L}\d])/u.exec(source.slice(at))?.[0]
    if (code) {
      tokens.push({kind: 'number', text: code, at, value: rational(BigInt(code.toLowerCase()))})
      at += code.length
    } else if (/\d/.test(c) || c === '.' && /\d/.test(source[at + 1] ?? '')) {
      const {text, size} = readNumber(source, at, {separator: groups.at(-1)?.many ?? false, english})
      if (Math.abs(Number(/e([+-]?\d+)$/i.exec(text)?.[1] ?? 0)) > exponentLimit) fail(/e-/i.test(text) ? 'small' : 'large', at)
      tokens.push({kind: 'number', text, at, value: parseDecimal(text)})
      at += size
    } else if (/[\p{L}_]/u.test(c)) {
      const text = /^[\p{L}_][\p{L}\d_]*/u.exec(source.slice(at))![0]
      tokens.push({kind: 'name', text, at})
      at += text.length
    } else if (c === '√') { tokens.push({kind: 'name', text: c, at}); ++at }
    else {
      const text = /^(\*\*|<<|>>)/.exec(source.slice(at))?.[0] ?? c
      const sign = ({'**': '^', '×': '*', '·': '*', '⋅': '*', '∙': '*', '÷': '/', ':': '/', '−': '-', '–': '-', '—': '-', '²': '²', '³': '³', '[': '(', ']': ')'} as Record<string, string>)[text] ?? text
      if (!['+', '-', '*', '/', '^', '(', ')', '%', '!', '=', ';', ',', '°', '²', '³', '<<', '>>', '&', '|', '~'].includes(sign)) fail('sign', at, text)
      if (sign === '(') {
        const before = tokens.at(-1)
        const known = before?.kind === 'name' ? functions[functionName(before.text)] : undefined
        groups.push({many: !!known && known.high > 1 && !hasSemicolon(source, at)})
      } else if (sign === ')') groups.pop()
      tokens.push({kind: 'sign', text: sign, at})
      at += text.length
    }
  }
  tokens.push({kind: 'end', text: '', at: source.length})
  return tokens
}

const functionName = (text: string) => { const name = text.toLowerCase(); return Object.hasOwn(aliases, name) ? aliases[name] : name }

function hasSemicolon(source: string, open: number): boolean {
  let depth = 0
  for (let i = open; i < source.length; ++i) {
    if (source[i] === '(' || source[i] === '[') ++depth
    else if (source[i] === ')' || source[i] === ']') { if (!--depth) return false }
    else if (source[i] === ';' && depth === 1) return true
  }
  return false
}

export const reserved = (name: string) => {
  const own = functionName(name)
  return Object.hasOwn(functions, own) || Object.hasOwn(constants, own) || words.includes(own) || own === 'ans'
}

export function evaluate(source: string, scope: Scope): Outcome {
  const tokens = read(source, scope.english ?? false)
  let place = 0, depth = 0
  const peek = () => tokens[place]
  const is = (...signs: string[]) => peek().kind === 'sign' && signs.includes(peek().text)
  const word = (...names: string[]) => peek().kind === 'name' && names.includes(peek().text.toLowerCase())
  const done = (value: Rational, at: number) => checked(value, at)
  const starts = () => peek().kind === 'number' || peek().kind === 'name' && !word('mod', 'and', 'or', 'xor') || is('(')
  const bits = (value: Rational, at: number) => BigInt(integer(value, at))

  const either = (): Rational => {
    let left = both()
    for (;;) {
      const {at} = peek(), exclusive = word('xor')
      if (!exclusive && !word('or') && !is('|')) return left
      ++place
      const right = both()
      left = rational(exclusive ? bits(left, at) ^ bits(right, at) : bits(left, at) | bits(right, at))
    }
  }
  const both = (): Rational => {
    let left = shift()
    while (word('and') || is('&')) {
      const {at} = tokens[place++]
      left = rational(bits(left, at) & bits(shift(), at))
    }
    return left
  }
  const shift = (): Rational => {
    let left = sum()
    while (is('<<', '>>')) {
      const {at, text} = tokens[place++]
      const count = bits(sum(), at)
      if (count < 0n) fail('domain', at)
      if (count > 10000n) fail('large', at)
      left = done(rational(text === '<<' ? bits(left, at) << count : bits(left, at) >> count), at)
    }
    return left
  }
  const sum = (): Rational => {
    let left = product().value
    while (is('+', '-')) {
      const {at, text} = tokens[place++]
      const {value, percent} = product()
      const right = percent ? multiply(left, value) : value
      left = done(text === '+' ? add(left, right) : subtract(left, right), at)
    }
    return left
  }
  const product = (): {value: Rational, percent: boolean} => {
    const first = unary()
    let {value, percent} = first
    for (;;) {
      const {at} = peek()
      if (is('*', '/')) {
        const divided = tokens[place++].text === '/'
        const right = unary().value
        if (divided && right.n === 0n) fail('divide', at)
        value = done(divided ? divide(value, right) : multiply(value, right), at)
      } else if (word('mod')) {
        ++place
        value = remainder(value, unary().value, at)
      } else if (is('%') && !percent) {
        ++place
        value = remainder(value, unary().value, at)
      } else if (starts()) {
        if (peek().kind === 'number' && tokens[place - 1].kind === 'number') fail('operator', at)
        value = done(multiply(value, unary().value), at)
      } else return {value, percent}
      percent = false
    }
  }
  const remainder = (left: Rational, right: Rational, at: number) =>
    right.n === 0n ? fail('divide', at) : done(subtract(left, multiply(right, rational(floor(settle(divide(left, right)))))), at)
  const unary = (): {value: Rational, percent: boolean} => {
    if (++depth > 200) fail('deep', peek().at)
    try {
      if (is('-', '+')) {
        const minus = tokens[place++].text === '-'
        const {value, percent} = unary()
        return {value: minus ? negate(value) : value, percent}
      }
      if (word('not') || is('~')) {
        const {at} = tokens[place++]
        return {value: rational(~bits(unary().value, at)), percent: false}
      }
      return raised()
    } finally { --depth }
  }
  const raised = (): {value: Rational, percent: boolean} => {
    if (++depth > 200) fail('deep', peek().at)
    try { return suffixed(atom()) } finally { --depth }
  }
  const suffixed = (value: Rational): {value: Rational, percent: boolean} => {
    for (;;) {
      const {at} = peek()
      if (is('!')) { ++place; value = factorial(value, at) }
      else if (is('°')) { ++place; if (!scope.degrees) value = multiply(value, divide(constants.pi, rational(180n))) }
      else if (is('²', '³')) value = power(value, rational(tokens[place++].text === '²' ? 2n : 3n), at)
      else if (is('^')) { ++place; const {value: exponent} = unary(); value = done(power(value, exponent, at), at) }
      else if (is('%')) {
        ++place
        if (starts()) { --place; return {value, percent: false} }
        return {value: divide(value, rational(100n)), percent: true}
      } else return {value, percent: false}
    }
  }
  const atom = (): Rational => {
    const token = tokens[place++]
    if (token.kind === 'number') return token.value!
    if (token.kind === 'sign' && token.text === '(') {
      const value = either()
      close(token.at)
      return value
    }
    if (token.kind === 'name') {
      const name = functionName(token.text)
      const known = Object.hasOwn(functions, name) ? functions[name] : undefined
      if (known) {
        if (!is('(')) return known.low === 1 && starts() ? known.work([raised().value], scope, token.at) : fail('arguments', token.at, token.text)
        const open = tokens[place++].at, values: Rational[] = []
        if (!is(')')) {
          values.push(either())
          while (is(';', ',')) { ++place; values.push(either()) }
        }
        close(open)
        if (values.length < known.low || values.length > known.high) fail('arguments', token.at, token.text)
        return done(known.work(values, scope, token.at), token.at)
      }
      const value = scope.values.get(token.text) ?? scope.values.get(token.text.toLowerCase())
      if (value) return value
      if (Object.hasOwn(constants, name)) return constants[name]
      return fail(name === 'ans' ? 'ans' : 'name', token.at, token.text)
    }
    if (token.kind === 'end') return fail('end', token.at)
    return fail('operand', token.at, token.text)
  }
  const close = (open: number) => {
    if (is(')')) { ++place; return }
    if (peek().kind === 'end') fail('unclosed', open)
    fail('operand', peek().at, peek().text)
  }

  if (peek().kind === 'end') fail('empty', 0)
  let name: string | undefined
  if (tokens[0].kind === 'name' && tokens[1].kind === 'sign' && tokens[1].text === '=') {
    name = tokens[0].text
    if (reserved(name)) fail('reserved', 0, name)
    place = 2
  }
  const value = either()
  if (is('=') && tokens[place + 1].kind === 'end') ++place
  if (peek().kind !== 'end') fail(is(')') ? 'extra' : 'operand', peek().at, peek().text)
  return {value, name}
}

export const pack = ({n, d, rough}: Rational) => `${rough ? '~' : ''}${n}/${d}`
export function unpack(text: unknown): Rational | undefined {
  const found = typeof text === 'string' && text.length < 30000 ? /^(~?)(-?\d+)\/([1-9]\d*)$/.exec(text) : null
  return found ? rational(BigInt(found[2]), BigInt(found[3]), !!found[1]) : undefined
}

export function display(value: Rational, options: {comma: boolean, groups?: boolean, significant?: number, sign?: boolean}): string {
  const text = toText(value, {significant: options.significant})
  const [, sign, before, after = '', exponent = ''] = /^(-?)(\d+)(\.\d+)?(e.*)?$/.exec(text)!
  const grouped = options.groups && before.length > 4 ? before.replace(/\B(?=(\d{3})+$)/g, '\u00a0') : before
  return (options.sign && approximate(value) ? '≈ ' : '') + (options.groups && sign ? '−' : sign) + grouped + (options.comma ? after.replace('.', ',') : after) + exponent
}

export function inBase(value: Rational, base: 2 | 8 | 16): string | undefined {
  if (!whole(value)) return undefined
  const text = (value.n < 0n ? -value.n : value.n).toString(base).toUpperCase()
  return text.length > 64 ? undefined : (value.n < 0n ? '-' : '') + {2: '0b', 8: '0o', 16: '0x'}[base] + text
}

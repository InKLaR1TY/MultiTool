export interface Rational {n: bigint, d: bigint, rough?: boolean}

const slowBits = 12000
const absolute = (value: bigint) => value < 0n ? -value : value
export const bitsOf = (value: bigint) => value === 0n ? 0 : absolute(value).toString(16).length * 4 - Math.clz32(parseInt(absolute(value).toString(16)[0], 16)) + 28

export function gcd(a: bigint, b: bigint): bigint {
  a = absolute(a)
  b = absolute(b)
  while (b) [a, b] = [b, a % b]
  return a
}

export function rational(n: bigint, d = 1n, rough = false): Rational {
  if (d < 0n) { n = -n; d = -d }
  const common = d === 1n || bitsOf(d) > slowBits && bitsOf(n) > slowBits ? 1n : gcd(n, d)
  const value = common > 1n ? {n: n / common, d: d / common} : {n, d}
  return rough ? {...value, rough} : value
}

const unsure = (a: Rational, b: Rational) => !!(a.rough || b.rough)
const noise = 2n ** 48n
function sum(a: Rational, b: Rational): Rational {
  const left = a.n * b.d, right = b.n * a.d, top = left + right, rough = unsure(a, b)
  return rough && absolute(top) * noise < absolute(left) ? rational(0n, 1n, true) : rational(top, a.d * b.d, rough)
}
export const add = (a: Rational, b: Rational) => sum(a, b)
export const subtract = (a: Rational, b: Rational) => sum(a, negate(b))
export const multiply = (a: Rational, b: Rational) => rational(a.n * b.n, a.d * b.d, unsure(a, b))
export const divide = (a: Rational, b: Rational) => rational(a.n * b.d, a.d * b.n, unsure(a, b))
export const compare = (a: Rational, b: Rational) => { const left = a.n * b.d, right = b.n * a.d; return left < right ? -1 : left > right ? 1 : 0 }
export const negate = (a: Rational): Rational => ({...a, n: -a.n})
export const whole = (a: Rational) => a.d === 1n
export const floor = (a: Rational) => a.n / a.d - (a.n < 0n && a.n % a.d ? 1n : 0n)

export function round(a: Rational, digits = 0): Rational {
  const scale = 10n ** BigInt(Math.abs(digits))
  const scaled = digits >= 0 ? rational(a.n * scale, a.d) : rational(a.n, a.d * scale)
  const half = floor(rational(absolute(scaled.n) * 2n + scaled.d, scaled.d * 2n)) * (scaled.n < 0n ? -1n : 1n)
  return digits >= 0 ? rational(half, scale) : rational(half * scale)
}

export function parseDecimal(text: string): Rational {
  const [, sign, before, after = '', exponent = '0'] = /^([+-]?)(\d*)(?:\.(\d*))?(?:e([+-]?\d+))?$/i.exec(text)!
  const power = Number(exponent) - after.length
  const digits = BigInt(before + after || '0') * (sign === '-' ? -1n : 1n)
  return power >= 0 ? rational(digits * 10n ** BigInt(power)) : rational(digits, 10n ** BigInt(-power))
}

export const fromNumber = (value: number): Rational => ({...parseDecimal(value.toPrecision(17)), rough: true})

export const powerOfTwo = (count: number) => count < 0 ? rational(1n, 1n << BigInt(-count)) : rational(1n << BigInt(count))

export function split({n, d}: Rational): {part: number, twos: number} {
  const twos = bitsOf(n) - bitsOf(d)
  return {part: toNumber(twos > 0 ? {n, d: d << BigInt(twos)} : {n: n << BigInt(-twos), d}), twos}
}

export function shorten({n, d}: Rational, bits = 200): Rational {
  const shift = bits - bitsOf(n) + bitsOf(d)
  return shift >= 0 ? rational((n << BigInt(shift)) / d, 1n << BigInt(shift), true) : rational(n / (d << BigInt(-shift)) << BigInt(-shift), 1n, true)
}

export function settle(value: Rational): Rational {
  if (!value.rough) return value
  const near = round(value), rest = absolute(value.n - near.n * value.d)
  return rest * noise <= absolute(value.n) ? near : value
}

export function squareRoot({n, d}: Rational): Rational {
  const shift = Math.max(0, Math.ceil((256 - bitsOf(n) + bitsOf(d)) / 2))
  const wanted = (n << BigInt(shift * 2)) / d
  let root = 1n << BigInt(Math.ceil(bitsOf(wanted) / 2))
  for (;;) {
    const next = root + wanted / root >> 1n
    if (next >= root) return rational(root, 1n << BigInt(shift), true)
    root = next
  }
}

export function toNumber({n, d}: Rational): number {
  const extra = bitsOf(n) - bitsOf(d)
  const shift = BigInt(Math.abs(64 - extra))
  const scaled = 64 - extra >= 0 ? (n << shift) / d : n / (d << shift)
  const power = extra - 64
  return power < -1000 ? Number(scaled) * 2 ** -1000 * 2 ** (power + 1000) : Number(scaled) * 2 ** power
}

export function digitsAfter({d}: Rational, limit: number): number | undefined {
  let twos = 0, fives = 0
  while (d % 2n === 0n && twos <= limit) { d /= 2n; ++twos }
  while (d % 5n === 0n && fives <= limit) { d /= 5n; ++fives }
  const count = Math.max(twos, fives)
  return d === 1n && count <= limit ? count : undefined
}

function magnitude({n, d}: Rational): number {
  const top = absolute(n)
  let power = top.toString().length - d.toString().length
  if (power >= 0 ? top < d * 10n ** BigInt(power) : top * 10n ** BigInt(-power) < d) --power
  return power
}

export const approximate = (value: Rational) => !!value.rough || value.n !== 0n && compare(parseDecimal(toText(value)), value) !== 0

export function toText(value: Rational, options: {significant?: number, longest?: number} = {}): string {
  const {significant = 15, longest = 40} = options
  if (value.n === 0n) return '0'
  if (value.rough && bitsOf(value.d) > 2000) value = shorten(value)
  const sign = value.n < 0n ? '-' : ''
  const size: Rational = {n: absolute(value.n), d: value.d}
  const power = magnitude(size)
  const places = value.rough ? undefined : digitsAfter(size, longest)
  const plain = (number: Rational, count: number) => {
    const digits = (number.n * 10n ** BigInt(count) / number.d).toString().padStart(count + 1, '0')
    const text = count ? digits.slice(0, -count) + '.' + digits.slice(-count) : digits
    return count ? text.replace(/\.?0+$/, '') : text
  }
  if (places !== undefined && power > -8 && Math.max(power, 0) + 1 + places <= (places ? 30 : longest)) return sign + plain(size, places)
  const rounded = round(size, significant - 1 - power)
  const shown = magnitude(rounded)
  if (shown > -8 && shown < 21) return sign + plain(rounded, Math.max(0, significant - 1 - power))
  const mantissa = shown >= 0 ? rational(rounded.n, rounded.d * 10n ** BigInt(shown)) : rational(rounded.n * 10n ** BigInt(-shown), rounded.d)
  return `${sign}${plain(mantissa, significant)}e${shown > 0 ? '+' : ''}${shown}`
}

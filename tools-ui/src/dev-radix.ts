export type Width = 8 | 16 | 32 | 64
export const widths: Width[] = [8, 16, 32, 64]
export class RadixError extends Error { constructor(readonly code: string, readonly found = '') { super(code) } }

const prefixes: Record<string, number> = {'0x': 16, '0b': 2, '0o': 8}

export function readNumber(source: string, base: number | 'auto'): {value: bigint, base: number} {
  let text = source.trim().replace(/[\s_'\u00A0\u202F]+/g, '')
  if (!text) throw new RadixError('blank')
  const negative = /^[-\u2212]/.test(text)
  text = text.replace(/^[-+\u2212]/, '')
  const prefix = prefixes[text.slice(0, 2).toLowerCase()]
  let used = base === 'auto' ? prefix ?? (/^#[0-9a-f]+$/i.test(text) || /^\d*[a-f][0-9a-f]*$/i.test(text) ? 16 : 10) : base
  if (prefix === used) text = text.slice(2)
  else if (base === 'auto' && text[0] === '#') text = text.slice(1)
  if (base === 'auto' && !prefix && /^[0-9a-f]+h$/i.test(text)) used = 16, text = text.slice(0, -1)
  if (!text) throw new RadixError('blank')
  if (text.length > 4096) throw new RadixError('long')
  let value = 0n
  const size = BigInt(used)
  for (const letter of text) {
    const digit = /[0-9a-z]/i.test(letter) ? parseInt(letter, 36) : NaN
    if (!(digit < used)) throw new RadixError(letter === '.' || letter === ',' ? 'fraction' : 'digit', letter)
    value = value * size + BigInt(digit)
  }
  return {value: negative ? -value : value, base: used}
}

export function group(text: string, size: number, separator = ' '): string {
  const sign = text.startsWith('-') ? '-' : '', digits = text.slice(sign.length)
  return sign + digits.replace(new RegExp(`\\B(?=(.{${size}})+$)`, 'g'), separator)
}

export const fits = (value: bigint, width: Width) => value >= -(1n << BigInt(width - 1)) && value < 1n << BigInt(width)
export const smallest = (value: bigint) => widths.find(width => fits(value, width))
export const pattern = (value: bigint, width: Width) => BigInt.asUintN(width, value)
export const signed = (value: bigint, width: Width) => BigInt.asIntN(width, value)

export function written(value: bigint, base: number, width?: Width): string {
  if (width === undefined) return value.toString(base).toUpperCase()
  const text = pattern(value, width).toString(base).toUpperCase()
  return base === 2 || base === 16 ? text.padStart(base === 2 ? width : width / 4, '0') : text
}

export interface FloatParts {value: number, bits: bigint, sign: number, exponent: number, power: number, fraction: bigint, kind: 'zero' | 'subnormal' | 'normal' | 'infinity' | 'nan'}

export function floatParts(bits: bigint, width: 32 | 64): FloatParts {
  const view = new DataView(new ArrayBuffer(8)), single = width === 32
  if (single) view.setUint32(0, Number(bits))
  else view.setBigUint64(0, bits)
  const value = single ? view.getFloat32(0) : view.getFloat64(0)
  const mantissa = single ? 23n : 52n, high = single ? 255 : 2047, bias = single ? 127 : 1023
  const fraction = bits & (1n << mantissa) - 1n, exponent = Number(bits >> mantissa) & high
  const kind = exponent === high ? fraction ? 'nan' : 'infinity' : exponent ? 'normal' : fraction ? 'subnormal' : 'zero'
  return {value, bits, sign: Number(bits >> BigInt(width - 1)), exponent, power: kind === 'zero' ? 0 : exponent ? exponent - bias : 1 - bias, fraction, kind}
}

export function floatBits(value: number, width: 32 | 64): bigint {
  const view = new DataView(new ArrayBuffer(8))
  if (width === 32) { view.setFloat32(0, value); return BigInt(view.getUint32(0)) }
  view.setFloat64(0, value)
  return view.getBigUint64(0)
}

export function readFloat(source: string): number {
  const text = source.trim().replace(/[\s_\u00A0\u202F]+/g, '').replace(',', '.').replace('\u2212', '-')
  if (!text) throw new RadixError('blank')
  const word = /^([+-]?)(inf(?:inity)?|nan|∞)$/i.exec(text)
  if (word) return /nan/i.test(word[2]) ? NaN : word[1] === '-' ? -Infinity : Infinity
  if (!/^[+-]?(\d+(\.\d*)?|\.\d+)(e[+-]?\d+)?$/i.test(text)) throw new RadixError('float')
  return Number(text)
}

export function exact(parts: FloatParts, width: 32 | 64): string {
  if (parts.kind === 'nan') return 'NaN'
  const sign = parts.sign ? '-' : ''
  if (parts.kind === 'infinity') return sign + '∞'
  if (parts.kind === 'zero') return sign + '0'
  const mantissa = width === 32 ? 23 : 52
  const whole = parts.fraction | (parts.kind === 'normal' ? 1n << BigInt(mantissa) : 0n), power = parts.power - mantissa
  if (power >= 0) return sign + (whole << BigInt(power)).toString()
  const digits = (whole * 5n ** BigInt(-power)).toString().padStart(1 - power, '0')
  return sign + (digits.slice(0, power) + '.' + digits.slice(power)).replace(/\.?0+$/, '')
}

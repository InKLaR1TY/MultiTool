import {PlaceError} from './dev-json'

export const kinds = ['base64', 'base64url', 'url', 'html', 'hex', 'unicode'] as const
export type EncodingKind = typeof kinds[number]
export const charsets = ['utf-8', 'utf-16le', 'utf-16be', 'windows-1251'] as const
export type Charset = typeof charsets[number]
export interface EncodeOptions {charset: Charset, all?: boolean, plus?: boolean, upper?: boolean}

const named: Record<string, string> = {amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: '\u00A0', copy: '©', reg: '®', trade: '™', laquo: '«', raquo: '»', mdash: '—', ndash: '–', hellip: '…', rsquo: '’', lsquo: '‘', ldquo: '“', rdquo: '”', bdquo: '„', euro: '€', deg: '°', times: '×', middot: '·', bull: '•', shy: '\u00AD', sect: '§', para: '¶', plusmn: '±'}
const control = '€\u0081‚ƒ„…†‡ˆ‰Š‹Œ\u008DŽ\u008F\u0090‘’“”•–—˜™š›œ\u009DžŸ'
let cyrillic: Map<string, number> | undefined

export function toBytes(text: string, charset: Charset): Uint8Array<ArrayBuffer> {
  if (charset === 'utf-8') {
    const alone = /[\uD800-\uDBFF](?![\uDC00-\uDFFF])|(?<![\uD800-\uDBFF])[\uDC00-\uDFFF]/.exec(text)
    if (alone) throw new PlaceError('surrogate', alone.index)
    return new TextEncoder().encode(text)
  }
  if (charset === 'windows-1251') {
    if (!cyrillic) {
      const all = new TextDecoder('windows-1251').decode(Uint8Array.from({length: 256}, (_, code) => code))
      cyrillic = new Map([...all].map((letter, code) => [letter, code]))
    }
    const bytes = new Uint8Array(text.length)
    for (let index = 0; index < text.length; ++index) {
      const code = cyrillic.get(text[index])
      if (code === undefined) throw new PlaceError('absent', index, String.fromCodePoint(text.codePointAt(index)!))
      bytes[index] = code
    }
    return bytes
  }
  const bytes = new Uint8Array(text.length * 2), view = new DataView(bytes.buffer)
  for (let index = 0; index < text.length; ++index) view.setUint16(index * 2, text.charCodeAt(index), charset === 'utf-16le')
  return bytes
}

export function fromBytes(bytes: Uint8Array, charset: Charset): string {
  try {
    return new TextDecoder(charset, {fatal: true, ignoreBOM: false}).decode(bytes)
  } catch {
    throw new PlaceError('charset', 0)
  }
}

export function base64(bytes: Uint8Array): string {
  const parts: string[] = []
  for (let at = 0; at < bytes.length; at += 0x6000) parts.push(btoa(String.fromCharCode(...bytes.subarray(at, at + 0x6000))))
  return parts.join('')
}

export const hexText = (bytes: Uint8Array, separator = '') => Array.from(bytes, byte => byte.toString(16).padStart(2, '0')).join(separator)

export function base64Bytes(text: string): Uint8Array<ArrayBuffer> {
  const start = /^\s*data:[^,]*;base64,/i.exec(text)?.[0].length ?? 0
  const body = text.slice(start), wrong = /[^A-Za-z0-9+/_=\s-]/.exec(body)
  if (wrong) throw new PlaceError('base64', start + wrong.index, wrong[0])
  const packed = body.replace(/\s+/g, '').replaceAll('-', '+').replaceAll('_', '/')
  let end = packed.length
  while (packed[end - 1] === '=') --end
  const plain = packed.slice(0, end)
  if (plain.includes('=')) throw new PlaceError('base64', start + body.indexOf('='), '=')
  if (plain.length % 4 === 1) throw new PlaceError('length', text.length)
  const raw = atob(plain)
  const bytes = new Uint8Array(raw.length)
  for (let index = 0; index < raw.length; ++index) bytes[index] = raw.charCodeAt(index)
  return bytes
}

function hexBytes(text: string): Uint8Array<ArrayBuffer> {
  const plain = text.replace(/\\x|0x/gi, ' ')
  const wrong = /[^0-9a-fA-F\s,:;-]/.exec(text.replace(/\\x|0x/gi, '  '))
  if (wrong) throw new PlaceError('hex', wrong.index, wrong[0])
  const groups = plain.split(/[\s,:;-]+/).filter(Boolean)
  const digits = groups.length > 1 && groups.some(group => group.length % 2) && groups.every(group => group.length <= 2) ? groups.map(group => group.padStart(2, '0')).join('') : groups.join('')
  if (digits.length % 2) throw new PlaceError('hex_length', text.length)
  const bytes = new Uint8Array(digits.length / 2)
  for (let index = 0; index < bytes.length; ++index) bytes[index] = parseInt(digits.slice(index * 2, index * 2 + 2), 16)
  return bytes
}

function urlBytes(text: string, options: EncodeOptions): Uint8Array {
  const parts: Uint8Array[] = []
  let at = 0
  for (const {0: found, index} of text.matchAll(/(?:%[0-9a-fA-F]{2})+/g)) {
    parts.push(plainPart(text.slice(at, index), options, at), Uint8Array.from({length: found.length / 3}, (_, byte) => parseInt(found.slice(byte * 3 + 1, byte * 3 + 3), 16)))
    at = index + found.length
  }
  parts.push(plainPart(text.slice(at), options, at))
  const bytes = new Uint8Array(parts.reduce((sum, part) => sum + part.length, 0))
  parts.reduce((offset, part) => { bytes.set(part, offset); return offset + part.length }, 0)
  return bytes
}

function plainPart(text: string, {charset, plus}: EncodeOptions, at: number): Uint8Array {
  const wrong = text.indexOf('%')
  if (wrong >= 0) throw new PlaceError('percent', at + wrong)
  return toBytes(plus ? text.replaceAll('+', ' ') : text, charset)
}

const entity = (body: string, resolve?: (name: string) => string | undefined): string | undefined => {
  if (body[0] !== '#') return Object.hasOwn(named, body) ? named[body] : resolve?.(body)
  const code = /^#x/i.test(body) ? parseInt(body.slice(2), 16) : Number(body.slice(1))
  if (code >= 128 && code < 160) return control[code - 128]
  return code > 0 && code <= 0x10FFFF && !(code >= 0xD800 && code < 0xE000) ? String.fromCodePoint(code) : '\uFFFD'
}

export function encode(text: string, kind: EncodingKind, options: EncodeOptions): string {
  const {charset, all, plus, upper = false} = options
  if (kind === 'html') {
    const plain = text.replace(/[&<>"']/g, sign => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'})[sign]!)
    return all ? plain.replace(/[^\0-\x7F]/gu, sign => `&#${sign.codePointAt(0)};`) : plain
  }
  if (kind === 'unicode') return text.replace(all ? /[^]/g : /[^\t\n\r\x20-\x7E]|\\|%(?=u[0-9a-f]{4})|U(?=\+[0-9a-f]{4})/gi, unit => '\\u' + unit.charCodeAt(0).toString(16).padStart(4, '0'))
  const bytes = toBytes(text, charset)
  if (kind === 'base64') return base64(bytes)
  if (kind === 'base64url') return base64(bytes).replaceAll('+', '-').replaceAll('/', '_').replace(/=+$/, '')
  if (kind === 'hex') return upper ? hexText(bytes, ' ').toUpperCase() : hexText(bytes, ' ')
  const parts: string[] = []
  for (const byte of bytes) {
    const letter = String.fromCharCode(byte)
    parts.push(/[A-Za-z0-9\-_.~]/.test(letter) && !charset.startsWith('utf-16') ? letter : byte === 32 && plus && !charset.startsWith('utf-16') ? '+' : '%' + byte.toString(16).toUpperCase().padStart(2, '0'))
  }
  return parts.join('')
}

export function decodeBytes(text: string, kind: 'base64' | 'base64url' | 'url' | 'hex', options: EncodeOptions): Uint8Array {
  return kind === 'hex' ? hexBytes(text) : kind === 'url' ? urlBytes(text, options) : base64Bytes(text)
}

export function decode(text: string, kind: EncodingKind, options: EncodeOptions, resolve?: (name: string) => string | undefined): string {
  if (kind === 'html') return text.replace(/&(#x[0-9a-f]+|#\d+|[a-z][a-z0-9]*);/gi, (found, body: string) => entity(body, resolve) ?? found)
  if (kind === 'unicode') return text.replace(/\\u\{([0-9a-f]{1,6})\}|\\U([0-9a-f]{8})|(?:\\u|%u|U\+)([0-9a-f]{4,6})|\\x([0-9a-f]{2})/gi, (found, brace?: string, long?: string, unit?: string, byte?: string) => {
    if (unit && !/^U\+/i.test(found)) return String.fromCharCode(parseInt(unit.slice(0, 4), 16)) + unit.slice(4)
    const code = parseInt(brace ?? long ?? unit ?? byte!, 16)
    return code <= 0x10FFFF ? String.fromCodePoint(code) : found
  })
  return fromBytes(decodeBytes(text, kind, options), options.charset)
}

const readable = (text: string) => !/[\0-\x08\x0E-\x1F\x7F-\x9F\uFFFD]/.test(text)

function looksHex(value: string): boolean {
  if (/[^0-9a-fx\\\s,:-]/i.test(value)) return false
  if (value[0] === '\\') return value.length % 4 === 0 && value.replace(/\\x[0-9a-f]{2}/gi, '') === ''
  const rest = value.replace(/^0x/i, '')
  if (!/[^0-9a-f]/i.test(rest)) return rest.length >= 8 && rest.length % 2 === 0 && /\d/.test(rest)
  const groups = value.split(/[\s,:-]+/)
  return groups.length > 1 && groups.every(group => /^(0x)?[0-9a-f]{2}$/i.test(group))
}

export function detectKind(text: string): EncodingKind | undefined {
  const value = text.trim()
  if (!value) return undefined
  if (/^data:[^,]*;base64,/i.test(value)) return 'base64'
  if (/\\u\{?[0-9a-f]{2,}|%u[0-9a-f]{4}|\bU\+[0-9a-f]{4}/i.test(value)) return 'unicode'
  if (/%[0-9a-f]{2}/i.test(value) && !/%(?![0-9a-f]{2})/i.test(value)) return 'url'
  if (/&(#x[0-9a-f]+|#\d+|[a-z][a-z0-9]{1,30});/i.test(value)) return 'html'
  if (looksHex(value)) return 'hex'
  if (value.length >= 4 && !/[^A-Za-z0-9+/_=\s-]|=\s*[^=\s]|=\s*=\s*=|[^\S\r\n]/.test(value)) {
    try {
      const bytes = base64Bytes(value), url = /[-_]/.test(value)
      const words = /^[A-Za-z]+$/.test(value) && (/^[a-z]+$|^[A-Z][a-z]+$/.test(value) || value.length < 8)
      if (!words && (value.includes('=') || value.length >= 40 || readable(fromBytes(bytes, 'utf-8')))) return url ? 'base64url' : 'base64'
    } catch {
      return undefined
    }
  }
  return undefined
}

const signatures: [string, string, string][] = [
  ['89504e47', 'PNG', 'image/png'], ['ffd8ff', 'JPEG', 'image/jpeg'], ['47494638', 'GIF', 'image/gif'], ['25504446', 'PDF', 'application/pdf'],
  ['504b0304', 'ZIP', 'application/zip'], ['1f8b', 'GZIP', 'application/gzip'], ['4d5a', 'EXE', 'application/octet-stream']
]
export const knownFile = (bytes: Uint8Array) => {
  const head = hexText(bytes.subarray(0, 12))
  return signatures.find(([start]) => head.startsWith(start))?.[1] ?? (head.startsWith('52494646') && head.endsWith('57454250') ? 'WEBP' : undefined)
}
